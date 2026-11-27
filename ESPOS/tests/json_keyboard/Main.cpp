#include <Serialization/AdvancedKeyboardMigration.h>
#include <Serialization/Json.h>

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <type_traits>
#include <utility>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#include <grasp/Diagnostics.h>
static_assert(std::is_same_v<lvjson::Json,
    grasp::json::Document<grasp::Placement::PreferExternal>>);
static_assert(std::is_same_v<lvjson::String,
    grasp::json::String<grasp::Placement::PreferExternal>>);
#else
static_assert(std::is_same_v<lvjson::Json, nlohmann::json>);
static_assert(std::is_same_v<lvjson::String, std::string>);
#endif

using Json = lvjson::Json;
using String = lvjson::String;
namespace fs = std::filesystem;

#ifdef ESP_PLATFORM
grasp::Region expectedRegion = grasp::Region::External;

void assertPlacement(const Json& value) {
    // Check every DOM descriptor/container and every non-inline character
    // buffer, rather than only the root allocation or its reported allocator.
    if (value.is_object()) {
        const auto& object = value.get_ref<const Json::object_t&>();
        assert(grasp::regionOf(&object) == expectedRegion);
        for (const auto& item : object) {
            if (item.first.size() > 64)
                assert(grasp::regionOf(item.first.data()) == expectedRegion);
            assertPlacement(item.second);
        }
    } else if (value.is_array()) {
        const auto& array = value.get_ref<const Json::array_t&>();
        assert(grasp::regionOf(&array) == expectedRegion);
        if (!array.empty()) assert(grasp::regionOf(array.data()) == expectedRegion);
        for (const auto& item : array) assertPlacement(item);
    } else if (value.is_string()) {
        const auto& text = value.get_ref<const String&>();
        assert(grasp::regionOf(&text) == expectedRegion);
        if (text.size() > 64) assert(grasp::regionOf(text.data()) == expectedRegion);
    } else if (value.is_binary()) {
        const auto& bytes = value.get_binary();
        assert(grasp::regionOf(&bytes) == expectedRegion);
        if (!bytes.empty()) assert(grasp::regionOf(bytes.data()) == expectedRegion);
    }
}

void assertNoLeaks() {
    assert(fake_heap_caps_allocations.empty());
    assert(fake_heap_caps_sizes.empty());
}
#else
void assertPlacement(const Json&) {}
void assertNoLeaks() {}
#endif

void assertRoundTrip(const Json& document) {
    assertPlacement(document);
    const auto serialized = document.dump();
    static_assert(std::is_same_v<std::remove_cv_t<decltype(serialized)>, String>);
#ifdef ESP_PLATFORM
    assert(serialized.size() > 64);
    assert(grasp::regionOf(serialized.data()) == expectedRegion);
#endif
    auto decoded = Json::parse(serialized);
    assert(decoded == document);
    assertPlacement(decoded);
    auto copy = decoded;
    auto moved = std::move(copy);
    assert(copy.is_null());
    assert(moved == document);
    assertPlacement(moved);
}

void layoutDefinition(const fs::path& path) {
    std::ifstream source(path, std::ios::binary);
    assert(source.good());
    auto document = Json::parse(source);
    assert(document.at("version") == 1);
    const auto initial = document.at("initialLayout").get<String>();
    assert(document.at("layouts").contains(initial));
    bool hasVariants = false;
    bool hasShift = false;
    bool hasSymbols = false;
    for (auto& layout : document["layouts"]) {
        for (auto& row : layout["rows"]) {
            for (auto& key : row["keys"]) {
                if (key.contains("variants") && !key["variants"].empty()) hasVariants = true;
                if (key.at("action").at("type") == "shift") hasShift = true;
                if (key.at("action").at("type") == "switch_layout") hasSymbols = true;
            }
        }
    }
    assert(hasVariants && hasShift && hasSymbols);
    assertRoundTrip(document);

    // Simulate a keyboard-definition edit with non-inline keys, UTF-8 text,
    // arrays and binary assets. Mutations must retain the same placement as parse.
    const String metadataKey(128, 'k');
    document[metadataKey] = {{"description", String(512, 'x')},
        {"variants", Json::array({"À", "Á", "Â", "Ã", "Ä", "Å", "ß", "ς"})}};
    document[metadataKey]["font"] = Json::binary(Json::binary_t::container_type(128, 0x5a));
    assertPlacement(document);
    // JSON's text format represents binary as a bytes/subtype object. Verify
    // the actual binary type and buffers separately before text serialization.
    document[metadataKey].erase("font");
    assertRoundTrip(document);
}

void generatedKeyboardMigration() {
    auto document = Json::parse(R"({"screens":[{"obj":[
      {"oid":7,"par":-1,"base":{"name":"International keyboard with a long display name to force string allocation", "coords":{"y":10,"height":220}},
       "advancedKeyboard":{"language":"de-DE","text":"Straße café κόσμος and a long editor value to require a dynamically allocated JSON string", "placeholder":"Select a Unicode variant and type a complete sentence into the editor", "password":false,"maxLength":1200}}
    ]}],"variables":[{"var":{"screen":0,"oid":7,"property":"/advancedKeyboard/text"}}]})");
    assertPlacement(document);
    Serialization::MigrateAdvancedKeyboardEditors(document);
    auto& objects = document["screens"][0]["obj"];
    assert(objects.size() == 2);
    auto& keyboard = objects[0]["advancedKeyboard"];
    auto& editor = objects[1];
    assert(!keyboard.contains("text"));
    assert(keyboard["language"] == "de-DE");
    assert(keyboard["targetOid"] == editor["oid"]);
    assert(editor["textarea"]["text"].get<String>().find("Straße") == 0);
    assert(document["variables"][0]["var"]["oid"] == editor["oid"]);
    assert(document["variables"][0]["var"]["property"] == "/textarea/text");
    assertRoundTrip(document);
    const auto migrated = document;
    Serialization::MigrateAdvancedKeyboardEditors(document);
    assert(document == migrated);
}

int main(int argc, char** argv) {
    assert(argc == 3);
#ifdef ESP_PLATFORM
    fake_heap_caps_reset();
    const std::string mode = argv[2];
    if (mode == "absent") fake_heap_caps_external_total = 0;
    else if (mode == "exhausted") fake_heap_caps_fail_external = true;
    else assert(mode == "psram");
    expectedRegion = mode == "psram" ? grasp::Region::External : grasp::Region::Internal;
#endif
    std::size_t profiles = 0;
    for (const auto& entry : fs::directory_iterator(argv[1])) {
        if (entry.path().extension() != ".json" || entry.path().filename() == "keyboard.schema.json") continue;
        layoutDefinition(entry.path());
        assertNoLeaks();
        ++profiles;
    }
    assert(profiles >= 14);
    generatedKeyboardMigration();
    assertNoLeaks();
#ifdef ESP_PLATFORM
    if (expectedRegion == grasp::Region::Internal) assert(fake_heap_caps_internal_attempts > 0);
    else assert(fake_heap_caps_internal_attempts == 0);
    if (std::string(argv[2]) != "absent") assert(fake_heap_caps_external_attempts > 0);
#endif
    std::cout << "Keyboard JSON: " << profiles << " profiles and generated UI migration passed (" << argv[2] << ")\n";
}

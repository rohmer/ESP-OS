#include <Serialization/Json.h>
#include <Serialization/AdvancedKeyboard.h>
#include <Serialization/BasicWidgets.h>
#include <Serialization/LVVariable.h>
#include <Serialization/ObjectSerializer.h>
#include <Serialization/Protobuf.h>
#include <Serialization/Screen.h>
#include <Serialization/Xml.h>
#include <grasp/json/Json.h>
#include <grasp/Diagnostics.h>
#include "lvgl_runtime.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>

namespace {
using Json = lvjson::Json;
using String = Json::string_t;
unsigned checks = 0, regions = 0;
bool external = false;

void check(bool ok, const char* expression, unsigned line)
{
    ++checks;
    if (!ok) {
        ESP_LOGE("json_ui_qa", "JSON_UI_FIRMWARE_FAILED line=%u expression=%s", line, expression);
        std::abort();
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

void region(const void* pointer)
{
    CHECK(pointer != nullptr);
    CHECK(esp_ptr_external_ram(pointer) == external);
    CHECK(external || esp_ptr_internal(pointer));
    ++regions;
}

// Inspect actual SDK pointers, including map nodes and string/binary backing
// buffers, rather than relying only on a host mock allocation counter.
void inspect(const Json& value)
{
    if (value.is_object()) {
        region(value.get_ptr<const Json::object_t*>());
        for (const auto& entry : value.items()) {
            region(&entry.value());
            region(entry.key().data());
            inspect(entry.value());
        }
    } else if (value.is_array()) {
        const auto* array = value.get_ptr<const Json::array_t*>();
        region(array);
        if (!array->empty()) region(array->data());
        for (const auto& child : value) inspect(child);
    } else if (value.is_string()) {
        region(value.get_ptr<const String*>());
        region(value.get_ref<const String&>().data());
    } else if (value.is_binary()) {
        region(value.get_ptr<const Json::binary_t*>());
        if (!value.get_binary().empty()) region(value.get_binary().data());
    }
}

void document_contract()
{
    static_assert(std::is_same_v<Json, grasp::json::Document<grasp::Placement::PreferExternal>>);
    static_assert(std::is_same_v<Serialization::Binary, Json::binary_t::container_type>);
    const auto before = grasp::allocationDiagnostics(grasp::Placement::PreferExternal);
    Json document = Json::parse(R"({"keyboard":{"language":"de-DE","labels":["Straße","ÄÖÜ","Ελληνικά ς σ"]},"extraLongObjectKeyWhoseStorageMustUseGrasp":"A long original sentence with enough characters to escape short string storage.","sequence":[0,1,2,3],"enabled":true})");
    inspect(document);
    document["keyboard"]["language"] = "el-GR";
    document["keyboard"]["labels"].push_back(String(256, 'x'));
    for (unsigned i = 0; i != 32; ++i) document["sequence"].push_back(i);
    auto clone = document;
    clone["keyboard"]["labels"][0] = "Grasp copy mutation preserves the original Unicode value";
    CHECK(document["keyboard"]["labels"][0] == "Straße");
    inspect(clone);
    const auto serialized = document.dump();
    region(serialized.data());
    auto reparsed = Json::parse(serialized);
    CHECK(reparsed == document);
    inspect(reparsed);
    Json::binary_t::container_type payload(512, 0x5a);
    region(payload.data());
    document["payload"] = lvjson::MakeBinary(std::move(payload));
    auto encoded = Serialization::Protobuf::Encode(Serialization::EntityKind::Widget, "label", document);
    region(encoded.data());
    auto decoded = Serialization::Protobuf::Decode(encoded);
    CHECK(decoded.kind == Serialization::EntityKind::Widget);
    CHECK(decoded.type == "label");
    CHECK(decoded.data == document);
    inspect(decoded.data);
    const auto encodedAgain = Serialization::Protobuf::Encode(decoded.kind, decoded.type, decoded.data);
    CHECK(encodedAgain == encoded);
    const auto xml = Serialization::Xml::Encode(decoded.kind, decoded.type, decoded.data);
    auto fromXml = Serialization::Xml::Decode(xml.data(), xml.size());
    CHECK(fromXml.data == document);
    inspect(fromXml.data);
    CHECK(Json::parse("{bad json", nullptr, false).is_discarded());
    bool rejected = false;
    try { (void)Serialization::Protobuf::Decode(encoded.data(), encoded.size() - 1); }
    catch (const std::exception&) { rejected = true; }
    CHECK(rejected);
    const auto after = grasp::allocationDiagnostics(grasp::Placement::PreferExternal);
    CHECK(after.attempts > before.attempts);
    ESP_LOGI("json_ui_qa", "JSON_UI_DOCUMENT_OK protobuf_bytes=%u grasp_attempts=%u",
        static_cast<unsigned>(encoded.size()), static_cast<unsigned>(after.attempts - before.attempts));
}

void keyboard_contract()
{
    for (const auto* language : {"en-US", "es-ES", "fr-FR", "de-DE", "el-GR"}) {
        auto record = Serialization::AdvancedKeyboard::Normalize({{"language", language},
            {"trieId", ""}, {"targetOid", 1}, {"autocorrectThreshold", 0.3},
            {"customUnicodeLabel", "Straße Ä À Ελληνικά ς σ"}});
        CHECK(record["language"] == language);
        CHECK(record["customUnicodeLabel"] == "Straße Ä À Ελληνικά ς σ");
        const auto bytes = Serialization::Protobuf::Encode(Serialization::EntityKind::Widget, "advancedKeyboard", record);
        auto decoded = Serialization::Protobuf::Decode(bytes);
        CHECK(decoded.data == record);
        inspect(decoded.data);
        const auto dumped = decoded.data.dump();
        region(dumped.data());
        CHECK(Json::parse(dumped) == record);
    }
    ESP_LOGI("json_ui_qa", "JSON_UI_KEYBOARD_OK languages=5 unicode_preserved=1");
}

extern const uint8_t reference_compact_start[] asm("_binary_json_ui_reference_compact_pb_start");
extern const uint8_t reference_compact_end[] asm("_binary_json_ui_reference_compact_pb_end");
extern const uint8_t reference_legacy_start[] asm("_binary_json_ui_reference_legacy_pb_start");
extern const uint8_t reference_legacy_end[] asm("_binary_json_ui_reference_legacy_pb_end");
extern const uint8_t reference_xml_start[] asm("_binary_json_ui_reference_xml_start");
extern const uint8_t reference_xml_end[] asm("_binary_json_ui_reference_xml_end");
extern const uint8_t reference_json_start[] asm("_binary_json_ui_reference_json_start");
extern const uint8_t reference_json_end[] asm("_binary_json_ui_reference_json_end");

void native_wire_contract()
{
    // These bytes were produced by the same production codecs using ordinary
    // desktop nlohmann::json, not by the device specialization under test.
    const auto expectedTextSize = static_cast<size_t>(reference_json_end - reference_json_start);
    auto expected = Json::parse(reference_json_start, reference_json_end);
    expected["binary"] = lvjson::MakeBinary({0, 255, 16, 128, 65, 0});
    CHECK(expected["minimum"].get<int64_t>() == std::numeric_limits<int64_t>::min());
    CHECK(expected["maximum"].get<uint64_t>() == std::numeric_limits<uint64_t>::max());
    for (const bool compact : {false, true}) {
        const auto* start = compact ? reference_compact_start : reference_legacy_start;
        const auto size = static_cast<size_t>((compact ? reference_compact_end : reference_legacy_end) - start);
        auto decoded = Serialization::Protobuf::Decode(start, size);
        CHECK(decoded.kind == Serialization::EntityKind::Asset && decoded.type == "json-test");
        CHECK(decoded.data == expected);
        inspect(decoded.data);
        const auto encoded = Serialization::Protobuf::Encode(decoded.kind, decoded.type, decoded.data, compact);
        region(encoded.data());
        CHECK(encoded.size() == size && std::equal(encoded.begin(), encoded.end(), start));
        const auto text = decoded.data.dump();
        region(text.data());
        CHECK(text.size() == expectedTextSize && std::memcmp(text.data(), reference_json_start, text.size()) == 0);
    }
    const auto xmlSize = static_cast<size_t>(reference_xml_end - reference_xml_start);
    const auto decoded = Serialization::Xml::Decode(reference_xml_start, xmlSize);
    CHECK(decoded.data == expected);
    inspect(decoded.data);
    const auto xml = Serialization::Xml::Encode(decoded.kind, decoded.type, decoded.data);
    CHECK(xml.size() == xmlSize && std::memcmp(xml.data(), reference_xml_start, xmlSize) == 0);
    ESP_LOGI("json_ui_qa", "JSON_UI_NATIVE_WIRE_OK protobuf_profiles=2 xml=1 json=1");
}

void runtime_contract()
{
    lv_init();
    auto* display = lv_display_create(1024, 600);
    CHECK(display);
    auto* original = lv_screen_active();
    auto* label = Serialization::ObjectSerializer::Create("label");
    auto* entry = Serialization::ObjectSerializer::Create("textarea");
    auto* keyboard = Serialization::ObjectSerializer::Create("advancedKeyboard");
    CHECK(label && entry && keyboard);
    lv_label_set_text(label, "A generated UI label with Unicode Straße and final Greek sigma ς");
    // Minimal runtimes serialize the preserved authored record rather than
    // querying every native widget property, so author this section explicitly.
    Serialization::BasicWidgets::Apply(entry, {{"text", "Typed text remains available after decoding"}});
    Json objects = Json::array();
    unsigned id = 0;
    for (auto* object : {label, entry, keyboard}) {
        auto record = Serialization::ObjectSerializer::SerializeObject(object);
        if (object == entry) CHECK(record.contains("textarea"));
        // Keep the fallback fixture small: default LVGL styles need no authored
        // JSON overrides. The existing dashboard separately exercises full
        // generated style records when PSRAM is enabled.
        record["base"] = Json::object();
        if (object == label) record["text"] = "A generated UI label with Unicode Straße and final Greek sigma ς";
        record["oid"] = id++;
        record["par"] = -1;
        if (object == keyboard) {
            record["advancedKeyboard"]["targetOid"] = 1;
            record["advancedKeyboard"]["language"] = "de-DE";
            record["advancedKeyboard"]["trieId"] = "";
        }
        objects.push_back(std::move(record));
    }
    Serialization::VariableData variable;
    variable.name = "caption";
    variable.type = Serialization::VariableType::String;
    variable.defaultValue = "A long string variable default retained by the generated UI";
    variable.history = 3;
    Json document = {{"formatVersion", 2}, {"lvglVersion", "9.6.0"}, {"runtimeTarget", "9.6"},
        {"canvas", {{"width", 1024}, {"height", 600}}}, {"obj", std::move(objects)},
        {"variables", Json::array({Serialization::LVVariable::ToJSON(variable)})}};
    inspect(document);
    const auto bytes = Serialization::Protobuf::Encode(Serialization::EntityKind::Project, "project", document);
    lv_obj_delete(label);
    lv_obj_delete(entry);
    lv_obj_delete(keyboard);
    for (unsigned cycle = 0; cycle != 3; ++cycle) {
        char error[256]{};
        lvgl_runtime_t* runtime = nullptr;
        const auto start = esp_timer_get_time();
        const bool loaded = lvgl_runtime_load_memory(bytes.data(), bytes.size(), nullptr, &runtime, error, sizeof error);
        if (!loaded) ESP_LOGE("json_ui_qa", "Runtime load error: %s", error);
        CHECK(loaded && runtime);
        CHECK(lvgl_runtime_screen_count(runtime) == 1);
        CHECK(lvgl_runtime_object(runtime, 0, 0));
        CHECK(lvgl_runtime_object(runtime, 0, 1));
        auto* restoredKeyboard = lvgl_runtime_object(runtime, 0, 2);
        CHECK(restoredKeyboard);
        CHECK(std::strcmp(lv_advanced_keyboard_get_language(restoredKeyboard), "de-DE") == 0);
        auto record = Serialization::ObjectSerializer::SerializeObject(restoredKeyboard);
        CHECK(record["advancedKeyboard"]["language"] == "de-DE");
        inspect(record);
        lvgl_runtime_value_t value{};
        CHECK(lvgl_runtime_get_variable(runtime, "caption", &value));
        CHECK(value.type == LVGL_RUNTIME_STRING);
        region(value.string_value);
        value.string_value = "A changed long variable value with Unicode Straße and Greek ς";
        CHECK(lvgl_runtime_set_variable(runtime, "caption", &value));
        CHECK(lvgl_runtime_get_variable(runtime, "caption", &value));
        region(value.string_value);
        CHECK(lvgl_runtime_history_count(runtime, "caption") >= 1);
        ESP_LOGI("json_ui_qa", "JSON_UI_RUNTIME_OK cycle=%u load_us=%lld", cycle, esp_timer_get_time() - start);
        lvgl_runtime_destroy(runtime);
        CHECK(lv_screen_active() == original);
        vTaskDelay(1);
    }
    lv_display_delete(display);
    ESP_LOGI("json_ui_qa", "JSON_UI_RUNTIME_DONE protobuf_bytes=%u", static_cast<unsigned>(bytes.size()));
}

#ifdef JSON_UI_HAS_EXISTING_PROJECT
extern const uint8_t existing_start[] asm("_binary_json_ui_existing_project_start");
extern const uint8_t existing_end[] asm("_binary_json_ui_existing_project_end");
void existing_project_contract()
{
    CHECK(external);
    const auto size = static_cast<size_t>(existing_end - existing_start);
    const auto start = esp_timer_get_time();
    auto decoded = Serialization::Protobuf::DecodeBorrowedAssets(existing_start, size);
    CHECK(decoded.kind == Serialization::EntityKind::Project && decoded.type == "project");
    inspect(decoded.data);
    // The existing immutable trie payloads remain borrowed from mapped flash.
    for (const auto& item : decoded.borrowedAssets) {
        CHECK(item.second.data >= existing_start && item.second.data + item.second.size <= existing_end);
        CHECK(!esp_ptr_external_ram(item.second.data));
    }
    // Drop this inspection tree before loading so this compatibility check does
    // not artificially double the application's peak document memory.
    decoded.data = nullptr;
    decoded.borrowedAssets.clear();
    auto* display = lv_display_create(1024, 600);
    CHECK(display);
    auto* original = lv_screen_active();
    char error[256]{};
    lvgl_runtime_t* runtime = nullptr;
    const bool loaded = lvgl_runtime_load_memory_borrowed_assets(existing_start, size, nullptr,
        &runtime, error, sizeof error);
    if (!loaded) ESP_LOGE("json_ui_qa", "Existing project load error: %s", error);
    CHECK(loaded && runtime);
    CHECK(lvgl_runtime_screen_count(runtime) >= 1);
    lvgl_runtime_stats_t stats{};
    CHECK(lvgl_runtime_get_stats(runtime, &stats));
    ESP_LOGI("json_ui_qa", "JSON_UI_EXISTING_PROJECT_OK bytes=%u screens=%u objects=%u elapsed_us=%lld",
        static_cast<unsigned>(size), static_cast<unsigned>(stats.screen_count),
        static_cast<unsigned>(stats.loaded_objects), esp_timer_get_time() - start);
    lvgl_runtime_destroy(runtime);
    CHECK(lv_screen_active() == original);
    lv_display_delete(display);
}
#endif
}

extern "C" void app_main()
{
    external = grasp::supports(grasp::Placement::RequireExternal);
    const auto start = esp_timer_get_time();
    ESP_LOGI("json_ui_qa", "JSON_UI_BEGIN external=%d", external);
    document_contract();
    keyboard_contract();
    native_wire_contract();
    runtime_contract();
#ifdef JSON_UI_HAS_EXISTING_PROJECT
    existing_project_contract();
#endif
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("json_ui_qa", "JSON_UI_FIRMWARE_DONE external=%d checks=%u regions=%u elapsed_us=%lld internal_free=%u external_free=%u",
        external, checks, regions, esp_timer_get_time() - start,
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

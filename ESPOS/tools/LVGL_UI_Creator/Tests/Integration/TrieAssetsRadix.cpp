#include <Serialization/ProjectTries.h>
#include <lv_advanced_keyboard_prediction.h>
#include "../../Runtime/include/lvgl_runtime.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace Serialization;
namespace {
void Check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
const uint8_t kModel[] = {'N','G','T','R',3,0,0,0,4,0,0,0,0,0,0,0,0,2,0,2,'a',1,1,'a',1,1};
// Two roots and two compressed "cat" edges: four physical records expand
// to eight logical nodes. Index creation and validation use the shared engine.
const uint8_t kRadixModel[] = {'N','G','T','R',4,0,0,0,4,0,0,0,8,0,0,0,
    0,8,0,8,3,'c','a','t',1,1,3,'c','a','t',1,1};
void Predict(lv_obj_t* keyboard)
{
    auto* predictor = lv_advanced_keyboard_get_predictor(keyboard);
    Check(predictor && lv_advanced_keyboard_predictor_node_count(predictor) == 4, "Custom trie predictor missing");
    lv_advanced_keyboard_suggestion_t words[3]{};
    const auto count = lv_advanced_keyboard_predictor_suggest_folded(predictor, "a", 1, nullptr, 0, nullptr, 0, words, 3);
    Check(count == 1 && words[0].length == 1 && words[0].text[0] == 'a', "Custom model prediction changed");
}
void PredictRadix(lv_obj_t* keyboard)
{
    auto* predictor = lv_advanced_keyboard_get_predictor(keyboard);
    Check(predictor && lv_advanced_keyboard_predictor_node_count(predictor) == 8, "Radix logical node count changed");
    lv_advanced_keyboard_suggestion_t words[3]{};
    const auto count = lv_advanced_keyboard_predictor_suggest_folded(predictor, "c", 1, nullptr, 0, nullptr, 0, words, 3);
    Check(count == 1 && words[0].length == 3 && std::memcmp(words[0].text, "cat", 3) == 0, "Radix prediction changed");
}
template<class Operation> void Reject(Operation operation, const char* message)
{
    bool rejected = false;
    try { operation(); } catch (const std::exception&) { rejected = true; }
    Check(rejected, message);
}
void RadixAssets(lv_obj_t* screen)
{
    std::string id;
    auto tries = ProjectTries::Import(nlohmann::json::array(), "radix.ngtr", kRadixModel, sizeof kRadixModel, &id);
    Check(tries.size() == 1 && tries[0].contains("indexData"), "Radix index was not generated");
    nlohmann::json document = {{"formatVersion", 2}, {"lvglVersion", "9.6.0"}, {"runtimeTarget", "9.6"},
        {"canvas", {{"width", 640}, {"height", 400}}}, {"tries", tries},
        {"obj", {{{"oid", 7}, {"par", -1}, {"base", nlohmann::json::object()},
                   {"advancedKeyboard", {{"trieId", id}, {"targetOid", -1}, {"autoFocus", false}}}}}}};
    const auto wire = Protobuf::Encode(EntityKind::Project, "project", document);
    auto decoded = Protobuf::Decode(wire);
    const auto trieBytes = decoded.data["tries"][0]["data"].get_binary();
    const auto indexBytes = decoded.data["tries"][0]["indexData"].get_binary();
    Check(trieBytes.size() == sizeof kRadixModel && std::memcmp(trieBytes.data(), kRadixModel, sizeof kRadixModel) == 0,
          "Radix model bytes changed during wire encoding");
    Check(indexBytes.size() >= 16 && indexBytes[4] == 2, "Radix model needs NGIX v2");
    Check(ProjectTries::Normalize(decoded.data.at("tries")) == tries, "Radix binary catalog changed on normalization");
    for (size_t length = 0; length < sizeof kRadixModel; ++length)
        Reject([&] { ProjectTries::Import(nlohmann::json::array(), "truncated.ngtr", kRadixModel, length); },
               "Truncated radix model accepted");
    const auto invalid = [&](std::vector<uint8_t> model, std::vector<uint8_t> index) {
        auto catalog = tries;
        catalog[0]["data"] = nlohmann::json::binary(std::move(model));
        catalog[0]["indexData"] = nlohmann::json::binary(std::move(index));
        Reject([&] { ProjectTries::Normalize(catalog); }, "Forged radix model/index accepted");
    };
    std::vector<uint8_t> model(trieBytes.begin(), trieBytes.end()), index(indexBytes.begin(), indexBytes.end());
    auto changed = model; changed[4] = 5; invalid(changed, index); // Unsupported format.
    changed = model; changed[12] = 7; invalid(changed, index); // Header allows it; shared graph validation rejects it.
    changed = model; changed[21] = 0; invalid(changed, index); // NUL inside a radix span.
    auto badIndex = index; badIndex[4] = 1; invalid(model, badIndex); // v3 sidecar cannot serve v4.
    badIndex = index; badIndex[16] = 17; invalid(model, badIndex); // Forged checkpoint with matching header.
    badIndex = index; badIndex.back() ^= 3; invalid(model, badIndex); // Incorrect subtree mass.
    for (int cycle = 0; cycle < 2; ++cycle) {
        auto borrowed = Protobuf::DecodeBorrowedAssets(wire.data(), wire.size());
        auto catalog = ProjectTries::Load(borrowed.data, borrowed.borrowedAssets);
        auto* keyboard = lv_advanced_keyboard_create(screen);
        { ProjectTries::Scope scope(catalog); ProjectTries::Attach(keyboard, id); }
        catalog.reset(); PredictRadix(keyboard); lv_obj_delete(keyboard);
        auto temporary = wire;
        auto owned = Protobuf::DecodeBorrowedAssets(temporary.data(), temporary.size());
        catalog = ProjectTries::LoadOwned(owned.data, owned.borrowedAssets);
        std::fill(temporary.begin(), temporary.end(), 0); temporary.clear(); temporary.shrink_to_fit();
        keyboard = lv_advanced_keyboard_create(screen);
        { ProjectTries::Scope scope(catalog); ProjectTries::Attach(keyboard, id); }
        catalog.reset(); PredictRadix(keyboard); lv_obj_delete(keyboard);
        lvgl_runtime_t* runtime = nullptr; char error[512]{};
        Check(lvgl_runtime_load_memory_borrowed_assets(wire.data(), wire.size(), nullptr, &runtime, error, sizeof error), error);
        PredictRadix(lvgl_runtime_object(runtime, 0, 7)); lvgl_runtime_destroy(runtime);
    }
}
}
int main(int argc, char** argv)
{
    try {
        std::string id, sameId;
        auto tries = ProjectTries::Import(nlohmann::json::array(), "C:\\private\\sample.ngtr", kModel, sizeof kModel, &id);
        Check(tries.size() == 1 && tries[0]["name"] == "sample.ngtr", "Import retained an external path");
        Check(tries[0].contains("indexData"), "Import did not retain its generated index");
        auto duplicate = ProjectTries::Import(tries, "Other name.ngtr", kModel, sizeof kModel, &sameId);
        Check(duplicate == tries && sameId == id, "Import did not deduplicate byte-identical models");
        nlohmann::json document = {{"formatVersion", 2}, {"lvglVersion", "9.6.0"}, {"runtimeTarget", "9.6"},
            {"canvas", {{"width", 640}, {"height", 400}}}, {"tries", tries},
            {"extra", nlohmann::json::binary({0,1,255})},
            {"obj", {{{"oid", 7}, {"par", -1}, {"base", nlohmann::json::object()},
                       {"advancedKeyboard", {{"trieId", id}, {"targetOid", -1}, {"autoFocus", false}}}}}}};
        const auto bytes = Protobuf::Encode(EntityKind::Project, "project", document);
        auto owned = Protobuf::Decode(bytes);
        Check(owned.data["tries"][0]["data"].is_binary() && owned.data["tries"][0]["indexData"].is_binary(), "Wire trie payloads were not binary");
        Check(ProjectTries::Normalize(owned.data.at("tries")) == tries, "Binary catalog did not round-trip to canonical authoring data");
        auto borrowed = Protobuf::DecodeBorrowedAssets(bytes.data(), bytes.size());
        Check(borrowed.borrowedAssets.size() == 2 && borrowed.data["extra"].is_binary(), "Borrow mode captured unrelated binary data");
        for (const auto& item : borrowed.borrowedAssets) {
            Check(item.second.data >= bytes.data() && item.second.size <= bytes.size() &&
                  size_t(item.second.data - bytes.data()) <= bytes.size() - item.second.size,
                  "Borrowed trie bytes were copied or escaped the input range");
        }
        auto forged = borrowed.data;
        bool rejected = false;
        try { ProjectTries::Load(forged); } catch (const std::exception&) { rejected = true; }
        Check(rejected, "Borrowed markers without their trusted span table were accepted");
        lv_init(); auto* display = lv_display_create(640, 400);
        Check(display, "Cannot create display");
        auto* previous = lv_screen_active();
        {
            auto catalog = ProjectTries::Load(borrowed.data, borrowed.borrowedAssets);
            Check(!borrowed.data.contains("tries"), "Bulk catalog stayed in screen metadata");
            auto* keyboard = lv_advanced_keyboard_create(previous); Check(keyboard, "Cannot create keyboard");
            { ProjectTries::Scope scope(catalog); ProjectTries::Attach(keyboard, id, true, 0.3); }
            catalog.reset(); Predict(keyboard);
            ProjectTries::Attach(keyboard, id, false, 0.4); Predict(keyboard);
            lv_obj_delete(keyboard);
        }
        {
            auto temporary = bytes;
            auto decoded = Protobuf::DecodeBorrowedAssets(temporary.data(), temporary.size());
            auto catalog = ProjectTries::LoadOwned(decoded.data, decoded.borrowedAssets);
            std::fill(temporary.begin(), temporary.end(), 0); temporary.clear(); temporary.shrink_to_fit();
            auto* keyboard = lv_advanced_keyboard_create(previous); Check(keyboard, "Cannot create owned trie keyboard");
            { ProjectTries::Scope scope(catalog); ProjectTries::Attach(keyboard, id); }
            catalog.reset(); Predict(keyboard); lv_obj_delete(keyboard);
        }
        for (int cycle = 0; cycle < 3; ++cycle) {
            auto temporary = bytes; lvgl_runtime_t* runtime = nullptr; char error[512]{};
            Check(lvgl_runtime_load_memory(temporary.data(), temporary.size(), nullptr, &runtime, error, sizeof error), error);
            std::fill(temporary.begin(), temporary.end(), 0); temporary.clear(); temporary.shrink_to_fit();
            Predict(lvgl_runtime_object(runtime, 0, 7));
            lvgl_runtime_destroy(runtime); Check(lv_screen_active() == previous, "Owned runtime did not restore the previous screen");
            Check(lvgl_runtime_load_memory_borrowed_assets(bytes.data(), bytes.size(), nullptr, &runtime, error, sizeof error), error);
            Predict(lvgl_runtime_object(runtime, 0, 7));
            lvgl_runtime_destroy(runtime); Check(lv_screen_active() == previous, "Borrowed runtime did not restore the previous screen");
        }
        RadixAssets(previous);
        if (argc > 1) {
            std::ifstream input(argv[1]); nlohmann::json actual;
            Check(bool(input), "Cannot open supplied authored project"); input >> actual;
            Check(!ProjectTries::Normalize(actual.at("tries")).empty(), "Authored project model validation failed");
        }
        if (argc > 2) {
            std::ifstream input(argv[2], std::ios::binary);
            Check(bool(input), "Cannot open supplied authored Protobuf");
            const std::vector<char> actual((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            lvgl_runtime_t* runtime = nullptr; char error[512]{};
            Check(lvgl_runtime_load_memory_borrowed_assets(actual.data(), actual.size(), nullptr, &runtime, error, sizeof error), error);
            Check(lvgl_runtime_screen_count(runtime) != 0, "Authored Protobuf did not create a screen");
            lvgl_runtime_destroy(runtime);
        }
        lv_display_delete(display); lv_deinit();
        std::cout << "Trie v3/v4 import, structural rejection, binary wire data, trusted borrowing and owned lifetimes passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

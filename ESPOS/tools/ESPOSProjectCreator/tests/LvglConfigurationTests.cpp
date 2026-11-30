#include "LvglConfiguration.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace espos::creator;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-lvgl-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { check(fs::create_directory(root), "LVGL fixture must be new"); }
    ~Fixture() { try { if (fs::weakly_canonical(root).parent_path() == parent && root.filename().u8string().rfind(".espos-lvgl-tests-", 0) == 0) fs::remove_all(root); } catch (...) {} }
    void put(const std::string& data) { std::ofstream output(root / "project.json", std::ios::binary | std::ios::trunc); output << data; check(output.good(), "Cannot write LVGL metadata fixture"); }
};

std::string metadata(const Options& options)
{
    return std::string("{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"target\":\"") + target_info(options.board).id + "\",\"lvgl\":" +
        (options.lvgl ? "true" : "false") + detail::lvgl_metadata(options) + "}";
}

void test_validation()
{
    Options options;
    check(validate_lvgl_configuration(options).empty(), "Legacy display defaults rejected");
    check(detail::effective_lvgl_board(options) == "custom" && !detail::advance7_display(options), "Automatic S3 must use callbacks");
    options.board = Board::CrowPanelP4;
    check(detail::effective_lvgl_board(options) == "crowpanel_p4", "Automatic P4 must retain the existing port");
    options.lvgl_board = "custom";
    for (const bool enabled : {false, true}) {
        options.lvgl = enabled;
        for (const unsigned rotation : {0u, 90u, 180u, 270u}) { options.lvgl_rotation = rotation; check(validate_lvgl_configuration(options).empty(), "Valid rotation rejected"); }
        options.lvgl_rotation = 45; check(!validate_lvgl_configuration(options).empty(), "Invalid rotation accepted"); options.lvgl_rotation = 0;
        for (const unsigned dimension : {64u, 4096u}) { options.lvgl_width = options.lvgl_height = dimension; options.lvgl_buffer_lines = 1; check(validate_lvgl_configuration(options).empty(), "Dimension boundary rejected"); }
        for (auto member : {&Options::lvgl_width, &Options::lvgl_height}) {
            options.lvgl_width = options.lvgl_height = 600;
            for (const unsigned invalid : {0u, 63u, 4097u}) { options.*member = invalid; check(!validate_lvgl_configuration(options).empty(), "Invalid dimension accepted"); }
        }
        options.lvgl_width = 800; options.lvgl_height = 480;
        for (const unsigned valid : {1u, 128u}) { options.lvgl_buffer_lines = valid; check(validate_lvgl_configuration(options).empty(), "Buffer boundary rejected"); }
        for (const unsigned invalid : {0u, 129u}) { options.lvgl_buffer_lines = invalid; check(!validate_lvgl_configuration(options).empty(), "Invalid buffer size accepted"); }
        options.lvgl_height = 64; options.lvgl_buffer_lines = 65; check(!validate_lvgl_configuration(options).empty(), "Buffer larger than physical height accepted");
        options.lvgl_height = 480; options.lvgl_buffer_lines = 40;
    }
    options.lvgl_board = "crowpanel_advance_7_s3";
    check(!validate_lvgl_configuration(options).empty(), "Advance 7 accepted on P4");
    options.board = Board::GenericS3;
    check(validate_lvgl_configuration(options).empty() && detail::advance7_display(options), "Matching Advance 7 preset rejected");
    options.lvgl_width = 1024; check(!validate_lvgl_configuration(options).empty(), "Advance 7 accepted wrong physical size");
    options.lvgl = false; check(validate_lvgl_configuration(options).empty() && !detail::advance7_display(options), "Dormant hardware preset must not require matching hardware");
    options.lvgl = true; options.lvgl_board = "crowpanel_p4"; options.lvgl_height = 600;
    check(!validate_lvgl_configuration(options).empty(), "P4 preset accepted on S3");
    options.board = Board::CrowPanelP4; check(validate_lvgl_configuration(options).empty(), "Matching P4 preset rejected");
    options.lvgl_board = "unknown"; check(!validate_lvgl_configuration(options).empty(), "Unknown board accepted");
}

void test_serialization_and_loading()
{
    Fixture fixture;
    Options options;
    options.lvgl = true; options.lvgl_board = "crowpanel_advance_7_s3";
    options.lvgl_width = 800; options.lvgl_height = 480; options.lvgl_rotation = 270;
    options.lvgl_buffer_lines = 40; options.lvgl_double_buffer = true;
    options.lvgl_draw_buffers_in_psram = true;
    check(detail::lvgl_yaml(options).find("board: crowpanel_advance_7_s3") != std::string::npos &&
          detail::lvgl_yaml(options).find("double_buffer: true") != std::string::npos &&
          detail::lvgl_yaml(options).find("draw_buffers_in_psram: true") != std::string::npos, "YAML lost display configuration");
    const auto document = metadata(options);
    fixture.put(document);
    Options loaded; loaded.project_name = "preserve-other-settings";
    check(load_lvgl_configuration(fixture.root, loaded) && detail::lvgl_metadata(loaded) == detail::lvgl_metadata(options) && loaded.lvgl,
          "Display configuration did not load exactly");
    check(loaded.project_name == "preserve-other-settings", "Loading display settings changed unrelated options");
    loaded.board = Board::CrowPanelP4;
    check(load_lvgl_configuration(fixture.root, loaded) && loaded.board == Board::CrowPanelP4,
          "Loading a fixed preset must validate its saved target before the UI selects that CPU");
    const auto before = detail::lvgl_metadata(loaded);
    for (const auto& replacement : {std::pair<std::string, std::string>{"\"lvgl_settings_version\": 1", "\"lvgl_settings_version\": 2"},
            {"\"lvgl_width\": 800", "\"lvgl_width\": -1"}, {"\"lvgl_width\": 800", "\"lvgl_width\": 800.0"},
            {"\"lvgl_height\": 480", "\"lvgl_height\": 4294967296"}, {"\"lvgl_rotation\": 270", "\"lvgl_rotation\": 42"},
            {"\"lvgl_buffer_lines\": 40", "\"lvgl_buffer_lines\": 129"}, {"\"lvgl_double_buffer\": true", "\"lvgl_double_buffer\": 1"},
            {"\"lvgl_draw_buffers_in_psram\": true", "\"lvgl_draw_buffers_in_psram\": 1"},
            {"\"lvgl_draw_buffers_in_psram\": true", "\"lvgl_draw_buffers_in_psram\": \"true\""},
            {"\"lvgl_draw_buffers_in_psram\": true", "\"lvgl_draw_buffers_in_psram\": null"},
            {"\"target\":\"esp32s3\"", "\"target\":\"esp32p4\""},
            {"crowpanel_advance_7_s3", "unrecognized"}}) {
        auto invalid = document;
        const auto offset = invalid.find(replacement.first); check(offset != std::string::npos, "Invalid-metadata fixture token missing");
        invalid.replace(offset, replacement.first.size(), replacement.second);
        fixture.put(invalid);
        check(!load_lvgl_configuration(fixture.root, loaded) && detail::lvgl_metadata(loaded) == before && loaded.lvgl,
              "Invalid display metadata was accepted or partially changed options");
    }
    for (const auto* invalid : {"not JSON", "{\"format\":1,\"format\":1}", "{\"format\":1,\"generator\":\"Other\",\"lvgl\":true}"}) {
        fixture.put(invalid); check(!load_lvgl_configuration(fixture.root, loaded) && detail::lvgl_metadata(loaded) == before,
                                    "Malformed metadata partially changed display settings");
    }
    fixture.put("{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"lvgl\":true}");
    check(load_lvgl_configuration(fixture.root, loaded), "Legacy boolean-only metadata rejected");
    const Options defaults;
    check(!defaults.lvgl_draw_buffers_in_psram, "Draw buffers must default to internal RAM");
    check(detail::lvgl_metadata(loaded) == detail::lvgl_metadata(defaults) && loaded.lvgl,
          "Legacy metadata must restore the original display defaults");
    auto legacy = document;
    const std::string field = ",\n  \"lvgl_draw_buffers_in_psram\": true";
    const auto offset = legacy.find(field); check(offset != std::string::npos, "PSRAM metadata fixture field missing");
    legacy.erase(offset, field.size());
    fixture.put(legacy);
    loaded.lvgl_draw_buffers_in_psram = true;
    check(load_lvgl_configuration(fixture.root, loaded) && !loaded.lvgl_draw_buffers_in_psram &&
          loaded.lvgl_double_buffer && loaded.lvgl_buffer_lines == 40,
          "Version-1 display metadata without PSRAM preference must retain internal-buffer behavior");
}

void test_psram_target_selection()
{
    const std::set<std::string> supported{"esp32", "esp32s2", "esp32s3", "esp32p4",
        "esp32c5", "esp32c61", "esp32s31", "esp32h4"};
    Options options;
    options.lvgl = true; options.lvgl_board = "custom";
    check(detail::lvgl_yaml(options).find("draw_buffers_in_psram: false") != std::string::npos,
          "Default YAML must select internal draw buffers");
    for (const auto& target : supported_targets()) {
        options.board = target.board;
        const bool expected = supported.count(target.id) != 0;
        check(detail::lvgl_psram_supported(target.board) == expected, "PSRAM support does not match the ESP-IDF 6.1 target capabilities");
        options.lvgl_draw_buffers_in_psram = false;
        check(validate_lvgl_configuration(options).empty(), "Internal draw buffers must remain valid on every target");
        options.lvgl_draw_buffers_in_psram = true;
        const auto error = validate_lvgl_configuration(options);
        check(expected ? error.empty() : error.find("PSRAM") != std::string::npos,
              "Unsupported processor silently accepted active PSRAM draw buffers");
    }
    options.lvgl = false; options.board = Board::GenericC3;
    check(validate_lvgl_configuration(options).empty(), "Disabled LVGL must preserve a dormant PSRAM preference without enabling hardware");
}

void test_custom_psram_mode()
{
    Fixture fixture;
    Options options;
    options.board = Board::GenericS3; options.lvgl = true; options.lvgl_board = "custom";
    options.lvgl_width = 1024; options.lvgl_height = 600; options.lvgl_draw_buffers_in_psram = true;
    for (const auto* mode : {"automatic", "quad", "octal"}) {
        options.lvgl_psram_mode = mode;
        check(validate_lvgl_configuration(options).empty(), "A supported custom S3 PSRAM bus mode was rejected");
        check(detail::lvgl_yaml(options).find(std::string("psram_mode: ") + mode) != std::string::npos,
              "PSRAM bus mode was not serialized in YAML");
        fixture.put(metadata(options));
        Options loaded;
        check(load_lvgl_configuration(fixture.root, loaded) && loaded.lvgl_psram_mode == mode &&
              loaded.lvgl_width == 1024 && loaded.lvgl_height == 600,
              "PSRAM mode failed metadata loading or changed panel geometry");
    }
    auto legacy = metadata(options);
    const std::string field = ",\n  \"lvgl_psram_mode\": \"octal\"";
    const auto offset = legacy.find(field); check(offset != std::string::npos, "PSRAM-mode fixture field missing");
    legacy.erase(offset, field.size()); fixture.put(legacy);
    Options loaded = options;
    check(load_lvgl_configuration(fixture.root, loaded) && loaded.lvgl_psram_mode == "automatic",
          "Legacy metadata did not retain SDK-selected PSRAM mode");
    const auto previous = detail::lvgl_metadata(loaded);
    for (const auto* invalid : {"1", "true", "null", "\"unknown\""}) {
        auto document = metadata(options);
        const auto position = document.find("\"octal\"");
        document.replace(position, 7, invalid); fixture.put(document);
        check(!load_lvgl_configuration(fixture.root, loaded) && detail::lvgl_metadata(loaded) == previous,
              "Malformed PSRAM mode was accepted or partly applied");
    }
    options.board = Board::CrowPanelP4;
    check(!validate_lvgl_configuration(options).empty(), "An S3-only PSRAM bus override was accepted on P4");
    options.lvgl_draw_buffers_in_psram = false;
    check(validate_lvgl_configuration(options).empty(), "An inactive bus preference should remain remembered");
    options.board = Board::GenericS3; options.lvgl_board = "crowpanel_advance_7_s3";
    options.lvgl_width = 800; options.lvgl_height = 480; options.lvgl_draw_buffers_in_psram = true;
    check(!validate_lvgl_configuration(options).empty(), "A known board preset accepted a conflicting explicit memory mode");
    options.lvgl_psram_mode = "automatic";
    check(validate_lvgl_configuration(options).empty(), "A known board's own PSRAM mode was rejected");
}
}

int main()
{
    try { test_validation(); test_serialization_and_loading(); test_psram_target_selection(); test_custom_psram_mode(); std::cout << "LVGL preset, geometry, buffers, PSRAM placement/mode, persistence and atomic legacy metadata loading passed.\n"; return 0; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

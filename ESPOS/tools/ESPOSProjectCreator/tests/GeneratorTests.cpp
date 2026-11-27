#include "ProjectGenerator.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>

using namespace espos::creator;

namespace {
void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void put(const fs::path& path, const std::string& value)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << value;
    check(out.good(), "Could not write fixture");
}

std::string get(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    check(in.good(), "Expected generated file is missing");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::map<fs::path, std::string> snapshot(const fs::path& root)
{
    std::map<fs::path, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (entry.is_regular_file()) result.emplace(entry.path().lexically_relative(root), get(entry.path()));
    return result;
}

std::string compact(std::string value)
{
    value.erase(std::remove_if(value.begin(), value.end(), [](char character) {
        return character == ' ' || character == '\t' || character == '\r' || character == '\n';
    }), value.end());
    return value;
}

template <class Action> void fails(Action action)
{
    bool failed = false;
    try { action(); } catch (const std::exception&) { failed = true; }
    check(failed, "Expected an operation to fail safely");
}

struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root;
    Options options;

    Fixture()
    {
        static unsigned sequence = 0;
        root = parent / (".espos-generator-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(sequence++));
        check(fs::create_directory(root), "Fixture path must be new");
        options.source_root = root / "source";
        options.output_parent = root / fs::u8path("output with spaces \xc3\xa9");
        options.project_name = "test-project";
        options.board = Board::CrowPanelP4;
        fs::create_directory(options.source_root);
        fs::create_directory(options.output_parent);
        put(options.source_root / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.22)\nproject(ESPOS)\n");
        put(options.source_root / "main/CMakeLists.txt", "# fixture\n");
        put(options.source_root / "main/minimal.cpp", "// minimal\n");
        put(options.source_root / "main/main.cpp", "// full\n");
        put(options.source_root / "main/OOBE_AP.cpp", "// wifi integration\n");
        put(options.source_root / "third_party/freertos/CMakeLists.txt", "# kernel\n");
        put(options.source_root / "third_party/freertos/UPSTREAM.json", "{\"commit\":\"pinned-kernel\",\"files\":[{\"path\":\"CMakeLists.txt\"},{\"path\":\"LICENSE\"}]}\n");
        put(options.source_root / "third_party/freertos/LICENSE", "MIT\n");
        put(options.source_root / "third_party/freertos_libraries/README.ESPOS.md", "Selected components form a subset of the pinned package.\n");
        put(options.source_root / "third_party/freertos_libraries/UPSTREAM.json", "{\"libraries\":[]}\n");
        for (const auto* name : {"core_mqtt", "core_mqtt_agent", "core_sntp", "core_json", "core_pkcs11"}) {
            const auto component = options.source_root / "third_party/freertos_libraries/components" / name;
            put(component / "CMakeLists.txt", "# optional library\n");
            put(component / "upstream/source/library.c", "// pinned source\n");
            put(component / "upstream/LICENSE", "MIT\n");
        }
        put(options.source_root / "components/ngram_trie/CMakeLists.txt", "# prediction\n");
        put(options.source_root / "components/task_scheduler/CMakeLists.txt", "# independent task scheduler\n");
        put(options.source_root / "components/task_scheduler/include/espos/TaskScheduler.h", "// task API\n");
        put(options.source_root / "components/grasp/CMakeLists.txt", "# memory management\n");
        put(options.source_root / "components/grasp/include/Grasp.h", "// grasp API\n");
        put(options.source_root / "components/grasp/LICENSE.md", "MIT\n");
        put(options.source_root / "components/grasp/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/vault/CMakeLists.txt", "# password hashing\n");
        put(options.source_root / "components/vault/include/Vault.h", "// Vault API\n");
        put(options.source_root / "components/vault/LICENSE.md", "MIT\n");
        put(options.source_root / "components/vault/UPSTREAM.json", "{}\n");
        put(options.source_root / "components/vault/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/aspect/CMakeLists.txt", "# lifecycle orchestration\n");
        put(options.source_root / "components/aspect/include/Aspect.h", "// Aspect API\n");
        put(options.source_root / "components/aspect/LICENSE.md", "MIT\n");
        put(options.source_root / "components/aspect/UPSTREAM.json", "{}\n");
        put(options.source_root / "components/aspect/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/amqp/CMakeLists.txt", "# AMQP 0-9-1\n");
        put(options.source_root / "components/amqp/include/Amqp.h", "// AMQP API\n");
        put(options.source_root / "components/amqp/LICENSE.md", "MIT\n");
        put(options.source_root / "components/amqp/SPECIFICATION.json", "{}\n");
        put(options.source_root / "components/amqp/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/coap/CMakeLists.txt", "# CoAP\n");
        put(options.source_root / "components/coap/include/Coap.h", "// CoAP API\n");
        put(options.source_root / "components/coap/LICENSE.md", "MIT\n");
        put(options.source_root / "components/coap/SPECIFICATION.json", "{}\n");
        put(options.source_root / "components/coap/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/dds/CMakeLists.txt", "# DDS-XRCE\n");
        put(options.source_root / "components/dds/include/Dds.h", "// DDS-XRCE API\n");
        put(options.source_root / "components/dds/LICENSE.md", "MIT\n");
        put(options.source_root / "components/dds/UPSTREAM.json", "{}\n");
        put(options.source_root / "components/dds/vendor/client/LICENSE", "Apache-2.0\n");
        put(options.source_root / "components/dds/vendor/microcdr/LICENSE", "Apache-2.0\n");
        put(options.source_root / "components/dds/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/websocket/CMakeLists.txt", "# WebSocket\n");
        put(options.source_root / "components/websocket/include/WebSocket.h", "// WebSocket API\n");
        put(options.source_root / "components/websocket/LICENSE.md", "MIT\n");
        put(options.source_root / "components/fat_filesystem/CMakeLists.txt", "# SDK FAT filesystem\n");
        put(options.source_root / "components/fat_filesystem/include/FatFilesystem.h", "// FAT API\n");
        put(options.source_root / "components/fat_filesystem/LICENSE.md", "MIT\n");
        put(options.source_root / "components/fat_filesystem/tests/private.txt", "not application source\n");
        put(options.source_root / "docs/fat-filesystem.md", "# FAT filesystem guide\n");
        put(options.source_root / "examples/fat_filesystem/README.md", "# FAT examples\n");
        put(options.source_root / "components/websocket/tests/native/private.txt", "not application source\n");
        put(options.source_root / "docs/websocket.md", "# WebSocket guide\n");
        put(options.source_root / "examples/websocket/native/main.cpp", "// WebSocket example\n");
        put(options.source_root / "components/websocket/include/websocket/Server.h", "// Server API\n");
        put(options.source_root / "components/websocket/src/Server.cpp", "// Server implementation\n");
        put(options.source_root / "docs/websocket-server.md", "# WebSocket server guide\n");
        put(options.source_root / "examples/websocket/server_native/main.cpp", "// Server example\n");
        put(options.source_root / "examples/websocket/browser/index.html", "<!doctype html><title>Browser example</title>\n");
        put(options.source_root / "examples/websocket/server_esp_idf/server.key", "PRIVATE TEST MARKER\n");
        put(options.source_root / "components/lwm2m/CMakeLists.txt", "# LwM2M\n");
        put(options.source_root / "components/lwm2m/include/Lwm2m.h", "// LwM2M API\n");
        put(options.source_root / "components/lwm2m/LICENSE.md", "MIT\n");
        put(options.source_root / "components/lwm2m/UPSTREAM.json", "{}\n");
        put(options.source_root / "components/lwm2m/vendor/wakaama/LICENSE.BSD-3-Clause", "BSD-3-Clause\n");
        put(options.source_root / "components/lwm2m/vendor/wakaama/LICENSE.EPL-2", "EPL-2.0\n");
        put(options.source_root / "components/lwm2m/vendor/wakaama/NOTICE.md", "Upstream notices\n");
        put(options.source_root / "components/lwm2m/vendor/wakaama/tests/vendor-test.c", "// pinned snapshot\n");
        put(options.source_root / "components/lwm2m/tests/native/private.txt", "not application source\n");
        put(options.source_root / "components/cron_scheduler/CMakeLists.txt", "# built-in cron\n");
        put(options.source_root / "components/cron_scheduler/include/espos/CronScheduler.h", "// cron API\n");
        put(options.source_root / "components/cron_scheduler/tests/build-p4/private.txt", "not application source\n");
        put(options.source_root / "components/espos_trace/CMakeLists.txt", "# recorder\n");
        put(options.source_root / "components/espos_trace/include/espos/Trace.h", "// recorder API\n");
        put(options.source_root / "Keyboard/AdvancedKeyboard/PredictionModel.cpp", "// headless dependency\n");
        put(options.source_root / "Keyboard/idf_component.yml", "dependencies: {}\n");
        put(options.source_root / "Keyboards/en-US-qwerty.json", "{}\n");
        put(options.source_root / "examples/freertos-crowpanel.defaults", "CONFIG_ESP32P4_REV_MIN_100=y\n");
        put(options.source_root / "tools/platformio/fat_image.py", "# PlatformIO FAT image integration\n");
        for (const auto* name : {"partitions.crowpanel.csv", "partitions.ngram.csv", "sdkconfig.crowpanel.defaults",
                 "sdkconfig.freertos-minimal.defaults", "sdkconfig.keyboard-languages.defaults",
                 "sdkconfig.ngram.defaults", "sdkconfig.ngram-psram.defaults"}) put(options.source_root / name, "# defaults\n");
        for (const auto* name : {"espos_config.py", "requirements.txt", "pack_ngram_partition.py", "build_ngtr_index.py", "fat_storage_targets.json"})
            put(options.source_root / "tools/python" / name, "# tool\n");
        std::string network_inventory = "{\"commit\":\"pinned-radio\",\"files\":[";
        for (const auto* name : {"esp_wifi", "wpa_supplicant", "lwip", "esp_netif", "esp_netif_stack",
                 "esp_event", "esp_http_server", "nvs_flash", "esp_phy", "esp_coex"})
        {
            put(options.source_root / "third_party/wifi/components" / name / "CMakeLists.txt", "# network\n");
            network_inventory += "{\"path\":\"components/" + std::string(name) + "/CMakeLists.txt\"},";
        }
        network_inventory += "{\"path\":\"LICENSE\"},{\"path\":\"components/esp_wifi/lib/esp32s3/libcore.a\"},"
            "{\"path\":\"components/esp_phy/esp32s3/phy.bin\"},{\"path\":\"components/nvs_flash/testdata/old.bin\"},"
            "{\"path\":\"components/lwip/.vscode/c_cpp_properties.json\"}]}\n";
        put(options.source_root / "third_party/wifi/UPSTREAM.json", network_inventory);
        put(options.source_root / "third_party/wifi/LICENSE", "Apache-2.0\n");
        put(options.source_root / "third_party/wifi/components/esp_wifi/lib/esp32s3/libcore.a", std::string("\0LIB", 4));
        put(options.source_root / "third_party/wifi/components/esp_phy/esp32s3/phy.bin", std::string("\0PHY", 4));
        put(options.source_root / "third_party/wifi/components/nvs_flash/testdata/old.bin", std::string("\0NVS", 4));
        put(options.source_root / "third_party/wifi/components/lwip/.vscode/c_cpp_properties.json", "{\"upstream\":true}\n");
        put(options.source_root / "third_party/wifi/components/lwip/.vscode/user-settings.json", "private user settings\n");
        put(options.source_root / "third_party/wifi/components/lwip/local_extension.cpp", "// deliberate local source\n");
    }

    ~Fixture()
    {
        try {
            if (fs::weakly_canonical(root).parent_path() == parent
                && root.filename().u8string().rfind(".espos-generator-tests-", 0) == 0) fs::remove_all(root);
        } catch (...) { }
    }
};

void test_validation()
{
    Fixture fixture;
    auto& options = fixture.options;
    check(validate(options).empty(), "Default fixture should validate");
    for (const auto* invalid : {"", "../escape", "/absolute", "a/b", "a\\b", "con", "nul", "com1", "lpt9", "name.", "UpperCase", "space name", "-node"}) {
        options.project_name = invalid;
        check(!validate(options).empty(), "Invalid project name was accepted");
    }
    options.project_name = "safe-node_01";
    check(validate(options).empty(), "Portable ASCII project name should work");
    options.lvgl = true;
    check(!validate(options).empty(), "Minimal profile must reject LVGL");
    options.profile = Profile::Full;
    check(validate(options).empty(), "CrowPanel full should allow LVGL");
    options.board = Board::GenericS3;
    check(validate(options).empty(), "Generic S3 full should allow LVGL independently of display wiring");
    options.lvgl = false;
    options.output_parent = options.source_root;
    check(!validate(options).empty(), "Nested source export must be refused");
}

void test_processor_catalog_and_export_matrix()
{
    check(Options{}.board == Board::GenericS3, "A new project must default to ESP32-S3");
    const auto& processors = supported_targets();
    check(processors.size() == 13, "Catalog must include ESP-IDF 6.1 processors and preview processors, excluding host Linux");
    std::set<std::string> identifiers;
    unsigned previews = 0;
    for (const auto& processor : processors) {
        check(identifiers.insert(processor.id).second, "Processor IDs must be unique");
        check(board_for_target(processor.id) == processor.board, "Processor selection did not round-trip");
        check(&target_info(processor.board) == &processor, "Board lookup did not return its catalog entry");
        if (processor.preview) ++previews;
        for (const bool platformio : {false, true}) {
            Fixture fixture;
            auto& options = fixture.options;
            options.board = processor.board;
            options.profile = Profile::Full;
            options.lvgl = true;
            options.output_parent = fixture.root / "processor-output";
            fs::create_directory(options.output_parent);
            options.platformio = platformio;
            if (platformio && (!processor.platformio_board || !*processor.platformio_board)) {
                check(validate(options).find("PlatformIO") != std::string::npos,
                      "Unsupported preview PlatformIO export needs an explicit error");
                fails([&] { espos::creator::generate(options); });
                continue;
            }
            check(validate(options).empty(), "A full processor/LVGL configuration was rejected");
            const auto project = espos::creator::generate(options).project_directory;
            check(get(project / "project.json").find(std::string("\"target\": \"") + processor.id + "\"") != std::string::npos,
                  "Export metadata has the wrong processor");
            check(get(project / "CMakePresets.json").find(std::string("\"IDF_TARGET\": \"") + processor.id + "\"") != std::string::npos,
                  "Native preset has the wrong processor");
            check(get(project / "espos.yaml").find("lvgl:\n  enabled: true") != std::string::npos,
                  "LVGL was lost for a selected processor");
            check(validate_regeneration(options).empty(), "A newly exported processor cannot be regenerated");
            if (platformio) {
                const auto ini = get(project / "platformio.ini");
                check(ini.find(std::string("board = ") + processor.platformio_board) != std::string::npos,
                      "PlatformIO export used another processor's board");
                const bool riscv = std::string(processor.compiler).rfind("riscv32-", 0) == 0;
                check(ini.find(riscv ? "toolchain-riscv32-esp@" : "toolchain-xtensa-esp-elf@") != std::string::npos,
                      "PlatformIO export selected the wrong architecture compiler");
            }
            options.lvgl = false;
            regenerate(options);
            check(get(project / "espos.yaml").find("lvgl:\n  enabled: false") != std::string::npos,
                  "Regeneration did not update this processor's settings");
        }
        if (!processor.wifi) {
            Fixture fixture;
            fixture.options.board = processor.board;
            fixture.options.wifi = true;
            check(validate(fixture.options).find("Wi-Fi") != std::string::npos,
                  "A processor without a Wi-Fi radio accepted Wi-Fi settings");
        }
    }
    check(previews == 3, "SDK preview processor status was lost");
    fails([] { board_for_target("esp32-unknown"); });
    fails([] { target_info(static_cast<Board>(999)); });
}

void test_minimal_export()
{
    Fixture fixture;
    const auto& options = fixture.options;
    put(options.source_root / "build/old.bin", "build state");
    put(options.source_root / "Trie/private.ngtr", "user corpus model");
    put(options.source_root / "Corpus/private.txt", "private corpus");
    put(options.source_root / "tools/CorpusCrawler/Settings.json", "desktop settings");
    put(options.source_root / "sdkconfig", "CONFIG_WIFI_PASSWORD=private\n");
    put(options.source_root / "dependencies.lock", "target: old-board\n");
    put(options.source_root / "main/.env", "PASSWORD=private\n");
    put(options.source_root / "main/credentials.json", "private\n");
    put(options.source_root / "main/build/leak.cpp", "build output\n");
    put(options.source_root / "main/Build/leak.cpp", "capitalized build output\n");
    put(options.source_root / "main/private.PEM", "private key fixture\n");
    put(options.source_root / "third_party/freertos/__pycache__/vendor.pyc", "cache\n");
    const auto original = get(options.source_root / "CMakeLists.txt");
    const auto source_before = snapshot(options.source_root);
    Progress last;
    const auto result = espos::creator::generate(options, [&](const Progress& progress) {
        check(progress.files_done >= last.files_done, "Progress moved backwards");
        check(progress.bytes_done <= progress.total_bytes, "Progress bytes exceeded total");
        last = progress;
    });
    const auto destination = result.project_directory;
    check(destination == fs::canonical(options.output_parent) / options.project_name, "Wrong output directory");
    check(get(options.source_root / "CMakeLists.txt") == original, "Source CMake was modified");
    check(snapshot(options.source_root) == source_before, "Source file inventory or bytes changed during export");
    check(get(destination / "CMakeLists.txt").find("project(test-project)") != std::string::npos, "Chosen app name not used");
    check(get(destination / "espos.yaml") == yaml(options), "Exported YAML differs from preview");
    check(get(destination / "espos.yaml").find("profile: minimal") != std::string::npos, "Wrong profile");
    check(get(destination / "CMakePresets.json").find("examples/freertos-crowpanel.defaults") != std::string::npos, "Minimal P4 defaults missing");
    check(get(destination / "CMakePresets.json").find(options.source_root.u8string()) == std::string::npos, "Preset embeds source checkout path");
    check(get(destination / "third_party/freertos/LICENSE") == "MIT\n", "Kernel license missing");
    check(fs::is_regular_file(destination / "components/cron_scheduler/include/espos/CronScheduler.h"), "Built-in cron API missing from minimal export");
    check(!fs::exists(destination / "components/cron_scheduler/tests"), "Cron test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/grasp/include/Grasp.h"), "Grasp API missing from minimal export");
    check(fs::is_regular_file(destination / "components/grasp/LICENSE.md"), "Grasp license missing from export");
    check(!fs::exists(destination / "components/grasp/tests"), "Grasp test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/vault/include/Vault.h"), "Vault API missing from export");
    check(fs::is_regular_file(destination / "components/vault/LICENSE.md"), "Vault license missing from export");
    check(fs::is_regular_file(destination / "components/vault/UPSTREAM.json"), "Vault provenance missing from export");
    check(!fs::exists(destination / "components/vault/tests"), "Vault test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/aspect/include/Aspect.h"), "Aspect API missing from export");
    check(fs::is_regular_file(destination / "components/aspect/LICENSE.md"), "Aspect license missing from export");
    check(fs::is_regular_file(destination / "components/aspect/UPSTREAM.json"), "Aspect provenance missing from export");
    check(!fs::exists(destination / "components/aspect/tests"), "Aspect test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/amqp/include/Amqp.h"), "AMQP API missing from export");
    check(fs::is_regular_file(destination / "components/amqp/LICENSE.md"), "AMQP license missing from export");
    check(fs::is_regular_file(destination / "components/amqp/SPECIFICATION.json"), "AMQP specification provenance missing from export");
    check(!fs::exists(destination / "components/amqp/tests"), "AMQP test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/coap/include/Coap.h"), "CoAP API missing from export");
    check(fs::is_regular_file(destination / "components/coap/LICENSE.md"), "CoAP license missing from export");
    check(fs::is_regular_file(destination / "components/coap/SPECIFICATION.json"), "CoAP specification provenance missing from export");
    check(!fs::exists(destination / "components/coap/tests"), "CoAP test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/dds/include/Dds.h"), "DDS-XRCE API missing from export");
    check(fs::is_regular_file(destination / "components/dds/LICENSE.md"), "DDS-XRCE wrapper license missing from export");
    check(fs::is_regular_file(destination / "components/dds/UPSTREAM.json"), "DDS-XRCE provenance missing from export");
    check(fs::is_regular_file(destination / "components/dds/vendor/client/LICENSE") &&
          fs::is_regular_file(destination / "components/dds/vendor/microcdr/LICENSE"), "DDS-XRCE dependency licenses missing from export");
    check(!fs::exists(destination / "components/dds/tests"), "DDS-XRCE test workspaces leaked into export");
    check(fs::is_regular_file(destination / "components/lwm2m/include/Lwm2m.h"), "LwM2M API missing from export");
    check(fs::is_regular_file(destination / "components/lwm2m/LICENSE.md"), "LwM2M wrapper license missing from export");
    check(fs::is_regular_file(destination / "components/lwm2m/UPSTREAM.json"), "LwM2M provenance missing from export");
    check(fs::is_regular_file(destination / "components/lwm2m/vendor/wakaama/LICENSE.BSD-3-Clause") &&
          fs::is_regular_file(destination / "components/lwm2m/vendor/wakaama/LICENSE.EPL-2") &&
          fs::is_regular_file(destination / "components/lwm2m/vendor/wakaama/NOTICE.md"), "LwM2M dependency notices missing from export");
    check(fs::is_regular_file(destination / "components/lwm2m/vendor/wakaama/tests/vendor-test.c"), "Pinned LwM2M vendor snapshot was filtered");
    check(!fs::exists(destination / "components/lwm2m/tests"), "LwM2M test workspaces leaked into export");
    check(fs::exists(destination / "Keyboard/AdvancedKeyboard/PredictionModel.cpp"), "Headless prediction source missing");
    check(!fs::exists(destination / "third_party/wifi"), "Disabled Wi-Fi should be omitted");
    check(!fs::exists(destination / "platformio.ini"), "PlatformIO must be opt-in");
    check(!fs::exists(destination / "boards/espos-crowpanel-p4.json"), "Unselected PlatformIO board artifact was created");
    check(!fs::exists(destination / "tools/platformio/espos_prepare.py"), "Unselected PlatformIO hook was created");
    check(!fs::exists(destination / "tools/platformio/ensure_yaml.py"), "Unselected PlatformIO Python bootstrap was created");
    check(get(destination / "CMakeLists.txt").find("ESPOS_PLATFORMIO") == std::string::npos,
          "Native export unexpectedly contains PlatformIO bootstrap logic");
    check(compact(get(destination / "project.json")).find("\"platformio\":false") != std::string::npos,
          "Metadata must record PlatformIO as disabled");
    for (const auto* excluded : {"build", "Trie", "Corpus", "sdkconfig", "dependencies.lock", "tools/CorpusCrawler",
             "main/.env", "main/credentials.json", "main/build", "main/Build", "main/private.PEM", "third_party/freertos/__pycache__"})
        check(!fs::exists(destination / excluded), "Private/generated data leaked into export");
    check(last.files_done == result.files && last.total_files == result.files, "Final file progress incorrect");
    check(last.bytes_done == result.bytes && last.total_bytes == result.bytes, "Final byte progress incorrect");
    put(destination / "user-code.txt", "keep me");
    fails([&] { espos::creator::generate(options); });
    check(get(destination / "user-code.txt") == "keep me", "Existing project was overwritten");
}

void test_full_wifi_export()
{
    Fixture fixture;
    auto& options = fixture.options;
    options.profile = Profile::Full;
    options.lvgl = true;
    options.wifi = true;
    const auto result = espos::creator::generate(options);
    const auto& destination = result.project_directory;
    check(get(destination / "espos.yaml").find("profile: full") != std::string::npos, "Full profile missing");
    check(get(destination / "espos.yaml").find("enabled: true") != std::string::npos, "Feature flags missing");
    check(get(destination / "CMakePresets.json").find("sdkconfig.crowpanel.defaults") != std::string::npos, "P4 display/PSRAM defaults missing");
    check(get(destination / "third_party/wifi/UPSTREAM.json") == get(options.source_root / "third_party/wifi/UPSTREAM.json"), "Wi-Fi provenance changed");
    check(get(destination / "third_party/wifi/components/esp_wifi/lib/esp32s3/libcore.a") == std::string("\0LIB", 4), "Radio archive bytes changed");
    check(get(destination / "third_party/wifi/components/esp_phy/esp32s3/phy.bin") == std::string("\0PHY", 4), "PHY binary omitted");
    check(get(destination / "third_party/wifi/components/nvs_flash/testdata/old.bin") == std::string("\0NVS", 4), "NVS baseline fixture omitted");
    check(get(destination / "third_party/wifi/components/lwip/.vscode/c_cpp_properties.json") == "{\"upstream\":true}\n", "Pinned upstream configuration omitted");
    check(!fs::exists(destination / "third_party/wifi/components/lwip/.vscode/user-settings.json"), "Unlisted user settings were exported");
    check(get(destination / "third_party/wifi/components/lwip/local_extension.cpp") == "// deliberate local source\n", "Local source additions were lost");
    check(get(destination / "README.md").find("external radio") != std::string::npos, "P4 transport limitation missing");
}

void test_generic_s3()
{
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.profile = Profile::Full;
    const auto result = espos::creator::generate(fixture.options);
    check(get(result.project_directory / "CMakePresets.json").find("esp32s3") != std::string::npos, "S3 target missing");
    check(get(result.project_directory / "sdkconfig.project.defaults").find("partitions.ngram.csv") != std::string::npos, "Headless partition defaults missing");
}

void test_lvgl_s3_export_and_regeneration()
{
    for (const bool platformio : {false, true}) {
        Fixture fixture;
        auto& options = fixture.options;
        options.output_parent = fixture.root / "lvgl-output";
        fs::create_directory(options.output_parent);
        options.board = Board::GenericS3;
        options.profile = Profile::Full;
        options.lvgl = true;
        options.platformio = platformio;
        check(validate(options).empty(), "Full S3 LVGL export should validate for either backend");
        const auto destination = espos::creator::generate(options).project_directory;
        const auto check_s3_settings = [&] {
            check(get(destination / "espos.yaml") == yaml(options), "S3 LVGL YAML lost the selected settings");
            const auto metadata = compact(get(destination / "project.json"));
            check(metadata.find("\"target\":\"esp32s3\"") != std::string::npos &&
                  metadata.find("\"lvgl\":true") != std::string::npos,
                  "S3 LVGL metadata has a stale target or disabled LVGL");
            const auto presets = get(destination / "CMakePresets.json");
            check(presets.find("esp32s3") != std::string::npos &&
                  presets.find("sdkconfig.project.defaults") != std::string::npos &&
                  presets.find("sdkconfig.crowpanel.defaults") == std::string::npos,
                  "S3 LVGL must use S3 defaults rather than CrowPanel hardware defaults");
            if (platformio) {
                const auto ini = get(destination / "platformio.ini");
                check(ini.find("esp32-s3-devkitc-1") != std::string::npos &&
                      ini.find("sdkconfig.project.defaults") != std::string::npos &&
                      ini.find("sdkconfig.crowpanel.defaults") == std::string::npos,
                      "PlatformIO S3 LVGL must retain its target and board defaults");
            }
        };
        check_s3_settings();
        put(destination / "main/main.cpp", "// preserve application display integration\n");
        put(destination / "main/custom.cpp", "// preserve unrelated user source\n");
        options.board = Board::CrowPanelP4;
        regenerate(options);
        check(get(destination / "CMakePresets.json").find("sdkconfig.crowpanel.defaults") != std::string::npos,
              "P4 LVGL regeneration must retain its supported display defaults");
        options.board = Board::GenericS3;
        check(validate_regeneration(options).empty(), "LVGL must remain valid when changing from P4 to S3");
        regenerate(options);
        check_s3_settings();
        check(get(destination / "main/main.cpp") == "// preserve application display integration\n" &&
              get(destination / "main/custom.cpp") == "// preserve unrelated user source\n",
              "Changing LVGL targets replaced application code");
    }
}

void test_platformio_export()
{
    Fixture fixture;
    const auto source_before = snapshot(fixture.options.source_root);
    const auto native = espos::creator::generate(fixture.options);
    const auto original_yaml = get(native.project_directory / "espos.yaml");
    const auto original_presets = get(native.project_directory / "CMakePresets.json");
    fixture.options.output_parent = fixture.root / "platformio-output";
    fs::create_directory(fixture.options.output_parent);
    fixture.options.platformio = true;
    const auto generated = espos::creator::generate(fixture.options);
    const auto& destination = generated.project_directory;
    const auto ini = compact(get(destination / "platformio.ini"));
    const auto board = compact(get(destination / "boards/espos-crowpanel-p4.json"));
    const auto yaml_bootstrap = get(destination / "tools/platformio/ensure_yaml.py");
    const auto cmake = get(destination / "CMakeLists.txt");
    check(!fs::exists(destination / "tools/platformio/espos_prepare.py"),
          "Direct PlatformIO export should not require a preparation hook");
    check(ini.find("-DESPOS_PLATFORMIO=ON") != std::string::npos,
          "PlatformIO must enable its Python environment preparation");
    check(yaml_bootstrap.find("sys.executable") != std::string::npos,
          "PyYAML bootstrap must use the actual ESP-IDF Python interpreter");
    check(yaml_bootstrap.find("ensurepip") != std::string::npos
          && yaml_bootstrap.find("PyYAML==6.0.3") != std::string::npos,
          "PlatformIO Python bootstrap must install the pinned PyYAML dependency");
    const auto bootstrap_guard = cmake.find("if(ESPOS_PLATFORMIO)");
    check(bootstrap_guard != std::string::npos && bootstrap_guard < cmake.find("project("),
          "PlatformIO bootstrap must run before ESP-IDF project configuration");
    check(cmake.find("tools/platformio/ensure_yaml.py") != std::string::npos
          && cmake.find("${PYTHON}") != std::string::npos,
          "CMake must prepare YAML support in the selected IDF Python environment");
    check(ini.find("[platformio]") != std::string::npos && ini.find("src_dir=main") != std::string::npos,
          "PlatformIO must use the existing ESP-IDF main component");
    check(ini.find("[env:espos]") != std::string::npos && ini.find("framework=espidf") != std::string::npos,
          "PlatformIO ESP-IDF build environment missing");
    check(ini.find("platform=https://github.com/pioarduino/platform-espressif32/releases/download/61.04.00/platform-espressif32.zip") != std::string::npos,
          "PlatformIO platform version is not pinned to the compatible baseline");
    check(ini.find("framework-espidf@4.60100.0") != std::string::npos,
          "PlatformIO framework must match ESP-IDF 6.1.0");
    check(ini.find("15.2.0+20251204") != std::string::npos,
          "PlatformIO must select the compatible GCC 15 toolchain");
    check(ini.find("board=espos-crowpanel-p4") != std::string::npos,
          "CrowPanel PlatformIO board was not selected");
    check(board.find("\"mcu\":\"esp32p4\"") != std::string::npos,
          "CrowPanel board targets the wrong MCU");
    check(board.find("\"flash_size\":\"16MB\"") != std::string::npos,
          "CrowPanel board must retain its 16 MiB flash");
    check(ini.find("-DSDKCONFIG_DEFAULTS=examples/freertos-crowpanel.defaults") != std::string::npos,
          "Minimal CrowPanel defaults are not forwarded to PlatformIO");
    check(get(destination / "espos.yaml") == original_yaml, "PlatformIO export changed firmware configuration");
    check(get(destination / "CMakePresets.json") == original_presets, "PlatformIO export replaced native CMake presets");
    check(compact(get(destination / "project.json")).find("\"platformio\":true") != std::string::npos,
          "Metadata must record PlatformIO as enabled");
    check(generated.build_instructions.find("pio run") != std::string::npos,
          "PlatformIO build instructions missing");
    check(get(destination / "README.md").find("pio run") != std::string::npos,
          "Generated README does not explain PlatformIO builds");
    for (const auto* name : {"platformio.ini", "boards/espos-crowpanel-p4.json", "tools/platformio/ensure_yaml.py"}) {
        const auto content = get(destination / name);
        check(content.find(fixture.options.source_root.u8string()) == std::string::npos,
              "PlatformIO export embeds the source checkout path");
        check(content.find(fixture.options.output_parent.u8string()) == std::string::npos,
              "PlatformIO export embeds a machine-specific output path");
    }
    check(snapshot(fixture.options.source_root) == source_before, "PlatformIO export modified its source baseline");
}

void test_platformio_profile_defaults()
{
    for (const bool display : {false, true}) {
        Fixture fixture;
        fixture.options.output_parent = fixture.root / "platformio-output";
        fs::create_directory(fixture.options.output_parent);
        fixture.options.platformio = true;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = display;
        fixture.options.wifi = display;
        const auto generated = espos::creator::generate(fixture.options);
        const auto& destination = generated.project_directory;
        const auto config = get(destination / "platformio.ini");
        const auto defaults = display ? "sdkconfig.crowpanel.defaults" : "sdkconfig.project.defaults";
        check(config.find(defaults) != std::string::npos, "Full CrowPanel build defaults were not forwarded to PlatformIO");
        check(get(destination / "CMakePresets.json").find(defaults) != std::string::npos,
              "PlatformIO and native builds disagree on CrowPanel defaults");
        check(get(destination / "platformio.ini").find("partitions.crowpanel.csv") != std::string::npos,
              "Full CrowPanel PlatformIO partition table missing");
    }
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        Fixture fixture;
        fixture.options.output_parent = fixture.root / "platformio-output";
        fs::create_directory(fixture.options.output_parent);
        fixture.options.platformio = true;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = profile;
        const auto generated = espos::creator::generate(fixture.options);
        const auto& destination = generated.project_directory;
        const auto ini = compact(get(destination / "platformio.ini"));
        check(ini.find("board=esp32-s3-devkitc-1") != std::string::npos,
              "Generic ESP32-S3 PlatformIO board missing");
        check(!fs::exists(destination / "boards/espos-crowpanel-p4.json"),
              "S3 export unexpectedly included the CrowPanel board");
        const auto config = get(destination / "platformio.ini");
        check(config.find("sdkconfig.project.defaults") != std::string::npos,
              "S3 project defaults were not forwarded to PlatformIO");
        check(ini.find("board_build.flash_size=2MB") != std::string::npos
              && ini.find("board_upload.flash_size=2MB") != std::string::npos,
              "Generic S3 PlatformIO flash must match the native ESP-IDF default");
        if (profile == Profile::Full)
            check(get(destination / "platformio.ini").find("partitions.ngram.csv") != std::string::npos,
                  "Full S3 PlatformIO partition table missing");
    }
}

void test_platformio_path_constraints()
{
    Fixture fixture;
    check(validate(fixture.options).empty(), "Native projects must retain support for output paths with spaces");
    fixture.options.platformio = true;
    check(!validate(fixture.options).empty(), "PlatformIO must reject an unsupported output path with spaces");
    fixture.options.output_parent = fixture.root / "platformio-output";
    fs::create_directory(fixture.options.output_parent);
    check(validate(fixture.options).empty(), "PlatformIO should accept an output path without spaces");
    const auto source_with_spaces = fixture.root / "source with spaces";
    fs::rename(fixture.options.source_root, source_with_spaces);
    fixture.options.source_root = source_with_spaces;
    check(validate(fixture.options).empty(), "PlatformIO should permit source baseline paths with spaces");
}

void test_cancel_and_failed_callback()
{
    Fixture fixture;
    std::atomic_bool cancel{true};
    fails([&] { espos::creator::generate(fixture.options, {}, &cancel); });
    check(fs::is_empty(fixture.options.output_parent), "Pre-cancelled generation left files behind");
    cancel = false;
    fails([&] {
        espos::creator::generate(fixture.options, [&](const Progress& progress) { if (progress.files_done >= 2) cancel = true; }, &cancel);
    });
    check(fs::is_empty(fixture.options.output_parent), "Cancelled generation left a stage or project behind");
    fails([&] {
        espos::creator::generate(fixture.options, [](const Progress& progress) { if (progress.files_done >= 2) throw std::runtime_error("callback failed"); });
    });
    check(fs::is_empty(fixture.options.output_parent), "Failed generation did not clean its own stage");
}

void test_source_links()
{
    Fixture fixture;
    put(fixture.root / "outside.cpp", "must not follow\n");
    std::error_code error;
    fs::create_symlink(fixture.root / "outside.cpp", fixture.options.source_root / "main/linked.cpp", error);
    if (error) {
        std::cout << "SKIP source symlink fixture: " << error.message() << '\n';
        return;
    }
    fails([&] { espos::creator::generate(fixture.options); });
    check(fs::is_empty(fixture.options.output_parent), "Rejected source link left output behind");
    check(get(fixture.root / "outside.cpp") == "must not follow\n", "External link target was changed");
}

void test_destination_created_during_export()
{
    Fixture fixture;
    const auto destination = fixture.options.output_parent / fixture.options.project_name;
    bool appeared = false;
    fails([&] {
        espos::creator::generate(fixture.options, [&](const Progress& progress) {
            if (!appeared && progress.files_done > 0) {
                fs::create_directory(destination);
                put(destination / "concurrent-user-file.txt", "preserve concurrent project\n");
                appeared = true;
            }
        });
    });
    check(appeared, "Concurrent destination fixture was not exercised");
    check(get(destination / "concurrent-user-file.txt") == "preserve concurrent project\n", "Concurrent output was replaced");
    check(std::distance(fs::directory_iterator(fixture.options.output_parent), fs::directory_iterator{}) == 1,
          "Concurrent-output failure left a staging directory");
}

void test_unknown_source_version()
{
    Fixture fixture;
    put(fixture.options.source_root / "CMakeLists.txt", "project(UnexpectedSourceVersion)\n");
    fails([&] { espos::creator::generate(fixture.options); });
    check(fs::is_empty(fixture.options.output_parent), "Unsupported CMake source left an export behind");
    check(get(fixture.options.source_root / "CMakeLists.txt") == "project(UnexpectedSourceVersion)\n", "Unsupported source was modified");
}

bool backup_contains(const fs::path& directory, const fs::path& name, const std::string& value)
{
    for (const auto& entry : fs::recursive_directory_iterator(directory))
        if (entry.is_regular_file() && entry.path().filename() == name && get(entry.path()) == value) return true;
    return false;
}

void test_regeneration_preserves_code_and_yaml()
{
    Fixture fixture;
    auto& options = fixture.options;
    const auto destination = espos::creator::generate(options).project_directory;
    const auto source_before = snapshot(options.source_root);
    const auto original_metadata = get(destination / "project.json");
    const std::string custom_yaml =
        "# Keep the user's hardware configuration.\n"
        "espos:\n  name: \"test-project\"\n  profile: minimal\n"
        "\nwifi:\n  enabled: false\n  hostname: my-device\n"
        "\nlvgl:\n  enabled: false\n"
        "\ni2c:\n  - id: sensor_bus\n    sda: 17\n    scl: 18\n"
        "drivers:\n  - type: temperature\n    bus: sensor_bus\n"
        "custom:\n  value: keep-this\n";
    put(destination / "espos.yaml", custom_yaml);
    put(destination / "main/minimal.cpp", "// user's application edits\n");
    put(destination / "main/custom.cpp", "// added by the user\n");
    put(destination / ".git/config", "[core]\nrepositoryformatversion=0\n");
    put(destination / ".creator/last-build.log", "preserved prior build log\n");
    options.profile = Profile::Full;
    options.wifi = true;
    options.lvgl = true;
    check(validate_regeneration(options).empty(), "A generated project must support changing its settings");
    check(!validate(options).empty(), "Creation must still reject an existing project");
    const auto result = regenerate(options);
    check(result.project_directory == destination, "Regeneration changed the project directory");
    check(!result.backup_directory.empty() && fs::is_directory(result.backup_directory),
          "Regeneration must report its retained backup directory");
    check(backup_contains(result.backup_directory, "espos.yaml", custom_yaml), "Original user YAML was not backed up");
    check(backup_contains(result.backup_directory, "project.json", original_metadata), "Original project metadata was not backed up");
    const auto configuration = get(destination / "espos.yaml");
    check(configuration.find("profile: full") != std::string::npos, "Regeneration did not change the profile");
    check(configuration.find("wifi:\n  enabled: true") != std::string::npos, "Regeneration did not enable Wi-Fi");
    check(configuration.find("lvgl:\n  enabled: true") != std::string::npos, "Regeneration did not enable LVGL");
    for (const auto* saved : {"# Keep the user's hardware configuration.", "hostname: my-device", "id: sensor_bus",
             "sda: 17", "scl: 18", "type: temperature", "bus: sensor_bus", "value: keep-this"})
        check(configuration.find(saved) != std::string::npos, "Regeneration lost unrelated user YAML settings");
    check(get(destination / "main/minimal.cpp") == "// user's application edits\n", "Regeneration replaced edited application source");
    check(get(destination / "main/custom.cpp") == "// added by the user\n", "Regeneration removed a user source file");
    check(get(destination / ".git/config") == "[core]\nrepositoryformatversion=0\n", "Regeneration changed Git metadata");
    check(get(destination / ".creator/last-build.log") == "preserved prior build log\n", "Regeneration removed existing logs");
    check(get(destination / "third_party/wifi/components/esp_wifi/lib/esp32s3/libcore.a") == std::string("\0LIB", 4),
          "Enabling Wi-Fi during regeneration did not add the radio package");
    check(get(destination / "CMakePresets.json").find("sdkconfig.crowpanel.defaults") != std::string::npos,
          "Regeneration did not select display defaults");
    check(compact(get(destination / "project.json")).find("\"wifi\":true") != std::string::npos,
          "Regeneration did not update project metadata");
    check(snapshot(options.source_root) == source_before, "Regeneration changed the source baseline");
}

void test_regeneration_platformio_board_and_build_state()
{
    Fixture fixture;
    auto& options = fixture.options;
    options.output_parent = fixture.root / "regeneration-output";
    fs::create_directory(options.output_parent);
    const auto destination = espos::creator::generate(options).project_directory;
    put(destination / "build/CMakeCache.txt", "old target cache\n");
    put(destination / ".pio/build/espos/firmware.bin", "old firmware\n");
    put(destination / ".pio/libdeps/espos/user-library.txt", "keep library cache\n");
    put(destination / "sdkconfig", "CONFIG_IDF_TARGET=esp32p4\n");
    put(destination / "sdkconfig.old", "native old configuration\n");
    put(destination / "sdkconfig.espos", "PlatformIO saved configuration\n");
    put(destination / "sdkconfig.espos.old", "PlatformIO old configuration\n");
    put(destination / "dependencies.lock", "old-target-dependencies\n");
    options.board = Board::GenericS3;
    options.profile = Profile::Full;
    options.platformio = true;
    const auto updated = regenerate(options);
    check(get(destination / "CMakePresets.json").find("esp32s3") != std::string::npos, "Regenerated native target is stale");
    check(get(destination / "platformio.ini").find("esp32-s3-devkitc-1") != std::string::npos, "Regenerated PlatformIO target is stale");
    check(get(destination / "CMakeLists.txt").find("if(ESPOS_PLATFORMIO)") != std::string::npos,
          "Enabling PlatformIO did not update the root build configuration");
    for (const auto* stale : {"build", ".pio/build", "sdkconfig", "sdkconfig.old", "sdkconfig.espos", "sdkconfig.espos.old", "dependencies.lock"})
        check(!fs::exists(destination / stale), "Regeneration left incompatible saved build state active");
    check(backup_contains(updated.backup_directory, "CMakeCache.txt", "old target cache\n"), "Native build cache was not retained in the backup");
    check(backup_contains(updated.backup_directory, "firmware.bin", "old firmware\n"), "PlatformIO firmware was not retained in the backup");
    check(backup_contains(updated.backup_directory, "sdkconfig", "CONFIG_IDF_TARGET=esp32p4\n"), "Saved SDK configuration was not retained in the backup");
    check(get(destination / ".pio/libdeps/espos/user-library.txt") == "keep library cache\n", "Regeneration removed the independent PlatformIO library cache");
    const auto prior_backup = updated.backup_directory;
    options.platformio = false;
    options.profile = Profile::Minimal;
    const auto native = regenerate(options);
    check(native.backup_directory != prior_backup && fs::is_directory(prior_backup), "Repeated regeneration overwrote an earlier backup");
    check(!fs::exists(destination / "platformio.ini"), "Disabling PlatformIO left its generated entry point active");
    check(get(destination / "CMakeLists.txt").find("if(ESPOS_PLATFORMIO)") == std::string::npos,
          "Disabling PlatformIO left its dependency bootstrap active");
    check(compact(get(destination / "project.json")).find("\"platformio\":false") != std::string::npos,
          "Disabling PlatformIO did not update metadata");
}

void test_regeneration_disable_wifi_preserves_local_sources()
{
    Fixture fixture;
    fixture.options.wifi = true;
    const auto destination = espos::creator::generate(fixture.options).project_directory;
    put(destination / "third_party/wifi/components/esp_wifi/local.cpp", "// local network code\n");
    fixture.options.wifi = false;
    regenerate(fixture.options);
    check(get(destination / "espos.yaml").find("wifi:\n  enabled: false") != std::string::npos,
          "Regeneration did not disable Wi-Fi");
    check(get(destination / "third_party/wifi/components/esp_wifi/local.cpp") == "// local network code\n",
          "Disabling Wi-Fi deleted local source edits");
}

void test_regeneration_rejects_foreign_and_invalid_projects()
{
    Fixture fixture;
    const auto destination = fixture.options.output_parent / fixture.options.project_name;
    put(destination / "personal.txt", "keep foreign directory\n");
    const auto foreign = snapshot(destination);
    check(!validate_regeneration(fixture.options).empty(), "Regeneration accepted an arbitrary existing directory");
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == foreign, "Rejected regeneration changed an unrelated directory");
    fs::remove(destination / "personal.txt");
    fs::remove(destination);
    espos::creator::generate(fixture.options);
    put(destination / "project.json", "{\"format\":1,\"generator\":\"Other Tool\",\"name\":\"test-project\"}\n");
    const auto altered = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == altered, "Unrecognized metadata was overwritten");
}

void test_regeneration_cancel_and_invalid_source_preserve_project()
{
    Fixture fixture;
    const auto destination = espos::creator::generate(fixture.options).project_directory;
    put(destination / "main/minimal.cpp", "// edited before a cancelled regeneration\n");
    put(destination / "sdkconfig", "CONFIG_KEEP_EXISTING=y\n");
    const auto original = snapshot(destination);
    fixture.options.profile = Profile::Full;
    std::atomic_bool cancel{true};
    fails([&] { regenerate(fixture.options, {}, &cancel); });
    check(snapshot(destination) == original, "Pre-cancelled regeneration changed the project");
    cancel = false;
    fails([&] {
        regenerate(fixture.options, [&](const Progress& progress) {
            if (progress.files_done >= 2) cancel = true;
        }, &cancel);
    });
    check(snapshot(destination) == original, "Cancelled preparation changed the project");
    cancel = false;
    bool updated = false;
    fails([&] {
        regenerate(fixture.options, [&](const Progress& progress) {
            if (progress.status.rfind("Updating ", 0) == 0) { updated = true; cancel = true; }
        }, &cancel);
    });
    check(updated, "Cancellation test did not reach the apply phase");
    check(snapshot(destination) == original, "Cancelled application did not restore original project bytes");
    updated = false;
    fails([&] {
        regenerate(fixture.options, [&](const Progress& progress) {
            if (progress.status.rfind("Updating ", 0) == 0) {
                updated = true;
                throw std::runtime_error("Apply callback failed");
            }
        });
    });
    check(updated, "Callback failure test did not reach the apply phase");
    check(snapshot(destination) == original, "Failed application did not restore original project bytes");
    put(fixture.options.source_root / "CMakeLists.txt", "project(UnexpectedSourceVersion)\n");
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == original, "Rejected source version changed the project");
}

void test_regeneration_rejects_destination_links()
{
    Fixture fixture;
    const auto destination = espos::creator::generate(fixture.options).project_directory;
    const auto real_project = fixture.root / "real-project";
    fs::rename(destination, real_project);
    const auto before = snapshot(real_project);
    std::error_code error;
    fs::create_directory_symlink(real_project, destination, error);
    if (error) {
        std::cout << "SKIP regeneration destination symlink fixture: " << error.message() << '\n';
        return;
    }
    fails([&] { regenerate(fixture.options); });
    check(snapshot(real_project) == before, "Regeneration followed a linked project destination");
    fs::remove(destination);
    fs::rename(real_project, destination);
    const auto outside = fixture.root / "outside.yaml";
    put(outside, "must remain outside the regeneration\n");
    fs::remove(destination / "espos.yaml");
    fs::create_symlink(outside, destination / "espos.yaml", error);
    check(!error, "Could not create a managed-file symlink after creating a directory symlink");
    fails([&] { regenerate(fixture.options); });
    check(get(outside) == "must remain outside the regeneration\n", "Regeneration followed a managed-file link");
}

void test_optional_libraries_are_selected_and_regenerated_independently()
{
    Fixture fixture;
    auto destination = espos::creator::generate(fixture.options).project_directory;
    check(!fs::exists(destination / "third_party/freertos_libraries"), "Disabled library package must be omitted");
    fixture.options.core_mqtt_agent = true;
    fixture.options.core_json = true;
    const auto result = regenerate(fixture.options);
    check(result.project_directory == destination, "Library regeneration changed the project path");
    for (const auto* name : {"core_mqtt", "core_mqtt_agent", "core_json"})
        check(fs::is_regular_file(destination / "third_party/freertos_libraries/components" / name / "upstream/source/library.c"), "Selected library dependency is missing");
    for (const auto* name : {"core_sntp", "core_pkcs11"})
        check(!fs::exists(destination / "third_party/freertos_libraries/components" / name), "Unselected library was copied");
    const auto settings = compact(get(destination / "project.json"));
    check(settings.find("\"core_mqtt\":true") != std::string::npos, "MQTT Agent did not record its MQTT dependency");
    check(settings.find("\"core_mqtt_agent\":true") != std::string::npos, "MQTT Agent selection was not recorded");
    check(get(destination / "espos.yaml").find("core_json: true") != std::string::npos, "JSON YAML selection missing");
    check(get(destination / "espos.yaml").find("enabled: false") != std::string::npos, "Libraries unexpectedly enabled networking");
    put(destination / "third_party/freertos_libraries/components/core_json/local.c", "// user implementation\n");
    put(destination / "main/CMakeLists.txt", "# keep custom application wiring\n");
    fixture.options.core_mqtt_agent = false;
    fixture.options.core_json = false;
    fixture.options.core_sntp = true;
    regenerate(fixture.options);
    check(get(destination / "main/CMakeLists.txt") == "# keep custom application wiring\n", "Library regeneration overwrote user application wiring");
    check(fs::is_regular_file(destination / "third_party/freertos_libraries/components/core_sntp/CMakeLists.txt"), "Newly selected SNTP source missing");
    check(get(destination / "third_party/freertos_libraries/components/core_json/local.c") == "// user implementation\n", "Disabling a library removed local sources");
    check(get(destination / "espos.yaml").find("core_json: false") != std::string::npos, "Disabled library YAML was not refreshed");
    check(compact(get(destination / "project.json")).find("\"core_mqtt\":false") != std::string::npos, "Disabling Agent retained implicit MQTT selection");
}

void test_configuration_tool_upgrade_preserves_custom_scripts()
{
    Fixture fixture;
    const auto destination = espos::creator::generate(fixture.options).project_directory;
    const fs::path script = "tools/python/espos_config.py";
    const auto original = get(destination / script);
    put(fixture.options.source_root / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# updated configuration generator\n");
    const auto updated = regenerate(fixture.options);
    check(get(destination / script) == get(fixture.options.source_root / script), "Unchanged owned configuration tool was not upgraded");
    check(get(updated.backup_directory / "files" / script) == original, "Previous configuration tool was not backed up");
    const std::string customized = "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n# ESPOS_LWM2M_LIBRARY v1\n# ESPOS_WEBSOCKET_LIBRARY v1\n# ESPOS_FAT_FILESYSTEM_LIBRARY v1\n# custom parser behavior\n";
    put(destination / script, customized);
    regenerate(fixture.options);
    check(get(destination / script) == customized, "Supported custom configuration parser was overwritten");
    regenerate(fixture.options);
    check(get(destination / script) == customized, "Repeated regeneration claimed ownership of the custom parser");
    put(destination / script, "# old custom configuration parser without optional libraries\n");
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Unsupported custom parser rejection changed project files");
    put(destination / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# custom old parser lacks application library schema\n");
    const auto old_schema_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == old_schema_before, "Old custom library parser rejection changed project files");
    put(destination / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n# custom old parser lacks CoAP schema\n");
    const auto old_coap_schema_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == old_coap_schema_before, "Old custom CoAP parser rejection changed project files");
    put(destination / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# custom old parser lacks DDS-XRCE schema\n");
    const auto old_dds_schema_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == old_dds_schema_before, "Old custom DDS-XRCE parser rejection changed project files");
    put(destination / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n# custom old parser lacks LwM2M schema\n");
    const auto old_lwm2m_schema_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == old_lwm2m_schema_before, "Old custom LwM2M parser rejection changed project files");
    put(destination / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n# ESPOS_LWM2M_LIBRARY v1\n# custom old parser lacks WebSocket schema\n");
    const auto old_websocket_schema_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == old_websocket_schema_before, "Old custom WebSocket parser rejection changed project files");
    put(destination / script, "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n# ESPOS_LWM2M_LIBRARY v1\n# ESPOS_WEBSOCKET_LIBRARY v1\n# custom old parser lacks FAT filesystem schema\n");
    const auto old_fat_schema_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == old_fat_schema_before, "Old custom FAT filesystem parser rejection changed project files");
}

void test_fat_filesystem_selection_and_regeneration()
{
    Fixture fixture;
    fixture.options.grasp = false;
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / "espos.yaml").find("fat_filesystem: false") != std::string::npos,
          "FAT filesystem should start unselected");
    const auto sdk_defaults = get(destination / "sdkconfig.project.defaults");
    put(destination / "main/minimal.cpp", "// application owns storage setup\n");
    fixture.options.fat_filesystem = true;
    regenerate(fixture.options);
    const auto config = get(destination / "espos.yaml");
    const auto metadata = compact(get(destination / "project.json"));
    check(config.find("fat_filesystem: true") != std::string::npos &&
          config.find("grasp: false") != std::string::npos,
          "FAT filesystem must select independently of Grasp");
    check(metadata.find("\"fat_filesystem\":true") != std::string::npos &&
          metadata.find("\"grasp\":false") != std::string::npos,
          "FAT filesystem selection missing from project metadata");
    for (const auto* key : {"task_scheduler", "vault", "amqp", "coap", "dds", "lwm2m", "websocket"})
        check(config.find(std::string(key) + ": false") != std::string::npos,
              "FAT filesystem selected an unrelated library");
    check(config.find("wifi:\n  enabled: false") != std::string::npos,
          "FAT filesystem must not require Wi-Fi");
    check(fs::is_regular_file(destination / "components/fat_filesystem/include/FatFilesystem.h") &&
          fs::is_regular_file(destination / "components/fat_filesystem/LICENSE.md") &&
          fs::is_regular_file(destination / "docs/fat-filesystem.md") &&
          fs::is_regular_file(destination / "examples/fat_filesystem/README.md"),
          "FAT filesystem API, notices or documentation missing from export");
    check(!fs::exists(destination / "components/fat_filesystem/tests"),
          "FAT filesystem test workspaces leaked into firmware export");
    check(get(destination / "sdkconfig.project.defaults") == sdk_defaults &&
          get(destination / "main/minimal.cpp") == "// application owns storage setup\n",
          "FAT filesystem changed SDK settings or application-owned storage initialization");
    put(destination / "components/fat_filesystem/local.cpp", "// local adapter\n");
    fixture.options.fat_filesystem = false;
    regenerate(fixture.options);
    check(get(destination / "espos.yaml").find("fat_filesystem: false") != std::string::npos &&
          get(destination / "components/fat_filesystem/local.cpp") == "// local adapter\n",
          "Disabling FAT filesystem lost settings or local source");
    fs::remove(fixture.options.source_root / "components/fat_filesystem/CMakeLists.txt");
    check(validate_regeneration(fixture.options).empty(), "Unselected FAT source need not be present");
    fixture.options.fat_filesystem = true;
    check(validate_regeneration(fixture.options).find("fat_filesystem") != std::string::npos,
          "Selected FAT filesystem source must be validated");
}

void test_websocket_selection_export_and_regeneration()
{
    Fixture fixture;
    fixture.options.grasp = false;
    const auto destination = generate(fixture.options).project_directory;
    auto configuration = get(destination / "espos.yaml");
    check(configuration.find("websocket: false") != std::string::npos, "WebSocket should be unselected by default");
    check(configuration.find("grasp: false") != std::string::npos, "Unselected WebSocket should not force Grasp");
    check(get(destination / "sdkconfig.project.defaults").find("CONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT=y") == std::string::npos,
          "Unselected WebSocket should not add TLS server defaults");
    fixture.options.websocket = true;
    put(destination / "main/minimal.cpp", "// preserve my application\n");
    regenerate(fixture.options);
    configuration = get(destination / "espos.yaml");
    const auto metadata = compact(get(destination / "project.json"));
    check(configuration.find("websocket: true") != std::string::npos &&
          configuration.find("grasp: true") != std::string::npos, "WebSocket should select itself and Grasp");
    check(metadata.find("\"websocket\":true") != std::string::npos &&
          metadata.find("\"grasp\":true") != std::string::npos, "Effective WebSocket selections missing from project metadata");
    for (const auto* name : {"task_scheduler", "vault", "amqp", "coap", "dds", "lwm2m"})
        check(configuration.find(std::string(name) + ": false") != std::string::npos, "WebSocket selected an unrelated library");
    check(configuration.find("wifi:\n  enabled: false") != std::string::npos, "WebSocket selected Wi-Fi automatically");
    check(fs::is_regular_file(destination / "components/websocket/include/WebSocket.h"), "WebSocket public API missing from export");
    check(fs::is_regular_file(destination / "components/websocket/LICENSE.md"), "WebSocket license missing from export");
    check(fs::is_regular_file(destination / "components/websocket/include/websocket/Server.h") &&
          fs::is_regular_file(destination / "components/websocket/src/Server.cpp") &&
          fs::is_regular_file(destination / "docs/websocket-server.md") &&
          fs::is_regular_file(destination / "examples/websocket/server_native/main.cpp") &&
          fs::is_regular_file(destination / "examples/websocket/browser/index.html"),
          "WebSocket server API, docs or browser example missing");
    check(!fs::exists(destination / "examples/websocket/server_esp_idf/server.key"), "Private TLS key leaked into export");
    check(get(destination / "sdkconfig.project.defaults").find("CONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT=y") != std::string::npos &&
          get(destination / "sdkconfig.project.defaults").find("CONFIG_MBEDTLS_SSL_PROTO_TLS1_2=y") != std::string::npos,
          "Selected WebSocket should enable the SDK TLS server role");
    check(!fs::exists(destination / "components/websocket/tests"), "WebSocket test workspaces leaked into export");
    check(fs::is_regular_file(destination / "docs/websocket.md") &&
          fs::is_regular_file(destination / "examples/websocket/native/main.cpp"), "WebSocket guide or example missing from export");
    check(get(destination / "main/minimal.cpp") == "// preserve my application\n", "WebSocket regeneration changed application code");
    put(destination / "components/websocket/local.cpp", "// local extension\n");
    fixture.options.websocket = false;
    regenerate(fixture.options);
    configuration = get(destination / "espos.yaml");
    check(configuration.find("websocket: false") != std::string::npos &&
          configuration.find("grasp: false") != std::string::npos, "Disabling WebSocket retained its implicit Grasp selection");
    check(get(destination / "components/websocket/local.cpp") == "// local extension\n", "Disabling WebSocket removed local source");
}

void test_websocket_source_and_guide_upgrades()
{
    Fixture fixture;
    fixture.options.websocket = true;
    const fs::path code = "components/websocket/src/Server.cpp";
    const fs::path guide = "docs/websocket-server.md";
    const fs::path example = "examples/websocket/server_native/main.cpp";
    const auto destination = generate(fixture.options).project_directory;
    const auto previous = get(destination / code);
    check(compact(get(destination / "project.json")).find("\"websocket_hash.components/websocket/src/Server.cpp\":") != std::string::npos,
          "WebSocket source ownership metadata missing");
    put(destination / guide, "# Local server notes\n");
    put(fixture.options.source_root / code, "// updated server implementation\n");
    put(fixture.options.source_root / guide, "# Updated canonical guide\n");
    put(fixture.options.source_root / example, "// Updated canonical example\n");
    const auto result = regenerate(fixture.options);
    check(get(destination / code) == "// updated server implementation\n", "Untouched WebSocket implementation not upgraded");
    check(get(result.backup_directory / "files" / code) == previous, "WebSocket source upgrade was not backed up");
    check(get(destination / example) == "// Updated canonical example\n", "Untouched server example not upgraded");
    check(get(destination / guide) == "# Local server notes\n", "Custom server notes overwritten");
    regenerate(fixture.options);
    check(get(destination / guide) == "# Local server notes\n", "Repeated regeneration claimed custom guide ownership");
    put(destination / code, "// local protocol changes\n");
    put(fixture.options.source_root / code, "// newer protocol\n");
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Custom WebSocket source rejection mutated project");

    for (bool crlf : {false, true}) {
        Fixture legacy;
        legacy.options.websocket = true;
        const fs::path header = "components/websocket/include/websocket/Client.h";
        auto original = get(fs::path(__FILE__).parent_path() / "data/websocket-v1-Client.h");
        if (crlf) original = std::regex_replace(original, std::regex("\n"), "\r\n");
        put(legacy.options.source_root / header, original);
        const auto prior = generate(legacy.options).project_directory;
        auto metadata = get(prior / "project.json");
        metadata = std::regex_replace(metadata, std::regex(R"JSON(,\s*"websocket_hash\.[^"]+"\s*:\s*"[^"]*")JSON"), "");
        put(prior / "project.json", metadata);
        put(legacy.options.source_root / header, "// shared client/server engine\n");
        const auto upgraded = regenerate(legacy.options);
        check(get(prior / header) == "// shared client/server engine\n", "Pristine legacy WebSocket header not upgraded");
        check(get(upgraded.backup_directory / "files" / header) == original, "Legacy WebSocket header missing exact backup");
    }
}

void test_application_library_generation_and_regeneration()
{
    Fixture fixture;
    auto destination = generate(fixture.options).project_directory;
    auto configuration = get(destination / "espos.yaml");
    check(configuration.find("task_scheduler: false") != std::string::npos, "Minimal task scheduler should start unselected");
    check(configuration.find("grasp: true") != std::string::npos, "Grasp should default to selected");
    check(configuration.find("vault: false") != std::string::npos && configuration.find("amqp: false") != std::string::npos &&
          configuration.find("coap: false") != std::string::npos && configuration.find("dds: false") != std::string::npos &&
          configuration.find("lwm2m: false") != std::string::npos && configuration.find("websocket: false") != std::string::npos,
          "Vault, AMQP, CoAP, DDS-XRCE, LwM2M and WebSocket should default to unselected");
    fixture.options.task_scheduler = true;
    fixture.options.grasp = false;
    fixture.options.vault = true;
    fixture.options.amqp = true;
    fixture.options.coap = true;
    fixture.options.dds = true;
    fixture.options.lwm2m = true;
    fixture.options.websocket = true;
    put(destination / "main/minimal.cpp", "// keep my application\n");
    regenerate(fixture.options);
    configuration = get(destination / "espos.yaml");
    const auto metadata = compact(get(destination / "project.json"));
    for (const auto* name : {"task_scheduler", "grasp", "vault", "amqp", "coap", "dds", "lwm2m", "websocket"}) {
        check(configuration.find(std::string(name) + ": true") != std::string::npos, "Selected application library missing from YAML");
        check(metadata.find(std::string("\"") + name + "\":true") != std::string::npos, "Selected application library missing from metadata");
    }
    check(get(destination / "main/minimal.cpp") == "// keep my application\n", "Library selection replaced custom application");
    fixture.options.task_scheduler = fixture.options.vault = fixture.options.amqp = fixture.options.coap = fixture.options.dds = fixture.options.lwm2m = fixture.options.websocket = false;
    regenerate(fixture.options);
    configuration = get(destination / "espos.yaml");
    for (const auto* name : {"task_scheduler", "grasp", "vault", "amqp", "coap", "dds", "lwm2m", "websocket"})
        check(configuration.find(std::string(name) + ": false") != std::string::npos, "Disabled application library retained selection");
    check(fs::is_regular_file(destination / "components/grasp/include/Grasp.h"), "Disabled library must preserve available/local production sources");
    fixture.options.profile = Profile::Full;
    check(yaml(fixture.options).find("task_scheduler: true") != std::string::npos, "Full application requires Task Scheduler");
    fixture.options.lvgl = true;
    check(yaml(fixture.options).find("grasp: true") != std::string::npos, "LVGL requires Grasp");
    fixture.options.lvgl = false;
    fixture.options.profile = Profile::Minimal;
    fs::remove(fixture.options.source_root / "components/grasp/CMakeLists.txt");
    check(validate_regeneration(fixture.options).empty(), "Unselected Grasp need not be present in source baseline");
    fixture.options.vault = true;
    check(validate_regeneration(fixture.options).find("grasp") != std::string::npos, "Vault must validate implicit Grasp dependency");
    put(fixture.options.source_root / "components/grasp/CMakeLists.txt", "# memory management\n");
    fs::remove(fixture.options.source_root / "components/vault/CMakeLists.txt");
    check(validate_regeneration(fixture.options).find("vault") != std::string::npos, "Selected Vault source must be validated");
    fixture.options.vault = false;
    fs::remove(fixture.options.source_root / "components/coap/CMakeLists.txt");
    fixture.options.coap = true;
    check(validate_regeneration(fixture.options).find("coap") != std::string::npos, "Selected CoAP source must be validated");
    fixture.options.coap = false;
    fs::remove(fixture.options.source_root / "components/dds/CMakeLists.txt");
    fixture.options.dds = true;
    check(validate_regeneration(fixture.options).find("dds") != std::string::npos, "Selected DDS-XRCE source must be validated");
    fixture.options.dds = false;
    fs::remove(fixture.options.source_root / "components/lwm2m/CMakeLists.txt");
    fixture.options.lwm2m = true;
    check(validate_regeneration(fixture.options).find("lwm2m") != std::string::npos, "Selected LwM2M source must be validated");
    fixture.options.lwm2m = false;
    fs::remove(fixture.options.source_root / "components/websocket/CMakeLists.txt");
    fixture.options.websocket = true;
    check(validate_regeneration(fixture.options).find("websocket") != std::string::npos, "Selected WebSocket source must be validated");
}

void test_application_dependency_wiring_upgrade_preserves_customization()
{
    Fixture fixture;
    const auto destination = generate(fixture.options).project_directory;
    const fs::path wiring = "main/CMakeLists.txt";
    const auto original = get(destination / wiring);
    const std::string updated = "# dependency-aware canonical application wiring\n";
    put(fixture.options.source_root / wiring, updated);
    auto result = regenerate(fixture.options);
    check(get(destination / wiring) == updated, "Untouched owned main wiring was not upgraded");
    check(get(result.backup_directory / "files" / wiring) == original, "Owned main wiring upgrade was not backed up");
    // Prior exports had no ownership hash. Only exact canonical source baselines
    // may be upgraded; no syntax/substring guess can claim customized wiring.
    for (const auto* name : {"legacy-main.CMakeLists.txt", "legacy-precore-main.CMakeLists.txt"}) {
        const auto legacy = get(fs::path(__FILE__).parent_path() / "data" / name);
        put(destination / wiring, legacy);
        auto metadata = get(destination / "project.json");
        metadata = std::regex_replace(metadata, std::regex(",\\n  \\\"main_cmake_hash\\\": \\\"[0-9]+\\\""), "");
        put(destination / "project.json", metadata);
        result = regenerate(fixture.options);
        check(get(destination / wiring) == updated, "Exact legacy main baseline was not upgraded");
        check(get(result.backup_directory / "files" / wiring) == legacy, "Legacy main wiring was not backed up");
    }
    const std::string customized = updated + "# custom application dependencies\n";
    put(destination / wiring, customized);
    regenerate(fixture.options);
    check(get(destination / wiring) == customized, "Customized application dependencies were overwritten");
    regenerate(fixture.options);
    check(get(destination / wiring) == customized, "Repeated regeneration claimed ownership of customized application dependencies");
}

void test_trace_export_and_regeneration()
{
    Fixture fixture;
    fixture.options.trace_enabled = true;
    fixture.options.trace_stream = true;
    fixture.options.trace_buffer_events = 2048;
    put(fixture.options.source_root / "components/espos_trace/tests/firmware/build-p4/local.bin", "not application source\n");
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / "espos.yaml").find("trace:\n  enabled: true\n  buffer_events: 2048\n  stream: true") != std::string::npos,
          "Trace YAML settings were not exported");
    check(compact(get(destination / "project.json")).find("\"trace_buffer_events\":2048") != std::string::npos,
          "Trace buffer metadata missing");
    check(fs::is_regular_file(destination / "components/espos_trace/include/espos/Trace.h"), "Recorder source missing");
    check(!fs::exists(destination / "components/espos_trace/tests"), "Recorder test workspaces leaked into application export");
    put(destination / "main/minimal.cpp", "// keep my custom application\n");
    fixture.options.trace_enabled = false;
    regenerate(fixture.options);
    const auto metadata = compact(get(destination / "project.json"));
    check(metadata.find("\"trace_enabled\":false") != std::string::npos && metadata.find("\"trace_stream\":false") != std::string::npos,
          "Disabling recorder must disable automatic streaming metadata");
    check(get(destination / "main/minimal.cpp") == "// keep my custom application\n", "Recorder regeneration overwrote application code");
    fixture.options.trace_buffer_events = 127;
    check(!validate(fixture.options).empty(), "Invalid recorder buffer was accepted");
}

void test_lwm2m_security_source_upgrades()
{
    Fixture fixture;
    fixture.options.lwm2m = true;
    const fs::path header = "components/lwm2m/include/Lwm2m.h";
    const auto original = get(fixture.options.source_root / header);
    const auto destination = espos::creator::generate(fixture.options).project_directory;
    put(destination / "main/custom.cpp", "// keep the application\n");
    put(destination / "sdkconfig", "CONFIG_MBEDTLS_SSL_PROTO_DTLS=n\n");
    put(fixture.options.source_root / header, "// updated security API\n");
    const auto updated = regenerate(fixture.options);
    check(get(destination / header) == "// updated security API\n", "Unmodified LwM2M source was not upgraded");
    check(backup_contains(updated.backup_directory, "Lwm2m.h", original), "LwM2M upgrade did not retain prior source");
    check(backup_contains(updated.backup_directory, "sdkconfig", "CONFIG_MBEDTLS_SSL_PROTO_DTLS=n\n"), "LwM2M upgrade lost prior SDK configuration");
    check(get(destination / "main/custom.cpp") == "// keep the application\n", "LwM2M upgrade changed application code");
    put(destination / header, "// locally customized security implementation\n");
    put(fixture.options.source_root / header, "// next security API\n");
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Customized LwM2M upgrade failure changed the project");

    Fixture legacy;
    legacy.options.lwm2m = true;
    const fs::path client_header = "components/lwm2m/include/lwm2m/Client.h";
    const auto old_header = get(fs::path(__FILE__).parent_path() / "data/lwm2m-v1-Client.h");
    put(legacy.options.source_root / client_header, old_header);
    const auto prior = espos::creator::generate(legacy.options).project_directory;
    auto metadata = get(prior / "project.json");
    metadata = std::regex_replace(metadata, std::regex(R"JSON(,\s*"lwm2m_hash\.[^"]+"\s*:\s*"[^"]*")JSON"), "");
    put(prior / "project.json", metadata);
    put(legacy.options.source_root / client_header, "// secure client v2\n");
    regenerate(legacy.options);
    check(get(prior / client_header) == "// secure client v2\n", "Pristine legacy LwM2M source was not upgraded");
}

void test_lwm2m_tls_pinned_export()
{
    Fixture fixture;
    const fs::path tls = "components/lwm2m/vendor/mbedtls";
    put(fixture.options.source_root / tls / "library/ssl.c", "// provider\n");
    put(fixture.options.source_root / tls / "tests/test.pem", "public upstream test fixture\n");
    put(fixture.options.source_root / tls / "tests/credentials.json", "public upstream test configuration\n");
    put(fixture.options.source_root / tls / "tests/local-secret.key", "must remain private\n");
    put(fixture.options.source_root / "components/lwm2m/TLS_UPSTREAM.json",
        "{\"files\":[{\"path\":\"library/ssl.c\"},{\"path\":\"tests/test.pem\"},{\"path\":\"tests/credentials.json\"}]}\n");
    const auto unselected = espos::creator::generate(fixture.options).project_directory;
    check(!fs::exists(unselected / tls), "Unselected LwM2M export included the TLS provider");
    fixture.options.project_name = "tls-selected";
    fixture.options.lwm2m = true;
    const auto selected = espos::creator::generate(fixture.options).project_directory;
    check(get(selected / tls / "tests/test.pem") == "public upstream test fixture\n", "Pinned TLS fixture was filtered");
    check(get(selected / tls / "tests/credentials.json") == "public upstream test configuration\n", "Pinned TLS configuration was filtered");
    check(!fs::exists(selected / tls / "tests/local-secret.key"), "Unlisted private key was exported");
}

void test_lwm2m_guide_and_example_upgrades()
{
    Fixture fixture;
    fixture.options.lwm2m = true;
    const fs::path guide = "docs/lwm2m.md", security = "docs/lwm2m-security.md";
    const fs::path example = "examples/lwm2m/native/main.cpp", notes = "examples/lwm2m/README.md";
    put(fixture.options.source_root / guide, "# LwM2M guide v1\n");
    put(fixture.options.source_root / security, "# Security guide v1\n");
    put(fixture.options.source_root / example, "// Example v1\n");
    put(fixture.options.source_root / notes, "# Example notes v1\n");
    put(fixture.options.source_root / "docs/unrelated.md", "# Unrelated guide v1\n");
    const auto destination = generate(fixture.options).project_directory;
    const auto metadata = compact(get(destination / "project.json"));
    check(metadata.find("\"lwm2m_hash.docs/lwm2m.md\":") != std::string::npos &&
          metadata.find("\"lwm2m_hash.docs/lwm2m-security.md\":") != std::string::npos &&
          metadata.find("\"lwm2m_hash.examples/lwm2m/native/main.cpp\":") != std::string::npos,
          "LwM2M guide/example ownership metadata is missing");
    put(destination / security, "# Local security notes\n");
    put(destination / notes, "# Local example experiment\n");
    for (const auto& path : {guide, security, example, notes})
        put(fixture.options.source_root / path, "new DTLS/bootstrap content v2\n");
    put(fixture.options.source_root / "docs/unrelated.md", "# Unrelated guide v2\n");
    const auto updated = regenerate(fixture.options);
    check(get(destination / guide) == "new DTLS/bootstrap content v2\n", "Untouched LwM2M guide was not upgraded");
    check(get(destination / example) == "new DTLS/bootstrap content v2\n", "Untouched LwM2M example was not upgraded");
    check(get(destination / security) == "# Local security notes\n", "Customized security documentation was overwritten");
    check(get(destination / notes) == "# Local example experiment\n", "Customized example documentation was overwritten");
    check(get(destination / "docs/unrelated.md") == "# Unrelated guide v1\n", "LwM2M ownership claimed unrelated documentation");
    check(backup_contains(updated.backup_directory, "lwm2m.md", "# LwM2M guide v1\n"), "Guide upgrade did not retain the prior version");
    check(backup_contains(updated.backup_directory, "main.cpp", "// Example v1\n"), "Example upgrade did not retain the prior version");
    // A later regeneration must not adopt preserved custom files as owned.
    for (const auto& path : {guide, security, example, notes})
        put(fixture.options.source_root / path, "new DTLS/bootstrap content v3\n");
    regenerate(fixture.options);
    check(get(destination / guide) == "new DTLS/bootstrap content v3\n" && get(destination / example) == "new DTLS/bootstrap content v3\n",
          "Recorded guide/example ownership was not retained for a later upgrade");
    check(get(destination / security) == "# Local security notes\n" && get(destination / notes) == "# Local example experiment\n",
          "A later regeneration incorrectly claimed preserved custom documentation");
}

void test_lwm2m_legacy_guide_and_example_upgrades()
{
    const auto data = fs::path(__FILE__).parent_path() / "data";
    const auto guide_lf = get(data / "lwm2m-v1-guide.md");
    const auto example_lf = get(data / "lwm2m-v1-native-main.cpp.txt");
    for (const bool crlf : {false, true}) {
        Fixture fixture;
        fixture.options.lwm2m = true;
        const fs::path guide = "docs/lwm2m.md", example = "examples/lwm2m/native/main.cpp";
        const auto old_guide = crlf ? std::regex_replace(guide_lf, std::regex("\n"), "\r\n") : guide_lf;
        const auto old_example = crlf ? std::regex_replace(example_lf, std::regex("\n"), "\r\n") : example_lf;
        put(fixture.options.source_root / guide, old_guide);
        put(fixture.options.source_root / example, old_example);
        const auto destination = generate(fixture.options).project_directory;
        auto metadata = get(destination / "project.json");
        metadata = std::regex_replace(metadata, std::regex(R"JSON(,\s*"lwm2m_hash\.[^"]+"\s*:\s*"[^"]*")JSON"), "");
        put(destination / "project.json", metadata); // Simulate the first published exporter.
        put(fixture.options.source_root / guide, "# Current secure LwM2M guide\n");
        put(fixture.options.source_root / example, "// Current compatible example\n");
        put(fixture.options.source_root / "docs/lwm2m-security.md", "# Current security guide\n");
        put(destination / "docs/lwm2m-security.md", "# Existing untracked local notes\n");
        regenerate(fixture.options);
        check(get(destination / guide) == "# Current secure LwM2M guide\n", "Pristine legacy NoSec guide was not upgraded");
        check(get(destination / example) == "// Current compatible example\n", "Pristine legacy LwM2M example was not upgraded");
        check(get(destination / "docs/lwm2m-security.md") == "# Existing untracked local notes\n",
              "Untracked custom guide was overwritten during a legacy upgrade");
    }
}

void test_regeneration_rejects_unsupported_yaml_without_changing_files()
{
    Fixture fixture;
    const auto destination = espos::creator::generate(fixture.options).project_directory;
    fixture.options.wifi = true;
    for (const std::string& configuration : {
             std::string("espos:\n  name: test-project\n  profile: minimal\n\"wifi\":\n  enabled: false\nlvgl:\n  enabled: false\n"),
             std::string("espos:\n  name: test-project\n  profile: minimal\n'wifi':\n  enabled: false\nlvgl:\n  enabled: false\n"),
             std::string("{espos: {name: test-project, profile: minimal}, wifi: {enabled: false}, lvgl: {enabled: false}}\n"),
             std::string("  {espos: {name: test-project, profile: minimal}, wifi: {enabled: false}, lvgl: {enabled: false}}\n")}) {
        put(destination / "espos.yaml", configuration);
        const auto original = snapshot(destination);
        check(!validate_regeneration(fixture.options).empty(), "Unsupported managed YAML must not be silently merged");
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == original, "Rejected YAML configuration changed the project");
    }
}

void test_configured_fat_generation_and_regeneration()
{
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.fat_filesystem = true;
    fixture.options.fat_backend = FatStorage::InternalFlash;
    fixture.options.fat_sdspi_host = 3; // inactive values must survive project metadata
    fixture.options.fat_content_directory = fixture.root / "host content";
    fs::create_directory(fixture.options.fat_content_directory);
    put(fixture.options.fat_content_directory / "readme.txt", "Host content stays outside the project.\n");
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / "partitions.fat.csv").find("storage,data,fat,0x110000,0x80000") != std::string::npos,
          "Internal FAT partition was not appended at the existing app end");
    check(get(destination / "sdkconfig.project.defaults").find("partitions.fat.csv") != std::string::npos &&
          get(destination / "CMakePresets.json").find("sdkconfig.project.defaults") != std::string::npos,
          "Native IDF was not pointed at the generated FAT layout");
    check(get(destination / "espos.yaml").find("backend: internal_flash") != std::string::npos &&
          get(destination / "espos.yaml").find("sdspi:") == std::string::npos,
          "YAML must contain only the selected FAT backend");
    check(get(destination / "espos.yaml").find("content_directory:") != std::string::npos &&
          get(destination / "sdkconfig.project.defaults").find("CONFIG_FATFS_LFN_HEAP=y") != std::string::npos &&
          !fs::exists(destination / "host content"), "FAT image configuration must reference host content without copying the host tree and support long names");
    put(destination / "main/main.cpp", "// custom application\n");
    put(destination / "sdkconfig", "CONFIG_PARTITION_TABLE_SINGLE_APP=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.csv\"\n");
    fixture.options.fat_partition_size_kib = 640;
    fixture.options.fat_mount_path = "/documents";
    fixture.options.fat_partition_label = "files";
    const auto regenerated = regenerate(fixture.options);
    check(get(destination / "partitions.fat.csv").find("files,data,fat,0x110000,0xa0000") != std::string::npos,
          "FAT regeneration ignored updated label/size");
    check(fs::is_regular_file(regenerated.backup_directory / "files/partitions.fat.csv") &&
          fs::is_regular_file(regenerated.backup_directory / "build-state/sdkconfig"), "Old partition settings and SDK state were not backed up");
    check(get(destination / "main/main.cpp") == "// custom application\n", "FAT regeneration replaced application code");
    Options loaded;
    check(load_fat_configuration(destination, loaded) && loaded.fat_filesystem && loaded.fat_backend == FatStorage::InternalFlash &&
          loaded.fat_mount_path == "/documents" && loaded.fat_partition_label == "files" && loaded.fat_partition_size_kib == 640 &&
          loaded.fat_sdspi_host == 3 && loaded.fat_content_directory == fixture.options.fat_content_directory,
          "FAT project settings did not round trip");
    const auto original_metadata = get(destination / "project.json");
    auto escaped_metadata = original_metadata;
    const auto mount_field = escaped_metadata.find("\"fat_mount_path\": \"/documents\"");
    check(mount_field != std::string::npos, "FAT mount field missing from metadata");
    escaped_metadata.replace(mount_field, std::string("\"fat_mount_path\": \"/documents\"").size(),
                             "\"fat_mount_path\": \"/\\u0064ocuments\"");
    put(destination / "project.json", escaped_metadata);
    check(load_fat_configuration(destination, loaded) && loaded.fat_mount_path == "/documents",
          "Escaped JSON metadata must decode to the original mount path");
    put(destination / "project.json", "{invalid");
    check(!load_fat_configuration(destination, loaded) && loaded.fat_mount_path == "/documents",
          "Malformed FAT metadata must leave current options intact");
    put(destination / "project.json", original_metadata);
    fixture.options.fat_backend = FatStorage::Sdmmc;
    fixture.options.fat_sdmmc_clk = 4; fixture.options.fat_sdmmc_cmd = 5; fixture.options.fat_sdmmc_d0 = 6;
    regenerate(fixture.options);
    check(!fs::exists(destination / "partitions.fat.csv") && get(destination / "espos.yaml").find("sdmmc:") != std::string::npos &&
          get(destination / "espos.yaml").find("partition_label:") == std::string::npos,
          "SDMMC selection retained flash-only configuration");
    check(get(destination / "espos.yaml").find("content_directory:") == std::string::npos,
          "Inactive internal-flash content directory must not create an SD image");
    fixture.options.fat_backend = FatStorage::Sdspi;
    fixture.options.fat_sdspi_clk = 10; fixture.options.fat_sdspi_mosi = 11; fixture.options.fat_sdspi_miso = 12; fixture.options.fat_sdspi_cs = 13;
    regenerate(fixture.options);
    check(get(destination / "espos.yaml").find("sdspi:\n    host: 3\n    clk: 10") != std::string::npos &&
          get(destination / "espos.yaml").find("sdmmc:") == std::string::npos, "SDMMC to SDSPI configuration did not regenerate");
    fixture.options.fat_backend = FatStorage::LibraryOnly;
    regenerate(fixture.options);
    check(get(destination / "espos.yaml").find("\nfat_filesystem:") == std::string::npos,
          "Library-only selection retained generated mount configuration");
}

void test_fat_custom_partition_safety()
{
    for (unsigned kind = 0; kind < 5; ++kind) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.fat_filesystem = true;
        if (kind == 0 || kind == 4) fixture.options.fat_backend = FatStorage::InternalFlash;
        const auto destination = generate(fixture.options).project_directory;
        if (kind == 0) put(destination / "partitions.fat.csv", get(destination / "partitions.fat.csv") + "# user custom layout\n");
        else if (kind == 1) put(destination / "sdkconfig", "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"my-partitions.csv\"\n");
        else if (kind == 2) {
            fixture.options.profile = Profile::Full;
            put(fixture.options.source_root / "partitions.ngram.csv", "factory,app,factory,0x10000,1M\n");
            put(destination / "partitions.ngram.csv", "factory,app,factory,0x10000,1M\nuser-data,data,0x41,0x110000,4K\n");
        } else if (kind == 3) {
            put(destination / "sdkconfig", "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions_singleapp.csv\"\n");
            put(destination / "partitions_singleapp.csv", "factory,app,factory,0x10000,1M\nuser-data,data,0x41,0x110000,4K\n");
        } else {
            put(destination / "sdkconfig", "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"custom-after-fat.csv\"\n");
        }
        fixture.options.fat_backend = FatStorage::InternalFlash;
        if (kind == 4) {
            fixture.options.fat_backend = FatStorage::Sdmmc;
            fixture.options.fat_sdmmc_clk = 4; fixture.options.fat_sdmmc_cmd = 5; fixture.options.fat_sdmmc_d0 = 6;
        }
        const auto before = snapshot(destination);
        check(!validate_regeneration(fixture.options).empty(), "Customized partition layout must be rejected before generation");
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Rejected FAT layout changed project files");
    }
}

void test_fat_custom_parser_image_upgrade_safety()
{
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.fat_filesystem = true;
    fixture.options.fat_backend = FatStorage::InternalFlash;
    fixture.options.fat_content_directory = fixture.root;
    const std::string parser = "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n"
        "# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n"
        "# ESPOS_LWM2M_LIBRARY v1\n# ESPOS_WEBSOCKET_LIBRARY v1\n# ESPOS_FAT_FILESYSTEM_LIBRARY v1\n"
        "# ESPOS_FAT_STORAGE_CONFIGURATION v1\n# ESPOS_FAT_STORAGE_AUTOSTART v1\n";
    put(fixture.options.source_root / "tools/python/espos_config.py", parser);
    const auto destination = generate(fixture.options).project_directory;
    put(destination / "tools/python/espos_config.py", parser + "# user's customization\n");
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Customized parser without image support changed project files");
}

void test_fat_autostart_parser_upgrade_preserves_application()
{
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.fat_filesystem = true;
    fixture.options.fat_backend = FatStorage::InternalFlash;
    const fs::path parser_path = "tools/python/espos_config.py";
    const std::string previous_parser = "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n"
        "# ESPOS_APPLICATION_LIBRARIES v1\n# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n"
        "# ESPOS_LWM2M_LIBRARY v1\n# ESPOS_WEBSOCKET_LIBRARY v1\n# ESPOS_FAT_FILESYSTEM_LIBRARY v1\n"
        "# ESPOS_FAT_STORAGE_CONFIGURATION v1\n# ESPOS_FAT_CONTENT_IMAGE v1\n";
    const std::string startup_parser = previous_parser + "# ESPOS_FAT_STORAGE_AUTOSTART v1\n";
    put(fixture.options.source_root / parser_path, previous_parser);
    const auto destination = generate(fixture.options).project_directory;
    const std::string custom_application = "// Application startup and data access must remain untouched.\n";
    put(destination / "main/main.cpp", custom_application);
    put(destination / "main/minimal.cpp", custom_application);
    put(fixture.options.source_root / parser_path, startup_parser);
    const auto updated = regenerate(fixture.options);
    check(get(destination / parser_path) == startup_parser,
          "Owned pre-autostart configuration parser did not upgrade");
    check(backup_contains(updated.backup_directory, "espos_config.py", previous_parser),
          "Automatic FAT startup upgrade did not retain the old parser");
    check(get(destination / "main/main.cpp") == custom_application && get(destination / "main/minimal.cpp") == custom_application,
          "Automatic FAT startup upgrade rewrote application code");
    check(get(destination / "README.md").find("Configured FAT storage mounts before application startup") != std::string::npos,
          "Generated instructions still require an explicit initial FAT mount");

    put(destination / parser_path, previous_parser + "# user's custom parser behavior\n");
    const auto before_rejected = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before_rejected,
          "Customized parser without automatic FAT startup support changed the project");

    const std::string custom_supported_parser = startup_parser + "# user's compatible parser behavior\n";
    put(destination / parser_path, custom_supported_parser);
    regenerate(fixture.options);
    check(get(destination / parser_path) == custom_supported_parser,
          "Compatible custom FAT startup parser was overwritten");

    // A legacy custom parser remains usable when only the manual library API
    // is selected; there is no generated mount/startup component in that mode.
    put(destination / parser_path, previous_parser + "# user's library-only parser\n");
    fixture.options.fat_backend = FatStorage::LibraryOnly;
    regenerate(fixture.options);
    check(get(destination / parser_path) == previous_parser + "# user's library-only parser\n",
          "Library-only selection unnecessarily required automatic FAT startup support");
    check(get(destination / "main/main.cpp") == custom_application && get(destination / "main/minimal.cpp") == custom_application,
          "FAT startup transitions rewrote application code");
}

void test_fat_trace_startup_upgrade_preserves_application()
{
    const fs::path capture = "components/espos_trace/src/trace_capture.c";
    const auto legacy_lf = get(fs::path(__FILE__).parent_path() / "data/trace-capture-pre-fat-startup.c");
    check(legacy_lf.find("ESPOS_FAT_STORAGE_AUTOSTART v1") == std::string::npos,
          "Legacy trace capture fixture already contains FAT startup support");
    std::string legacy_crlf;
    for (char character : legacy_lf) legacy_crlf += character == '\n' ? "\r\n" : std::string(1, character);
    const std::string current = "// ESPOS_FAT_STORAGE_AUTOSTART v1\n// Current trace wrapper calls configured FAT startup.\n";
    for (unsigned kind = 0; kind < 3; ++kind) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.fat_filesystem = true;
        fixture.options.fat_backend = FatStorage::InternalFlash;
        const auto prior = kind == 0 ? legacy_lf : kind == 1 ? legacy_crlf : "// prior owned trace capture\n";
        put(fixture.options.source_root / capture, prior);
        const auto destination = generate(fixture.options).project_directory;
        if (kind < 2) {
            // Older exports shipped these exact files before recording their
            // ownership hash. Both newline forms must upgrade safely.
            const auto metadata = get(destination / "project.json");
            check(metadata.find("trace_capture_hash") != std::string::npos, "Trace ownership hash was not recorded");
            put(destination / "project.json", std::regex_replace(metadata,
                std::regex(",\\n  \"trace_capture_hash\": \"[0-9]+\""), ""));
            check(get(destination / "project.json").find("trace_capture_hash") == std::string::npos,
                  "Legacy test still has trace ownership metadata");
        }
        put(destination / "main/main.cpp", "// custom application\n");
        put(fixture.options.source_root / capture, current);
        fixture.options.trace_enabled = true;
        const auto updated = regenerate(fixture.options);
        check(get(destination / capture) == current, "Trace wrapper was not upgraded for configured FAT startup");
        check(backup_contains(updated.backup_directory, "trace_capture.c", prior),
              "Previous trace wrapper was not backed up during FAT startup upgrade");
        check(get(destination / "main/main.cpp") == "// custom application\n",
              "Trace/FAT startup upgrade rewrote application source");
    }

    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.fat_filesystem = true;
    fixture.options.fat_backend = FatStorage::InternalFlash;
    put(fixture.options.source_root / capture, current);
    const auto destination = generate(fixture.options).project_directory;
    const std::string customized = "// customized trace wrapper without FAT startup hook\n";
    put(destination / capture, customized);
    regenerate(fixture.options);
    check(get(destination / capture) == customized, "Disabled tracing overwrote custom trace wrapper");
    fixture.options.trace_enabled = true;
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Rejected incompatible trace/FAT startup changed project files");
    const std::string compatible = current + "// user's compatible trace customization\n";
    put(destination / capture, compatible);
    regenerate(fixture.options);
    check(get(destination / capture) == compatible, "Compatible custom trace startup wrapper was overwritten");
}

void test_fat_platformio_and_p4_defaults()
{
    Fixture fixture;
    fixture.options.output_parent = fixture.root / "pio-output";
    fs::create_directory(fixture.options.output_parent);
    fixture.options.fat_filesystem = true;
    fixture.options.fat_backend = FatStorage::InternalFlash;
    fixture.options.profile = Profile::Full;
    fixture.options.lvgl = true;
    fixture.options.platformio = true;
    put(fixture.options.source_root / "partitions.crowpanel.csv", "nvs,data,nvs,0x9000,24K\nphy_init,data,phy,0xf000,4K\nfactory,app,factory,0x10000,2M\nngram,data,0x40,0x210000,128K,readonly\n");
    put(fixture.options.source_root / "sdkconfig.crowpanel.defaults", "CONFIG_SPIRAM=y\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.crowpanel.csv\"\n");
    const auto destination = generate(fixture.options).project_directory;
    const auto defaults = get(destination / "sdkconfig.project.defaults");
    check(defaults.find("CONFIG_SPIRAM=y") != std::string::npos && defaults.find("partitions.fat.csv") != std::string::npos &&
          defaults.find("partitions.crowpanel.csv") == std::string::npos, "P4 FAT defaults lost PSRAM or retained the wrong partition map");
    check(get(destination / "platformio.ini").find("board_build.partitions = partitions.fat.csv") != std::string::npos &&
          get(destination / "platformio.ini").find("-DSDKCONFIG_DEFAULTS=sdkconfig.project.defaults") != std::string::npos,
          "PlatformIO did not use the same FAT defaults and table as native IDF");
    check(get(destination / "partitions.fat.csv").find("storage,data,fat,0x230000,0x80000") != std::string::npos,
          "P4 full FAT layout changed existing app/trie offsets");
}
void modern_grasp_fixture(Fixture& fixture)
{
    const auto actual = fs::path(ESPOS_SOURCE_DIR);
    const auto component = actual / "components/grasp";
    for (const auto& entry : fs::recursive_directory_iterator(component)) {
        if (!entry.is_regular_file()) continue;
        const auto relative = entry.path().lexically_relative(component);
        if (*relative.begin() == "tests") continue;
        const auto output = fixture.options.source_root / "components/grasp" / relative;
        fs::create_directories(output.parent_path());
        fs::copy_file(entry.path(), output, fs::copy_options::overwrite_existing);
    }
    put(fixture.options.source_root / "docs/memory-management.md", get(actual / "docs/memory-management.md"));
    const auto obsolete = fixture.options.source_root / "components/grasp/include/grasp/arduinojson/Allocator.h";
    if (fs::is_regular_file(obsolete)) fs::remove(obsolete);
    put(fixture.options.source_root / "components/grasp/tests/native/arduinojson_fakes/ArduinoJson.h", "private old test fake\n");
}

void test_grasp_json_export_and_owned_upgrade()
{
    Fixture fixture;
    modern_grasp_fixture(fixture);
    fixture.options.grasp = true;
    const fs::path api = "components/grasp/include/grasp/json/Json.h";
    const fs::path vendor = "components/grasp/third_party/nlohmann/include/nlohmann/json.hpp";
    const fs::path guide = "docs/memory-management.md";
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / api) == get(fixture.options.source_root / api), "Grasp JSON adapter missing or altered in export");
    check(get(destination / vendor) == get(fixture.options.source_root / vendor), "Real bundled nlohmann header missing or altered in export");
    check(fs::is_regular_file(destination / "components/grasp/third_party/nlohmann/LICENSE.MIT") &&
          fs::is_regular_file(destination / "components/grasp/NLOHMANN_UPSTREAM.json"), "nlohmann license/provenance missing from export");
    check(!fs::exists(destination / "components/grasp/tests"), "Grasp tests/fake Arduino dependency leaked into export");
    check(!fs::exists(destination / "components/grasp/include/grasp/arduinojson/Allocator.h"), "Fresh Grasp export retained obsolete Arduino adapter");
    check(get(destination / "project.json").find("grasp_hash.components/grasp/include/grasp/json/Json.h") != std::string::npos,
          "Grasp source ownership metadata missing");
    const auto before_api = get(destination / api);
    const auto before_guide = get(destination / guide);
    put(destination / "main/minimal.cpp", "// user application using ordinary JSON APIs\n");
    put(fixture.options.source_root / api, before_api + "\n// updated optional JSON integration\n");
    put(fixture.options.source_root / guide, before_guide + "\nUpdated JSON documentation.\n");
    const auto updated = regenerate(fixture.options);
    check(get(destination / api) == get(fixture.options.source_root / api), "Owned Grasp JSON source was not upgraded");
    check(get(destination / guide) == get(fixture.options.source_root / guide), "Owned memory guide was not upgraded");
    check(get(updated.backup_directory / "files" / api) == before_api &&
          get(updated.backup_directory / "files" / guide) == before_guide, "Grasp upgrade originals missing from backup");
    check(get(destination / "main/minimal.cpp") == "// user application using ordinary JSON APIs\n", "Grasp upgrade replaced application code");
    put(destination / guide, "# My local memory notes\n");
    put(fixture.options.source_root / guide, "# New canonical memory guide\n");
    regenerate(fixture.options);
    regenerate(fixture.options);
    check(get(destination / guide) == "# My local memory notes\n", "Regeneration claimed a custom memory guide");
}

void test_grasp_json_legacy_upgrade()
{
    const auto data = fs::path(__FILE__).parent_path() / "data/grasp-json-legacy";
    const std::pair<fs::path, fs::path> files[] = {
        {"components/grasp/CMakeLists.txt", "CMakeLists.txt"},
        {"components/grasp/include/Grasp.h", "Grasp.h"},
        {"components/grasp/include/grasp/arduinojson/Allocator.h", "ArduinoAllocator.h"},
        {"components/grasp/README.md", "README.md"},
        {"docs/memory-management.md", "memory-management.md"},
    };
    for (int kind = 0; kind != 3; ++kind) {
        Fixture fixture;
        fixture.options.grasp = true;
        std::map<fs::path, std::string> previous;
        for (const auto& item : files) {
            auto content = get(data / item.second);
            if (kind == 1) content = std::regex_replace(content, std::regex("\n"), "\r\n");
            if (kind == 2) content += "\n// previously owned integration revision\n";
            put(fixture.options.source_root / item.first, content);
            previous[item.first] = content;
        }
        const auto destination = generate(fixture.options).project_directory;
        if (kind < 2) {
            put(destination / "project.json", std::regex_replace(get(destination / "project.json"),
                std::regex(R"JSON(,\s*"grasp_hash\.[^"]+"\s*:\s*"[^"]*")JSON"), ""));
        }
        put(destination / "main/main.cpp", "// preserve legacy application\n");
        modern_grasp_fixture(fixture);
        const auto upgraded = regenerate(fixture.options);
        for (const auto& item : files) {
            if (item.second == "ArduinoAllocator.h")
                check(!fs::exists(destination / item.first), "Pristine/owned obsolete Arduino adapter was not removed");
            else check(get(destination / item.first) == get(fixture.options.source_root / item.first),
                       "Pristine/owned Grasp integration did not upgrade");
            check(get(upgraded.backup_directory / "files" / item.first) == previous[item.first],
                  "Grasp legacy upgrade lost an exact original backup");
        }
        check(get(destination / "main/main.cpp") == "// preserve legacy application\n", "Legacy Grasp upgrade changed application code");
    }
}

void test_grasp_json_customization_safety()
{
    Fixture fixture;
    modern_grasp_fixture(fixture);
    fixture.options.grasp = true;
    const fs::path cmake = "components/grasp/CMakeLists.txt";
    const fs::path umbrella = "components/grasp/include/Grasp.h";
    const fs::path api = "components/grasp/include/grasp/json/Json.h";
    const fs::path old_adapter = "components/grasp/include/grasp/arduinojson/Allocator.h";
    const auto destination = generate(fixture.options).project_directory;
    put(destination / cmake, "# Customized integration without bundled JSON includes\n");
    auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Incompatible custom Grasp CMake rejection mutated project");
    const auto compatible_cmake = get(fixture.options.source_root / cmake) + "\n# Compatible user integration\n";
    put(destination / cmake, compatible_cmake);
    put(destination / umbrella, "#pragma once\n#include <ArduinoJson.h>\n");
    before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Custom umbrella Arduino dependency rejection mutated project");
    const auto compatible_umbrella = get(fixture.options.source_root / umbrella) + "\n// local core includes\n";
    put(destination / umbrella, compatible_umbrella);
    put(destination / "components/grasp/src/grasp/Allocation.cpp", "// user's custom memory backend\n");
    put(destination / old_adapter, "// user's private obsolete adapter\n");
    regenerate(fixture.options);
    check(get(destination / cmake) == compatible_cmake && get(destination / umbrella) == compatible_umbrella,
          "Compatible custom Grasp integration overwritten");
    check(get(destination / "components/grasp/src/grasp/Allocation.cpp") == "// user's custom memory backend\n" &&
          get(destination / old_adapter) == "// user's private obsolete adapter\n", "Custom backend or obsolete adapter was deleted");
    put(destination / api, "// incompatible custom JSON integration\n");
    before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Custom JSON integration rejection mutated project");
    fixture.options.grasp = false;
    regenerate(fixture.options);
    check(get(destination / api) == "// incompatible custom JSON integration\n", "Disabled Grasp overwrote custom source");
}

void native_peripheral_fixture(Fixture& fixture)
{
    fixture.options.profile = Profile::Full;
    fixture.options.wifi = false;
    const fs::path baseline = ESPOS_SOURCE_DIR;
    put(fixture.options.source_root / "components/Drivers/CMakeLists.txt",
        get(baseline / "components/Drivers/CMakeLists.txt"));
    for (const auto* name : {"ADC/AdcDriver/AdcDriver", "DAC/DacDriver/DacDriver",
                             "GPTimer/GpTimerDriver/GpTimerDriver", "TWAI/TwaiController/TwaiController",
                             "GPIO/GpioDriver/GpioDriver", "LEDC/LedcDriver/LedcDriver",
                             "RMT/RmtDriver/RmtDriver", "PCNT/PcntDriver/PcntDriver"}) {
        put(fixture.options.source_root / "components/Drivers" / (std::string(name) + ".h"), "// native public API\n");
        put(fixture.options.source_root / "components/Drivers" / (std::string(name) + ".cpp"), "// native implementation v1\n");
    }
    put(fixture.options.source_root / "components/Drivers/Peripherals.h", "// public aggregate\n");
    put(fixture.options.source_root / "components/Drivers/ADC/README.md", "ADC guide v1\n");
    put(fixture.options.source_root / "components/Drivers/tests/private.txt", "do not export\n");
    put(fixture.options.source_root / "docs/peripheral-drivers.md", "Native peripheral guide\n");
    for (const auto* example : {"gpio_ledc", "rmt", "pcnt"})
        put(fixture.options.source_root / "examples" / example / "README.md", "Code-only example\n");
}

void test_native_peripheral_generation_and_regeneration()
{
    for (const bool crlf : {false, true}) {
        Fixture fixture;
        native_peripheral_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        const fs::path cmake = "components/Drivers/CMakeLists.txt";
        const fs::path api = "components/Drivers/ADC/AdcDriver/AdcDriver.h";
        const fs::path implementation = "components/Drivers/ADC/AdcDriver/AdcDriver.cpp";
        check(get(destination / "project.json").find("peripheral_hash.components/Drivers/ADC/") != std::string::npos,
              "Peripheral ownership was not recorded");
        check(!fs::exists(destination / "components/Drivers/tests/private.txt"), "Host-only peripheral tests exported");
        for (const auto* dependency : {"esp_adc", "esp_driver_dac", "esp_driver_gptimer", "esp_driver_twai",
                                      "esp_driver_gpio", "esp_driver_ledc", "esp_driver_rmt", "esp_driver_pcnt"})
            check(get(destination / cmake).find(dependency) != std::string::npos, "Missing public peripheral SDK dependency");
        for (const auto* path : {"GPIO/GpioDriver/GpioDriver", "LEDC/LedcDriver/LedcDriver",
                                 "RMT/RmtDriver/RmtDriver", "PCNT/PcntDriver/PcntDriver"}) {
            check(fs::is_regular_file(destination / "components/Drivers" / (std::string(path) + ".h")) &&
                  fs::is_regular_file(destination / "components/Drivers" / (std::string(path) + ".cpp")),
                  "Digital peripheral source missing from export");
        }
        for (const auto* example : {"gpio_ledc", "rmt", "pcnt"})
            check(get(destination / "examples" / example / "README.md") == "Code-only example\n",
                  "Digital peripheral example missing from export");
        put(destination / "main/main.cpp", "// preserve application and pin setup\n");
        put(destination / "application/custom.bin", "user data\n");
        put(destination / "components/Drivers/ADC/README.md", "User ADC guide\n");
        put(fixture.options.source_root / "components/Drivers/ADC/README.md", "ADC guide v2\n");
        put(fixture.options.source_root / implementation, "// native implementation v2\n");
        regenerate(fixture.options);
        check(get(destination / implementation) == "// native implementation v2\n", "Owned native driver not upgraded");
        check(get(destination / "components/Drivers/ADC/README.md") == "User ADC guide\n", "Custom peripheral guide overwritten");

        // First-generation projects have no per-file ownership. Only the known
        // pristine prior build file may be replaced, with its backup retained.
        auto legacy = get(fs::path(__FILE__).parent_path() / "data/native-peripherals-legacy/CMakeLists.txt");
        if (crlf) legacy = std::regex_replace(legacy, std::regex("\n"), "\r\n");
        put(destination / cmake, legacy);
        put(destination / "project.json", std::regex_replace(get(destination / "project.json"),
            std::regex(R"PERIPHERAL(,\s*"peripheral_hash\.[^"]+"\s*:\s*"[^"]*")PERIPHERAL"), ""));
        const auto upgraded = regenerate(fixture.options);
        check(get(destination / cmake) == get(fixture.options.source_root / cmake), "Pristine legacy Drivers build not upgraded");
        check(get(upgraded.backup_directory / "files" / cmake) == legacy, "Legacy driver build backup missing");
        check(get(destination / "main/main.cpp") == "// preserve application and pin setup\n" &&
              get(destination / "application/custom.bin") == "user data\n", "Peripheral update changed application data");

        // Upgrade the prior code-only ADC/DAC/GPTimer/TWAI package as well.
        auto analog = get(fs::path(__FILE__).parent_path() / "data/native-peripherals-analog/CMakeLists.txt");
        if (crlf) analog = std::regex_replace(analog, std::regex("\n"), "\r\n");
        put(destination / cmake, analog);
        put(destination / "project.json", std::regex_replace(get(destination / "project.json"),
            std::regex(R"PERIPHERAL(,\s*"peripheral_hash\.[^"]+"\s*:\s*"[^"]*")PERIPHERAL"), ""));
        const auto digital = regenerate(fixture.options);
        check(get(destination / cmake) == get(fixture.options.source_root / cmake), "Prior native build not upgraded");
        check(get(digital.backup_directory / "files" / cmake) == analog, "Prior native build backup missing");

        const auto compatible = get(destination / cmake) + "\n# application-specific flags\n";
        put(destination / cmake, compatible);
        regenerate(fixture.options);
        check(get(destination / cmake) == compatible, "Compatible custom peripheral wiring overwritten");
        put(destination / api, "// incompatible custom peripheral API\n");
        const auto before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Customized peripheral rejection changed project files");
    }
}


}  // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 2 && std::string(argv[1]) == "--native-peripherals") {
            test_native_peripheral_generation_and_regeneration();
            std::cout << "Native peripheral export, owned/legacy upgrades and application preservation checks passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--grasp-json") {
            test_grasp_json_export_and_owned_upgrade();
            test_grasp_json_legacy_upgrade();
            test_grasp_json_customization_safety();
            std::cout << "Grasp JSON export, ownership, legacy upgrade and customization preservation checks passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--fat-storage") {
            test_configured_fat_generation_and_regeneration();
            test_fat_custom_partition_safety();
            test_fat_custom_parser_image_upgrade_safety();
            test_fat_autostart_parser_upgrade_preserves_application();
            test_fat_trace_startup_upgrade_preserves_application();
            test_fat_platformio_and_p4_defaults();
            std::cout << "Configured FAT generation, regeneration, host content, defaults and partition preservation checks passed.\n";
            return 0;
        }
        test_validation();
        test_processor_catalog_and_export_matrix();
        test_minimal_export();
        test_full_wifi_export();
        test_generic_s3();
        test_lvgl_s3_export_and_regeneration();
        test_platformio_export();
        test_platformio_profile_defaults();
        test_platformio_path_constraints();
        test_cancel_and_failed_callback();
        test_source_links();
        test_destination_created_during_export();
        test_unknown_source_version();
        test_regeneration_preserves_code_and_yaml();
        test_regeneration_platformio_board_and_build_state();
        test_regeneration_disable_wifi_preserves_local_sources();
        test_regeneration_rejects_foreign_and_invalid_projects();
        test_regeneration_cancel_and_invalid_source_preserve_project();
        test_regeneration_rejects_destination_links();
        test_optional_libraries_are_selected_and_regenerated_independently();
        test_application_library_generation_and_regeneration();
        test_application_dependency_wiring_upgrade_preserves_customization();
        test_configuration_tool_upgrade_preserves_custom_scripts();
        test_trace_export_and_regeneration();
        test_lwm2m_security_source_upgrades();
        test_lwm2m_tls_pinned_export();
        test_lwm2m_guide_and_example_upgrades();
        test_lwm2m_legacy_guide_and_example_upgrades();
        test_fat_filesystem_selection_and_regeneration();
        test_websocket_selection_export_and_regeneration();
        test_websocket_source_and_guide_upgrades();
        test_regeneration_rejects_unsupported_yaml_without_changing_files();
        std::cout << "Generator validation, export, regeneration, feature, portability, preservation and cancellation tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Generator test failed: " << error.what() << '\n';
        return 1;
    }
}

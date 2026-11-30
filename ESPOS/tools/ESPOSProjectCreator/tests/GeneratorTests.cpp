#include "ProjectGenerator.h"
#include "BootScreenTestPng.h"
#include "SntpConfiguration.h"
#include "LvglConfiguration.h"
#include "FatConfiguration.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#endif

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

bool backup_contains(const fs::path& directory, const fs::path& name, const std::string& value);

std::map<fs::path, std::string> snapshot(const fs::path& root)
{
    std::map<fs::path, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (entry.is_regular_file()) result.emplace(entry.path().lexically_relative(root), get(entry.path()));
    return result;
}

// Include empty directories and reparse points when checking transaction
// rollback. Do not follow a cache junction into another project or directory.
std::map<fs::path, std::string> tree_snapshot(const fs::path& root)
{
    std::map<fs::path, std::string> result;
    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        const auto relative = it->path().lexically_relative(root);
        bool link = fs::is_symlink(it->symlink_status());
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(it->path().c_str());
        check(attributes != INVALID_FILE_ATTRIBUTES, "Could not inspect a tree snapshot entry");
        link = link || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#endif
        if (link) {
            result.emplace(relative, "reparse point");
            it.disable_recursion_pending();
        } else if (it->is_directory()) result.emplace(relative, "directory");
        else if (it->is_regular_file()) result.emplace(relative, "file:" + get(it->path()));
        else throw std::runtime_error("Unexpected file type in transaction fixture");
    }
    return result;
}

#ifdef _WIN32
class NoDeleteShareHandle {
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    bool directory_;
public:
    NoDeleteShareHandle(const fs::path& path, bool directory) : directory_(directory) {
        handle_ = CreateFileW(path.c_str(), directory ? FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES : GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Could not open the real no-delete-share fixture handle: " + std::to_string(GetLastError()));
    }
    ~NoDeleteShareHandle() { if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_); }
    NoDeleteShareHandle(const NoDeleteShareHandle&) = delete;
    NoDeleteShareHandle& operator=(const NoDeleteShareHandle&) = delete;
    void check_usable() const {
        BY_HANDLE_FILE_INFORMATION information{};
        check(GetFileInformationByHandle(handle_, &information) != 0, "Regeneration invalidated an open IDE handle");
        check(((information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory_,
              "An IDE handle no longer refers to its original object type");
    }
};

void check_open_handle_blocks_parent_rename(const fs::path& cache)
{
    const auto probe = cache.parent_path() / (cache.filename().wstring() + L".rename-probe");
    std::error_code error;
    fs::rename(cache, probe, error);
    if (!error) {
        fs::rename(probe, cache);
        throw std::runtime_error("The real fixture handle did not block the whole-cache rename");
    }
    check(error.value() == ERROR_ACCESS_DENIED || error.value() == ERROR_SHARING_VIOLATION ||
          error.value() == ERROR_LOCK_VIOLATION, "The cache rename failed for an unrelated reason");
}
#endif

// Windows junction creation does not require the symlink privilege. Its target
// is another directory owned by the same temporary fixture, outside the project.
class CacheDirectoryLink {
    fs::path path_;
public:
    CacheDirectoryLink(const fs::path& path, const fs::path& target) : path_(path) {
#ifdef _WIN32
        struct MountPoint {
            DWORD tag;
            WORD data_length, reserved;
            WORD substitute_offset, substitute_length, print_offset, print_length;
            WCHAR names[4096];
        } data{};
        const auto print = fs::absolute(target).wstring();
        const auto substitute = print.rfind(L"\\\\", 0) == 0
            ? L"\\??\\UNC\\" + print.substr(2) : L"\\??\\" + print;
        const auto characters = substitute.size() + 1 + print.size() + 1;
        check(characters < sizeof(data.names) / sizeof(data.names[0]), "Junction target is too long");
        data.tag = IO_REPARSE_TAG_MOUNT_POINT;
        data.substitute_length = static_cast<WORD>(substitute.size() * sizeof(WCHAR));
        data.print_offset = static_cast<WORD>((substitute.size() + 1) * sizeof(WCHAR));
        data.print_length = static_cast<WORD>(print.size() * sizeof(WCHAR));
        data.data_length = static_cast<WORD>(8 + characters * sizeof(WCHAR));
        std::copy(substitute.begin(), substitute.end(), data.names);
        std::copy(print.begin(), print.end(), data.names + substitute.size() + 1);
        check(fs::create_directory(path_), "Could not create the junction fixture directory");
        const auto handle = CreateFileW(path_.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            fs::remove(path_);
            throw std::runtime_error("Could not open the junction fixture directory");
        }
        DWORD returned = 0;
        const auto created = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data,
            8 + data.data_length, nullptr, 0, &returned, nullptr);
        const auto error = GetLastError();
        CloseHandle(handle);
        if (!created) {
            fs::remove(path_);
            throw std::runtime_error("Could not create the cache junction fixture: " + std::to_string(error));
        }
#else
        fs::create_directory_symlink(target, path_);
#endif
    }
    ~CacheDirectoryLink() { std::error_code ignored; fs::remove(path_, ignored); }
    CacheDirectoryLink(const CacheDirectoryLink&) = delete;
    CacheDirectoryLink& operator=(const CacheDirectoryLink&) = delete;
};

std::string compact(std::string value)
{
    value.erase(std::remove_if(value.begin(), value.end(), [](char character) {
        return character == ' ' || character == '\t' || character == '\r' || character == '\n';
    }), value.end());
    return value;
}

// The generator emits plain block mappings with canonical scalar spellings.
// Compare every section and value while allowing regeneration to relocate
// managed blocks; byte equality would incorrectly make YAML key order a setting.
std::map<std::string, std::string> generated_yaml_fields(const std::string& document)
{
    const std::regex field(R"(^([ ]*)([a-zA-Z_][a-zA-Z0-9_-]*):[ \t]*(.*)$)");
    std::map<std::string, std::string> result;
    std::vector<std::pair<std::size_t, std::string>> parents;
    std::istringstream input(document);
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') continue;
        std::smatch match;
        check(std::regex_match(line, match, field), "Unexpected syntax in generated YAML settings");
        const auto indent = static_cast<std::size_t>(match[1].length());
        while (!parents.empty() && indent <= parents.back().first) parents.pop_back();
        check(indent == 0 || (!parents.empty() && indent == parents.back().first + 2),
              "Unexpected nesting in generated YAML settings");
        const auto path = parents.empty() ? match[2].str() : parents.back().second + "." + match[2].str();
        auto value = match[3].str();
        const auto end = value.find_last_not_of(" \t");
        value = end == std::string::npos ? std::string{} : value.substr(0, end + 1);
        check(result.emplace(path, value).second, "Duplicate key in generated YAML settings");
        if (value.empty()) parents.emplace_back(indent, path);
    }
    return result;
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
        for (const auto* path : {"components/p4_framebuffer/CMakeLists.txt", "components/p4_framebuffer/linker.lf", "components/p4_framebuffer/include/espos_lcd_dpi.h",
                "components/p4_framebuffer/src/espos_lcd_panel_dpi.c", "components/p4_framebuffer/src/BorrowedBuffers.c",
                "components/p4_framebuffer/priv_include/mipi_dsi_priv.h", "components/p4_framebuffer/LICENSE",
                "components/p4_framebuffer/UPSTREAM.json", "Keyboard/include/espos_keyboard/detail/DpiFramebuffer.h",
                "Keyboard/include/espos_keyboard/detail/Rgb565WireFormat.h",
                "Keyboard/CrowPanelDisplayEsp.cpp"})
            put(options.source_root / path, std::string("// fixture P4 API: ") + path + "\n");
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

void test_submodule_export_and_regeneration()
{
    for (const auto profile : {Profile::Minimal, Profile::Full}) for (const bool pointer : {false, true}) {
        Fixture fixture;
        auto& options = fixture.options;
        options.profile = profile;
        options.wifi = true;
        options.websocket = true;
        options.core_mqtt = true;
        // Drivers is an aggregate submodule with independent driver leaves.
        put(options.source_root / "components/Drivers/CMakeLists.txt", "# aggregate drivers\n");
        put(options.source_root / "components/Drivers/Sensor/src/Sensor.cpp", "// checked-out driver source\n");
        put(options.source_root / "components/Drivers/Sensor/LICENSE", "driver license\n");
        const std::string modules = "[submodule \"Sensor\"]\npath = Sensor\nurl = https://example.invalid/Sensor.git\n";
        put(options.source_root / "components/Drivers/.gitmodules", modules);
        put(options.source_root / "components/Drivers/.gitignore", "build/\n");
        for (const auto* relative : {"components/Drivers", "components/Drivers/Sensor", "components/websocket",
                "Keyboard/AdvancedKeyboard", "third_party/freertos", "third_party/wifi",
                "third_party/freertos_libraries/components/core_mqtt/upstream"}) {
            const auto metadata = options.source_root / relative / ".git";
            if (pointer) put(metadata, "gitdir: /source-checkout-only/modules/private\n");
            else put(metadata / "config", "source checkout Git configuration\n");
        }
        put(options.source_root / "components/Drivers/Sensor/private/.GIT", "gitdir: /private\n");
        const auto source_before = snapshot(options.source_root);
        const auto destination = generate(options).project_directory;
        check(snapshot(options.source_root) == source_before, "Submodule export changed checked-out sources or Git metadata");
        check(get(destination / "components/Drivers/Sensor/src/Sensor.cpp") == "// checked-out driver source\n" &&
              get(destination / "components/Drivers/Sensor/LICENSE") == "driver license\n",
              "Nested driver submodule source or license missing from export");
        check(get(destination / "components/Drivers/.gitmodules") == modules &&
              get(destination / "components/Drivers/.gitignore") == "build/\n",
              "Export discarded tracked upstream submodule or ignore metadata");
        check(get(destination / "third_party/freertos_libraries/components/core_mqtt/upstream/source/library.c") == "// pinned source\n",
              "Checked-out optional upstream source missing from export");
        for (const auto& entry : fs::recursive_directory_iterator(destination)) {
            auto name = entry.path().filename().u8string();
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            check(name != ".git", "Git pointer file or directory leaked into the generated project");
        }
        const auto metadata_before = get(destination / "project.json");
        const auto git_path = pointer ? fs::path(".git") : fs::path(".git/config");
        const std::string project_git = pointer ? "gitdir: /user-owned/modules/project\n" : "user-owned Git configuration\n";
        put(destination / git_path, project_git);
        // Changing only checkout metadata must not alter recorded source hashes.
        const auto source_git = options.source_root / "components/websocket/.git";
        put(pointer ? source_git : source_git / "config", "checkout metadata changed\n");
        regenerate(options);
        check(get(destination / "project.json") == metadata_before, "Git checkout metadata changed generated source hashes");
        const fs::path code = "components/websocket/src/Server.cpp";
        const auto previous = get(destination / code);
        put(options.source_root / code, "// updated checked-out library source\n");
        const auto updated = regenerate(options);
        check(get(destination / code) == "// updated checked-out library source\n" &&
              get(updated.backup_directory / "files" / code) == previous,
              "Submodule source content was not safely upgraded through recorded hashes");
        check(get(destination / "project.json") != metadata_before, "Changed submodule source did not update ownership hashes");
        check(get(destination / git_path) == project_git, "Regeneration changed the generated project's own Git metadata");
    }
}

void test_pinned_vendor_rejects_git_metadata()
{
    for (const auto* relative : {".git", ".git/config", "nested/.GIT"}) {
        Fixture fixture;
        const auto vendor = fixture.options.source_root / "third_party/freertos";
        put(vendor / relative, "private checkout metadata\n");
        put(vendor / "UPSTREAM.json", std::string("{\"files\":[{\"path\":\"CMakeLists.txt\"},{\"path\":\"LICENSE\"},{\"path\":\"") + relative + "\"}]}\n");
        const auto before = snapshot(fixture.options.source_root);
        bool rejected = false;
        try { generate(fixture.options); }
        catch (const std::exception& error) { rejected = std::string(error.what()).find("Git metadata") != std::string::npos; }
        check(rejected, "Pinned vendor inventory was allowed to export Git metadata");
        check(fs::is_empty(fixture.options.output_parent) && snapshot(fixture.options.source_root) == before,
              "Rejected pinned Git metadata changed source files or left output behind");
    }
}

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
        {
            Fixture fixture;
            auto& options = fixture.options;
            options.board = processor.board;
            options.profile = Profile::Full;
            options.lvgl = true;
            options.output_parent = fixture.root / "processor-output";
            fs::create_directory(options.output_parent);
            check(validate(options).empty(), "A full processor/LVGL configuration was rejected");
            const auto project = espos::creator::generate(options).project_directory;
            check(get(project / "project.json").find(std::string("\"target\": \"") + processor.id + "\"") != std::string::npos,
                  "Export metadata has the wrong processor");
            check(get(project / "CMakePresets.json").find(std::string("\"IDF_TARGET\": \"") + processor.id + "\"") != std::string::npos,
                  "Native preset has the wrong processor");
            check(get(project / "espos.yaml").find("lvgl:\n  enabled: true") != std::string::npos,
                  "LVGL was lost for a selected processor");
            check(validate_regeneration(options).empty(), "A newly exported processor cannot be regenerated");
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
    check(!fs::exists(destination / "platformio.ini"), "Native export must omit removed backend files");
    check(!fs::exists(destination / "boards/espos-crowpanel-p4.json"), "Unselected PlatformIO board artifact was created");
    check(!fs::exists(destination / "tools/platformio/espos_prepare.py"), "Unselected PlatformIO hook was created");
    check(!fs::exists(destination / "tools/platformio/ensure_yaml.py"), "Unselected PlatformIO Python bootstrap was created");
    check(!fs::exists(destination / "pioarduino.lock.json") && !fs::exists(destination / "tools/setup_pioarduino.py"),
          "A native-only export unexpectedly includes the pioarduino installer");
    check(get(destination / "CMakeLists.txt").find("ESPOS_PLATFORMIO") == std::string::npos,
          "Native export unexpectedly contains PlatformIO bootstrap logic");
    check(compact(get(destination / "project.json")).find("\"build_system\":\"esp-idf\"") != std::string::npos,
          "Metadata must select native ESP-IDF");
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
    {
        Fixture fixture;
        auto& options = fixture.options;
        options.output_parent = fixture.root / "lvgl-output";
        fs::create_directory(options.output_parent);
        options.board = Board::GenericS3;
        options.profile = Profile::Full;
        options.lvgl = true;
        check(validate(options).empty(), "Full S3 LVGL export should validate for either backend");
        const auto destination = espos::creator::generate(options).project_directory;
        const auto check_s3_settings = [&] {
            check(generated_yaml_fields(get(destination / "espos.yaml")) == generated_yaml_fields(yaml(options)),
                  "S3 LVGL YAML changed a section or selected value");
            const auto metadata = compact(get(destination / "project.json"));
            check(metadata.find("\"target\":\"esp32s3\"") != std::string::npos &&
                  metadata.find("\"lvgl\":true") != std::string::npos,
                  "S3 LVGL metadata has a stale target or disabled LVGL");
            const auto presets = get(destination / "CMakePresets.json");
            check(presets.find("esp32s3") != std::string::npos &&
                  presets.find("sdkconfig.project.defaults") != std::string::npos &&
                  presets.find("sdkconfig.crowpanel.defaults") == std::string::npos,
                  "S3 LVGL must use S3 defaults rather than CrowPanel hardware defaults");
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

void lvgl_display_fixture(Fixture& fixture)
{
    const auto& root = fixture.options.source_root;
    put(root / "tools/python/espos_config.py", "# ESPOS_LVGL_CONFIGURATION v1\n# ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM\n# ESPOS_LVGL_PSRAM_MODE\n# fixture display configuration parser\n");
    for (const auto* relative : {"sdkconfig.crowpanel-advance7.defaults", "partitions.crowpanel-advance7.csv"})
        put(root / relative, get(fs::path(ESPOS_SOURCE_DIR) / relative));
    for (const auto* relative : {"Keyboard/CustomDisplayEsp.cpp", "Keyboard/CrowPanelAdvance7DisplayEsp.cpp", "Keyboard/include/espos_keyboard/CrowPanelAdvance7Display.h",
            "Keyboard/include/espos_keyboard/detail/CrowPanelAdvance7.h", "Keyboard/include/espos_keyboard/detail/DisplayDrawBuffer.h",
            "Keyboard/include/espos_keyboard/detail/RgbFramebuffer.h", "components/lovyangfx/CMakeLists.txt",
            "components/lovyangfx/NativeCore.cpp", "components/lovyangfx/README.md", "components/lovyangfx/UPSTREAM.json",
            "components/lovyangfx/upstream/src/LovyanGFX.hpp", "components/lovyangfx/upstream/license.txt"})
        put(root / relative, std::string("// fixture v1: ") + relative + "\n");
}

void select_advance7_display(Options& options)
{
    options.board = Board::GenericS3; options.profile = Profile::Full; options.lvgl = true;
    options.lvgl_board = "crowpanel_advance_7_s3"; options.lvgl_width = 800; options.lvgl_height = 480;
    options.lvgl_rotation = 90; options.lvgl_buffer_lines = 40; options.lvgl_double_buffer = true;
}

void test_lvgl_display_export_and_legacy_migration()
{
    {
        Fixture fixture;
        lvgl_display_fixture(fixture);
        auto& options = fixture.options;
        options.output_parent = fixture.root / "lvgl-display-output"; fs::create_directory(options.output_parent);
        options.board = Board::GenericS3; options.profile = Profile::Full; options.lvgl = true;
        const auto destination = generate(options).project_directory;
        check(!fs::exists(destination / "components/lovyangfx"), "Automatic S3 callbacks unexpectedly exported LovyanGFX");
        auto legacy_metadata = get(destination / "project.json");
        for (const auto* key : {"lvgl_settings_version", "lvgl_board", "lvgl_width", "lvgl_height", "lvgl_rotation", "lvgl_buffer_lines", "lvgl_double_buffer"}) {
            const auto offset = legacy_metadata.find(std::string("\"") + key + "\"");
            check(offset != std::string::npos, "Generated LVGL metadata field missing");
            const auto begin = legacy_metadata.rfind(',', offset);
            auto end = legacy_metadata.find('\n', offset);
            check(begin != std::string::npos && end != std::string::npos, "Unexpected metadata fixture layout");
            if (legacy_metadata[end - 1] == ',') --end;
            legacy_metadata.erase(begin, end - begin);
        }
        put(destination / "project.json", legacy_metadata);
        auto legacy_yaml = get(destination / "espos.yaml");
        const auto display = legacy_yaml.find("\nlvgl:\n");
        const auto libraries = legacy_yaml.find("\nlibraries:", display);
        check(display != std::string::npos && libraries != std::string::npos, "LVGL YAML fixture block missing");
        legacy_yaml.replace(display, libraries - display, "\nlvgl:\n  enabled: true\n  application_hint: keep-this\n");
        put(destination / "espos.yaml", legacy_yaml);
        put(destination / "main/custom.cpp", "// keep application display integration\n");
        put(destination / "components/GeneratedUI/espos-ui.json", "{\"application_document\":true}\n");
        put(destination / "components/GeneratedUI/assets/user.bin", std::string("asset\0bytes", 11));
        put(destination / "Keyboards/en-US-qwerty.json", "{\"custom_keyboard\":true}\n");
        select_advance7_display(options);
        const auto updated = regenerate(options);
        check(backup_contains(updated.backup_directory, "espos.yaml", legacy_yaml), "The old boolean-only display YAML was not backed up");
        const auto fields = generated_yaml_fields(get(destination / "espos.yaml"));
        check(fields.at("lvgl.board") == "crowpanel_advance_7_s3" && fields.at("lvgl.width") == "800" &&
              fields.at("lvgl.height") == "480" && fields.at("lvgl.rotation") == "90" &&
              fields.at("lvgl.buffer_lines") == "40" && fields.at("lvgl.double_buffer") == "true" &&
              fields.at("lvgl.application_hint") == "keep-this", "Display migration lost selected settings or application YAML keys");
        Options loaded = options;
        check(load_lvgl_configuration(destination, loaded) && detail::lvgl_metadata(loaded) == detail::lvgl_metadata(options),
              "Generated display configuration did not reload");
        check(get(destination / "CMakePresets.json").find("sdkconfig.crowpanel-advance7.defaults") != std::string::npos &&
              get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_OCT=y") != std::string::npos &&
              get(destination / "partitions.crowpanel-advance7.csv").find("0x800000") != std::string::npos,
              "Advance7 native defaults lost OPI PSRAM or the adequate application slot");
        check(get(destination / "components/lovyangfx/NativeCore.cpp") == get(options.source_root / "components/lovyangfx/NativeCore.cpp") &&
              fs::is_regular_file(destination / "components/lovyangfx/upstream/license.txt"), "Advance7 dependency or license missing");
        const auto original_port = get(destination / "Keyboard/CrowPanelAdvance7DisplayEsp.cpp");
        put(options.source_root / "Keyboard/CrowPanelAdvance7DisplayEsp.cpp", "// maintained Advance7 port v2\n");
        const auto upgraded = regenerate(options);
        check(get(destination / "Keyboard/CrowPanelAdvance7DisplayEsp.cpp") == "// maintained Advance7 port v2\n" &&
              backup_contains(upgraded.backup_directory, "CrowPanelAdvance7DisplayEsp.cpp", original_port), "Owned display port did not upgrade with its exact backup");
        check(get(destination / "main/custom.cpp") == "// keep application display integration\n" &&
              get(destination / "components/GeneratedUI/espos-ui.json") == "{\"application_document\":true}\n" &&
              get(destination / "components/GeneratedUI/assets/user.bin") == std::string("asset\0bytes", 11) &&
              get(destination / "Keyboards/en-US-qwerty.json") == "{\"custom_keyboard\":true}\n", "Display configuration replaced authored application/UI/keyboard data");
        put(destination / "Keyboard/CrowPanelAdvance7DisplayEsp.cpp", "// user-owned customized panel port\n");
        const auto before = snapshot(destination);
        fails([&] { regenerate(options); });
        check(snapshot(destination) == before, "Rejecting a customized display port changed project files");
    }
}

void test_lvgl_psram_buffer_generation()
{
    for (const auto board : {Board::GenericS3, Board::CrowPanelP4}) {
        Fixture fixture; lvgl_display_fixture(fixture);
        auto& options = fixture.options;
        options.board = board; options.profile = Profile::Full; options.lvgl = true;
        const auto destination = generate(options).project_directory;
        check(generated_yaml_fields(get(destination / "espos.yaml")).at("lvgl.draw_buffers_in_psram") == "false",
              "Draw buffers must default to internal RAM");
        put(destination / "main/custom.cpp", "// preserve the application\n");
        options.lvgl_draw_buffers_in_psram = true;
        const auto changed = regenerate(options);
        check(generated_yaml_fields(get(destination / "espos.yaml")).at("lvgl.draw_buffers_in_psram") == "true",
              "Regeneration lost the selected PSRAM buffers");
        check(get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM=y") != std::string::npos &&
              get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_BOOT_INIT=y") != std::string::npos &&
              get(destination / "CMakePresets.json").find("sdkconfig.project.defaults") != std::string::npos,
              "PSRAM draw buffers did not enable external RAM in the selected build defaults");
        if (board == Board::CrowPanelP4)
            check(get(destination / "sdkconfig.project.defaults").find("CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y") != std::string::npos,
                  "PSRAM selection lost the P4 board defaults");
        check(fs::exists(destination / "Keyboard/include/espos_keyboard/detail/DisplayDrawBuffer.h") &&
              get(destination / "project.json").find("startup_hash.Keyboard/include/espos_keyboard/detail/DisplayDrawBuffer.h") != std::string::npos,
              "Draw-buffer policy was not exported and tracked for future upgrades");
        check(get(destination / "main/custom.cpp") == "// preserve the application\n" && !changed.backup_directory.empty(),
              "Changing buffer placement lost application code or regeneration backups");
        options.lvgl_draw_buffers_in_psram = false;
        regenerate(options);
        check(generated_yaml_fields(get(destination / "espos.yaml")).at("lvgl.draw_buffers_in_psram") == "false",
              "Draw buffers could not be switched back to internal RAM");
        if (board == Board::GenericS3)
            check(get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM=y") == std::string::npos,
                  "The RAM option unexpectedly enabled generic-board PSRAM");
    }
}

void test_advance7_restores_octal_psram_from_custom_quad_cache()
{
    // Reproduce a physical N16R8 board generated as a generic custom display:
    // enabling PSRAM alone lets ESP-IDF cache its default Quad/40 MHz mode.
    // The known board preset must fix both selected-defaults paths, regardless
    // of whether LVGL draw buffers themselves live in internal RAM or PSRAM.
    for (const bool psram_buffers : {false, true}) {
        Fixture fixture; lvgl_display_fixture(fixture);
        auto& options = fixture.options;
        options.board = Board::GenericS3; options.profile = Profile::Full; options.lvgl = true;
        options.lvgl_board = "custom"; options.lvgl_width = 1024; options.lvgl_height = 600;
        options.lvgl_draw_buffers_in_psram = true;
        const auto destination = generate(options).project_directory;
        const auto generic_defaults = get(destination / "sdkconfig.project.defaults");
        const std::string quad_cache = "CONFIG_IDF_TARGET=\"esp32s3\"\nCONFIG_SPIRAM=y\n"
            "CONFIG_SPIRAM_MODE_QUAD=y\nCONFIG_SPIRAM_SPEED_40M=y\nCONFIG_SPIRAM_BOOT_INIT=y\n";
        put(destination / "sdkconfig", quad_cache);
        put(destination / "build/quad-mode-cache.txt", "previous physical build\n");
        put(destination / ".creator/qemu/sdkconfig", "unchanged running emulator configuration\n");
        put(destination / ".creator/qemu/flash.bin", "unchanged running emulator flash\n");
        put(destination / "main/application.cpp", "// preserve authored application\n");
        put(destination / "Keyboard/CustomDisplayEsp.cpp", "// preserve authored custom display callbacks\n");

        select_advance7_display(options);
        options.lvgl_draw_buffers_in_psram = psram_buffers;
        const auto updated = regenerate(options);
        const auto defaults_name = psram_buffers ? "sdkconfig.project.defaults" : "sdkconfig.crowpanel-advance7.defaults";
        const auto selected = get(destination / defaults_name);
        check(get(destination / "CMakePresets.json").find(defaults_name) != std::string::npos &&
              selected.find("CONFIG_SPIRAM_MODE_OCT=y") != std::string::npos &&
              selected.find("CONFIG_SPIRAM_SPEED_80M=y") != std::string::npos &&
              selected.find("CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y") != std::string::npos &&
              selected.find("CONFIG_SPIRAM_MODE_QUAD=y") == std::string::npos,
              "Advance7 board selection retained generic Quad PSRAM or lost N16R8 defaults");
        check(!fs::exists(destination / "sdkconfig") && !fs::exists(destination / "build") &&
              backup_contains(updated.backup_directory, "sdkconfig", quad_cache) &&
              backup_contains(updated.backup_directory, "quad-mode-cache.txt", "previous physical build\n") &&
              backup_contains(updated.backup_directory, "sdkconfig.project.defaults", generic_defaults),
              "Switching from custom Quad PSRAM retained an active stale cache or lost its exact backup");
        const auto fields = generated_yaml_fields(get(destination / "espos.yaml"));
        check(fields.at("lvgl.board") == "crowpanel_advance_7_s3" && fields.at("lvgl.width") == "800" &&
              fields.at("lvgl.height") == "480" && fields.at("lvgl.draw_buffers_in_psram") == (psram_buffers ? "true" : "false"),
              "Advance7 correction did not preserve the requested draw-buffer placement");
        check(get(destination / "main/application.cpp") == "// preserve authored application\n" &&
              get(destination / "Keyboard/CustomDisplayEsp.cpp") == "// preserve authored custom display callbacks\n" &&
              get(destination / ".creator/qemu/sdkconfig") == "unchanged running emulator configuration\n" &&
              get(destination / ".creator/qemu/flash.bin") == "unchanged running emulator flash\n",
              "Correcting physical PSRAM settings changed application code or isolated QEMU state");
    }
}

void test_custom_psram_mode_preserves_panel_geometry()
{
    Fixture fixture; lvgl_display_fixture(fixture);
    auto& options = fixture.options;
    options.board = Board::GenericS3; options.profile = Profile::Full; options.lvgl = true;
    options.lvgl_board = "custom"; options.lvgl_width = 1024; options.lvgl_height = 600;
    options.lvgl_draw_buffers_in_psram = true;
    const auto destination = generate(options).project_directory;
    check(get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_") == std::string::npos,
          "Automatic custom PSRAM mode stopped respecting hardware SDK defaults");
    const std::string quad_cache = "CONFIG_SPIRAM=y\nCONFIG_SPIRAM_MODE_QUAD=y\nCONFIG_SPIRAM_SPEED_40M=y\n";
    put(destination / "sdkconfig", quad_cache);
    put(destination / "main/application.cpp", "// retain authored application\n");
    put(destination / ".creator/qemu/flash.bin", "retain active emulator flash\n");
    options.lvgl_psram_mode = "octal";
    const auto updated = regenerate(options);
    auto fields = generated_yaml_fields(get(destination / "espos.yaml"));
    check(fields.at("lvgl.board") == "custom" && fields.at("lvgl.width") == "1024" &&
          fields.at("lvgl.height") == "600" && fields.at("lvgl.psram_mode") == "octal" &&
          get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_OCT=y") != std::string::npos &&
          get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_QUAD=y") == std::string::npos,
          "Selecting Octal PSRAM changed the panel geometry or omitted its physical memory mode");
    check(!fs::exists(destination / "sdkconfig") && backup_contains(updated.backup_directory, "sdkconfig", quad_cache) &&
          get(destination / "main/application.cpp") == "// retain authored application\n" &&
          get(destination / ".creator/qemu/flash.bin") == "retain active emulator flash\n",
          "Correcting custom PSRAM mode lost its old cache, authored application or isolated QEMU state");
    Options loaded;
    check(load_lvgl_configuration(destination, loaded) && loaded.lvgl_psram_mode == "octal",
          "A generated explicit PSRAM mode could not be reloaded");
    options.lvgl_psram_mode = "quad";
    regenerate(options);
    check(get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_QUAD=y") != std::string::npos &&
          get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_OCT=y") == std::string::npos,
          "Selecting Quad PSRAM retained the previous Octal setting");
    options.lvgl_draw_buffers_in_psram = false;
    regenerate(options);
    check(get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_") == std::string::npos &&
          generated_yaml_fields(get(destination / "espos.yaml")).at("lvgl.psram_mode") == "quad",
          "Internal draw buffers applied a dormant PSRAM override or lost its remembered value");
}

void test_p4_caller_framebuffer_generation()
{
    Fixture fixture;
    auto& options = fixture.options;
    options.board = Board::CrowPanelP4; options.profile = Profile::Full; options.lvgl = true;
    const auto destination = generate(options).project_directory;
    const std::string api = "components/p4_framebuffer/src/espos_lcd_panel_dpi.c";
    check(fs::is_regular_file(destination / api) &&
          fs::is_regular_file(destination / "components/p4_framebuffer/include/espos_lcd_dpi.h") &&
          get(destination / "project.json").find("startup_hash." + api) != std::string::npos,
          "P4 caller-buffer component was not exported with ownership metadata");
    put(destination / "main/custom.cpp", "// preserve application framebuffer usage\n");
    const auto previous = get(destination / api);
    put(options.source_root / api, "// maintained P4 caller-framebuffer implementation v2\n");
    const auto updated = regenerate(options);
    check(get(destination / api) == get(options.source_root / api) &&
          backup_contains(updated.backup_directory, "espos_lcd_panel_dpi.c", previous) &&
          get(destination / "main/custom.cpp") == "// preserve application framebuffer usage\n",
          "P4 API regeneration did not update owned code with backups and preserve the application");
    put(destination / api, "// customized caller-buffer driver\n");
    const auto before = snapshot(destination);
    fails([&] { regenerate(options); });
    check(snapshot(destination) == before, "Rejecting a customized P4 API changed project files");

    Fixture s3;
    s3.options.board = Board::GenericS3; s3.options.profile = Profile::Full; s3.options.lvgl = true;
    const auto s3_project = generate(s3.options).project_directory;
    check(!fs::exists(s3_project / "components/p4_framebuffer") &&
          !fs::exists(s3_project / "Keyboard/include/espos_keyboard/detail/DpiFramebuffer.h"),
          "A non-P4 display export pulled in the P4-specific caller-buffer extension");
    Fixture incomplete;
    incomplete.options.profile = Profile::Full; incomplete.options.lvgl = true;
    fs::remove(incomplete.options.source_root / "components/p4_framebuffer/linker.lf");
    fails([&] { generate(incomplete.options); });
    check(fs::is_empty(incomplete.options.output_parent), "An incomplete P4 component was discovered after publishing files");
}

void test_lvgl_display_custom_and_source_preflight()
{
    {
        Fixture fixture; lvgl_display_fixture(fixture);
        auto& options = fixture.options;
        options.profile = Profile::Full; options.lvgl = true; options.board = Board::GenericS3;
        options.lvgl_board = "custom"; options.lvgl_width = 960; options.lvgl_height = 540; options.lvgl_rotation = 270; options.lvgl_buffer_lines = 24;
        const auto destination = generate(options).project_directory;
        check(!fs::exists(destination / "components/lovyangfx") && !fs::exists(destination / "sdkconfig.crowpanel-advance7.defaults"),
              "Custom callbacks pulled in unrelated physical-board dependencies");
        check(generated_yaml_fields(get(destination / "espos.yaml")).at("lvgl.width") == "960", "Custom callback geometry was lost");
        put(destination / "Keyboard/CustomDisplayEsp.cpp", "// application-owned flush and touch callbacks\n");
        regenerate(options);
        check(get(destination / "Keyboard/CustomDisplayEsp.cpp") == "// application-owned flush and touch callbacks\n",
              "Display regeneration overwrote application-owned custom callbacks");
    }
    for (const auto* missing : {"Keyboard/CrowPanelAdvance7DisplayEsp.cpp", "Keyboard/include/espos_keyboard/detail/RgbFramebuffer.h",
                              "components/lovyangfx/upstream/src/LovyanGFX.hpp", "sdkconfig.crowpanel-advance7.defaults"}) {
        Fixture fixture; lvgl_display_fixture(fixture); select_advance7_display(fixture.options);
        check(fs::remove(fixture.options.source_root / missing), "Missing-source fixture was absent");
        fails([&] { generate(fixture.options); });
        check(fs::is_empty(fixture.options.output_parent), "Missing display source was discovered after publishing project files");
    }
    {
        Fixture fixture; select_advance7_display(fixture.options);
        check(validate(fixture.options).find("LVGL display configuration") != std::string::npos,
              "An old configuration parser silently accepted unsupported display settings");
    }
    {
        Fixture fixture; lvgl_display_fixture(fixture); select_advance7_display(fixture.options);
        fixture.options.fat_filesystem = true; fixture.options.fat_backend = FatStorage::InternalFlash;
        fixture.options.fat_partition_size_kib = 1024;
        const auto destination = generate(fixture.options).project_directory;
        check(get(destination / "partitions.fat.csv").find("0x800000") != std::string::npos &&
              get(destination / "sdkconfig.project.defaults").find("CONFIG_SPIRAM_MODE_OCT=y") != std::string::npos &&
              get(destination / "CMakePresets.json").find("sdkconfig.project.defaults") != std::string::npos,
              "Advance7 FAT configuration lost the 16 MiB layout or OPI PSRAM defaults");
    }
    {
        Fixture fixture; lvgl_display_fixture(fixture); select_advance7_display(fixture.options);
        const auto destination = generate(fixture.options).project_directory;
        const auto original = get(destination / "main/CMakeLists.txt");
        put(fixture.options.source_root / "main/CMakeLists.txt", "# ESPOS_LVGL_DISPLAY_SETUP v1\n# all display ports start through the shared lifecycle\n");
        const auto updated = regenerate(fixture.options);
        check(backup_contains(updated.backup_directory, "CMakeLists.txt", original) &&
              get(destination / "main/CMakeLists.txt").find("ESPOS_LVGL_DISPLAY_SETUP v1") != std::string::npos,
              "Owned old main startup gating did not upgrade for the selected display");
        put(destination / "main/CMakeLists.txt", "# ESPOS_ASPECT_STARTUP v1\n# application-customized old P4-only display gate\nStartup.cpp StartupPlan.cpp aspect\n");
        const auto before = snapshot(destination);
        std::string problem;
        try { regenerate(fixture.options); } catch (const std::exception& error) { problem = error.what(); }
        check(problem.find("selected LVGL display startup") != std::string::npos && snapshot(destination) == before,
              "An unsupported custom main startup gate was accepted or changed project files");
    }
}

const std::vector<fs::path>& obsolete_build_files()
{
    static const std::vector<fs::path> paths{"platformio.ini", "tools/platformio/ensure_yaml.py", "tools/platformio/fat_image.py",
        "boards/espos-crowpanel-p4.json", "tools/setup_pioarduino.py", "pioarduino.lock.json"};
    return paths;
}

std::uint64_t legacy_fixture_hash(const std::string& data)
{
    std::uint64_t value = 14695981039346656037ull;
    for (const unsigned char byte : data) { value ^= byte; value *= 1099511628211ull; }
    return value;
}

void metadata_value(std::string& document, const std::string& key, const std::string& value)
{
    const auto token = "\"" + key + "\": ";
    const auto offset = document.find(token);
    if (offset == std::string::npos) document.insert(document.rfind('}'), ",\n  " + token + value + "\n");
    else {
        const auto begin = offset + token.size();
        const auto end = document.find_first_of(",\n}", begin);
        document.replace(begin, end - begin, value);
    }
}

std::map<fs::path, std::string> install_legacy_build_files(const fs::path& project, unsigned line_style = 0)
{
    std::map<fs::path, std::string> files;
    const auto fixtures = fs::path(__FILE__).parent_path() / "data/native-idf-legacy";
    for (const auto& path : obsolete_build_files()) {
        const auto lf = get(fixtures / fs::path(path.generic_u8string() + ".fixture"));
        std::string bytes; unsigned line = 0;
        for (const auto c : lf) {
            if (c == '\n' && (line_style == 1 || (line_style == 2 && line++ % 2 == 0))) bytes += '\r';
            bytes += c;
        }
        files.emplace(path, bytes); put(project / path, bytes);
    }
    auto previous_build = get(project / "CMakeLists.txt") +
        "\n# Historical generated environment glue\nif(ESPOS_PLATFORMIO)\n"
        "  include(tools/platformio/ensure_yaml.py)\n  list(APPEND COMPONENTS __pio_env)\nendif()\n";
    files.emplace("CMakeLists.txt", previous_build); put(project / "CMakeLists.txt", previous_build);
    auto document = get(project / "project.json");
    const auto system = document.find("\"build_system\"");
    check(system != std::string::npos, "Native metadata marker missing before installing the legacy fixture");
    const auto begin = document.rfind(',', system); auto end = document.find('\n', system);
    if (document[end - 1] == ',') --end;
    document.erase(begin, end - begin);
    metadata_value(document, "platformio", "true");
    for (const auto& entry : {std::pair<const char*, const char*>{"fat_image_tool_hash", "tools/platformio/fat_image.py"},
            {"pioarduino_hash.tools/setup_pioarduino.py", "tools/setup_pioarduino.py"},
            {"pioarduino_hash.pioarduino.lock.json", "pioarduino.lock.json"},
            {"startup_hash.CMakeLists.txt", "CMakeLists.txt"}})
        metadata_value(document, entry.first, "\"" + std::to_string(legacy_fixture_hash(files.at(entry.second))) + "\"");
    put(project / "project.json", document);
    return files;
}

std::pair<std::string, std::string> install_legacy_ignore_blocks(const fs::path& project)
{
    const std::string prefix = "# Application rules\r\ncustom-cache/\r\nsdkconfig.espos.user\r\n";
    const std::string first = "# PlatformIO build output and per-environment configuration\n.pio/\nsdkconfig.espos\nsdkconfig.espos.old\n";
    const std::string middle = "# PlatformIO build output and per-environment configuration (custom)\n.pio/user-edits/\n";
    const std::string second = "# pioarduino build output and per-environment configuration\r\n.pio/\r\nsdkconfig.espos\r\nsdkconfig.espos.old\r\n";
    const std::string suffix = "# Keep this separately authored rule\n.pio/\n!application.txt\n";
    const auto original = prefix + first + middle + second + suffix;
    put(project / ".gitignore", original);
    return {original, prefix + middle + suffix};
}

void test_native_idf_export()
{
    Fixture fixture;
    const auto before = snapshot(fixture.options.source_root);
    const auto result = generate(fixture.options);
    const auto& project = result.project_directory;
    for (const auto& path : obsolete_build_files()) check(!fs::exists(project / path), "Native export contains an obsolete build backend file");
    check(!fs::exists(project / "tools/platformio") && !fs::exists(project / ".pio"), "Native export contains obsolete backend directories");
    const auto metadata = compact(get(project / "project.json"));
    check(metadata.find("\"build_system\":\"esp-idf\"") != std::string::npos && metadata.find("platformio") == std::string::npos,
          "Native metadata retained a removed backend selector");
    check(result.build_instructions.find("ESP-IDF") != std::string::npos && result.build_instructions.find("pio run") == std::string::npos &&
          get(project / "CMakePresets.json").find("IDF_TARGET") != std::string::npos,
          "Native SDK instructions and explicit target presets are missing");
    for (const auto& root_cmake : {get(project / "CMakeLists.txt"), get(fs::path(ESPOS_SOURCE_DIR) / "CMakeLists.txt")})
        check(root_cmake.find("ESPOS_PLATFORMIO") == std::string::npos && root_cmake.find("__pio_env") == std::string::npos,
              "Native CMake retains framework compatibility glue");
    const auto ignore = install_legacy_ignore_blocks(project);
    const auto updated = regenerate(fixture.options);
    check(get(project / ".gitignore") == ignore.second && get(updated.backup_directory / "files/.gitignore") == ignore.first,
          "Native regeneration failed to remove exact stock ignore blocks with a byte-exact backup while preserving custom rules");
    check(snapshot(fixture.options.source_root) == before, "Native export modified its source baseline");
}

const char* legacy_generic_table =
    "# Name, Type, SubType, Offset, Size, Flags\n"
    "nvs, data, nvs, 0x9000, 0x6000,\nphy_init, data, phy, 0xf000, 0x1000,\n"
    "factory, app, factory, 0x10000, 0x100000,\nngram, data, 0x40, 0x110000, 0x20000, readonly\n";
const char* legacy_generic_defaults =
    "CONFIG_IDF_TARGET=\"esp32s3\"\nCONFIG_ESPTOOLPY_FLASHSIZE_2MB=y\nCONFIG_PARTITION_TABLE_CUSTOM=y\n"
    "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.ngram.csv\"\nCONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_160=y\n"
    "CONFIG_COMPILER_OPTIMIZATION_PERF=y\n";

void install_current_generic_flash_template(Fixture& fixture)
{
    for (const auto* relative : {"partitions.ngram.csv", "sdkconfig.ngram.defaults"})
        put(fixture.options.source_root / relative, get(fs::path(ESPOS_SOURCE_DIR) / relative));
}

void test_full_generic_flash_defaults()
{
    for (const auto& processor : supported_targets()) {
        if (processor.board == Board::CrowPanelP4) continue;
        Fixture fixture;
        fixture.options.board = processor.board;
        fixture.options.profile = Profile::Full;
        install_current_generic_flash_template(fixture);
        const auto project = generate(fixture.options).project_directory;
        check(get(project / "sdkconfig.project.defaults").find("CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y") != std::string::npos,
              "Generic Full target does not select 4 MiB flash");
        const auto table = get(project / "partitions.ngram.csv");
        check(table.find("factory, app, factory, 0x10000, 0x300000,") != std::string::npos &&
              table.find("ngram, data, 0x40, 0x310000, 0x20000, readonly") != std::string::npos,
              "Generic Full layout does not reserve 3 MiB app and 128 KiB n-gram partitions");
        check(get(project / "project.json").find("flash_layout_hash.partitions.ngram.csv") != std::string::npos &&
              get(project / "README.md").find("at least 4 MiB") != std::string::npos,
              "Generic flash layout ownership or hardware requirements are missing");
    }
    Fixture minimal;
    minimal.options.board = Board::GenericS3;
    const auto minimal_project = generate(minimal.options).project_directory;
    check(get(minimal_project / "sdkconfig.project.defaults").find("FLASHSIZE_4MB") == std::string::npos &&
          get(minimal_project / "sdkconfig.project.defaults").find("PARTITION_TABLE_CUSTOM") == std::string::npos,
          "Minimal profile flash defaults changed");
    Fixture p4;
    p4.options.profile = Profile::Full;
    const auto p4_project = generate(p4.options).project_directory;
    check(get(p4_project / "sdkconfig.project.defaults").find("CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y") != std::string::npos &&
          get(p4_project / "partitions.crowpanel.csv") == get(p4.options.source_root / "partitions.crowpanel.csv"),
          "P4 board flash preset changed");
    Fixture advance7;
    lvgl_display_fixture(advance7);
    select_advance7_display(advance7.options);
    const auto advance_project = generate(advance7.options).project_directory;
    check(get(advance_project / "sdkconfig.crowpanel-advance7.defaults").find("CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y") != std::string::npos &&
          get(advance_project / "sdkconfig.project.defaults").find("FLASHSIZE_4MB") == std::string::npos &&
          get(advance_project / "partitions.crowpanel-advance7.csv") == get(advance7.options.source_root / "partitions.crowpanel-advance7.csv"),
          "CrowPanel Advance7 flash preset changed");
    Fixture fat;
    fat.options.board = Board::GenericS3; fat.options.profile = Profile::Full;
    fat.options.fat_filesystem = true; fat.options.fat_backend = FatStorage::InternalFlash;
    install_current_generic_flash_template(fat);
    const auto fat_project = generate(fat.options).project_directory;
    check(get(fat_project / "partitions.fat.csv").find("storage,data,fat,0x330000,0x80000") != std::string::npos &&
          get(fat_project / "sdkconfig.project.defaults").find("CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y") != std::string::npos,
          "New Full FAT layout and selected flash capacity disagree");
}

void test_full_generic_flash_legacy_migration()
{
    for (const bool crlf : {false, true}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3; fixture.options.profile = Profile::Full;
        const auto old_table = crlf ? std::regex_replace(std::string(legacy_generic_table), std::regex("\n"), "\r\n") : std::string(legacy_generic_table);
        const auto old_defaults = crlf ? std::regex_replace(std::string(legacy_generic_defaults), std::regex("\n"), "\r\n") : std::string(legacy_generic_defaults);
        put(fixture.options.source_root / "partitions.ngram.csv", old_table);
        put(fixture.options.source_root / "sdkconfig.ngram.defaults", old_defaults);
        const auto project = generate(fixture.options).project_directory;
        put(project / "project.json", std::regex_replace(get(project / "project.json"),
            std::regex(R"FLASH(,\s*"flash_layout_hash\.[^"]+"\s*:\s*"[^"]*")FLASH"), ""));
        const std::string cached = "CONFIG_ESPTOOLPY_FLASHSIZE_2MB=y\nCONFIG_PARTITION_TABLE_CUSTOM=y\n"
            "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.ngram.csv\"\nCONFIG_APPLICATION_SETTING=y\n";
        put(project / "sdkconfig", cached);
        put(project / "build/cache.bin", "old build cache\n");
        put(project / ".creator/qemu/live.bin", "running emulator image\n");
        put(project / "main/application.cpp", "// application code\n");
        install_current_generic_flash_template(fixture);
        const auto result = regenerate(fixture.options);
        check(get(project / "partitions.ngram.csv") == get(fixture.options.source_root / "partitions.ngram.csv") &&
              get(project / "sdkconfig.ngram.defaults") == get(fixture.options.source_root / "sdkconfig.ngram.defaults") &&
              get(project / "sdkconfig.project.defaults").find("CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y") != std::string::npos,
              "Pristine legacy generic flash layout did not upgrade");
        check(get(result.backup_directory / "files/partitions.ngram.csv") == old_table &&
              get(result.backup_directory / "files/sdkconfig.ngram.defaults") == old_defaults &&
              get(result.backup_directory / "build-state/sdkconfig") == cached && !fs::exists(project / "sdkconfig") &&
              get(result.backup_directory / "build-state/build/cache.bin") == "old build cache\n",
              "Flash migration did not preserve old bytes or invalidate the active 2 MiB SDK cache");
        check(get(project / ".creator/qemu/live.bin") == "running emulator image\n" &&
              get(project / "main/application.cpp") == "// application code\n",
              "Flash migration changed emulator state or application code");
        const auto customized_defaults = get(project / "sdkconfig.ngram.defaults") + "# local tuning\n";
        put(project / "sdkconfig.ngram.defaults", customized_defaults);
        const auto revised_table = get(fixture.options.source_root / "partitions.ngram.csv") + "# updated generated template\n";
        put(fixture.options.source_root / "partitions.ngram.csv", revised_table);
        const auto revised = regenerate(fixture.options);
        check(get(project / "partitions.ngram.csv") == revised_table &&
              fs::is_regular_file(revised.backup_directory / "files/partitions.ngram.csv") &&
              get(project / "sdkconfig.ngram.defaults") == customized_defaults,
              "Owned flash layout did not upgrade or custom optional defaults were overwritten");
    }
}

void test_full_generic_flash_custom_and_rollback_safety()
{
    for (unsigned kind = 0; kind < 4; ++kind) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3; fixture.options.profile = Profile::Full;
        if (kind == 2) { fixture.options.fat_filesystem = true; fixture.options.fat_backend = FatStorage::InternalFlash; }
        put(fixture.options.source_root / "partitions.ngram.csv", legacy_generic_table);
        const auto project = generate(fixture.options).project_directory;
        if (kind == 0) put(project / "partitions.ngram.csv", std::string(legacy_generic_table) + "# custom partitions\n");
        if (kind == 1) put(project / "sdkconfig", "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"application.csv\"\n");
        put(project / "build/cache.bin", "preserve old cache\n");
        install_current_generic_flash_template(fixture);
        const auto before = tree_snapshot(project);
        bool injected = false;
        if (kind == 3) {
            fails([&] { regenerate(fixture.options, [&](const Progress& progress) {
                if (progress.status == "Updating partitions.ngram.csv") { injected = true; throw std::runtime_error("Injected flash migration failure"); }
            }); });
            check(injected, "Flash migration rollback was not exercised");
        } else {
            check(!validate_regeneration(fixture.options).empty(), "Unsafe custom or existing FAT layout migration was accepted");
            fails([&] { regenerate(fixture.options); });
        }
        check(tree_snapshot(project) == before, "Rejected/interrupted flash migration changed project files or cache");
    }
}

void test_native_idf_legacy_migration()
{
    for (unsigned style = 0; style < 3; ++style) {
        Fixture fixture;
        const auto project = generate(fixture.options).project_directory;
        const auto originals = install_legacy_build_files(project, style);
        const auto ignore = install_legacy_ignore_blocks(project);
        put(project / ".pio/build/espos/generated/cache.h", "old generated cache\n");
        put(project / ".pio/libdeps/user/edited.cpp", "// retain edited cached library in the backup\n");
        put(project / "main/application.cpp", "// application source\n");
        put(project / ".creator/qemu/build-native/flash.bin", "live QEMU image\n");
        const auto qemu = tree_snapshot(project / ".creator/qemu");
        const auto yaml_before = get(project / "espos.yaml");
#ifdef _WIN32
        NoDeleteShareHandle cache(project / ".pio/build/espos/generated", true);
        NoDeleteShareHandle image(project / ".creator/qemu/build-native/flash.bin", false);
#endif
        const auto result = regenerate(fixture.options);
        check(get(project / ".gitignore") == ignore.second && get(result.backup_directory / "files/.gitignore") == ignore.first,
              "Legacy migration changed custom ignore bytes or failed to back up the original stock ignore blocks");
        for (const auto& item : originals) {
            check(get(result.backup_directory / "files" / item.first) == item.second, "Native migration did not retain exact old integration bytes");
            if (item.first != "CMakeLists.txt") check(!fs::exists(project / item.first), "Obsolete build integration remains active after migration");
        }
        check(get(result.backup_directory / "build-state/.pio/libdeps/user/edited.cpp") == "// retain edited cached library in the backup\n" &&
              get(result.backup_directory / "build-state/.pio/build/espos/generated/cache.h") == "old generated cache\n",
              "Native migration lost the old cache or edited dependency contents");
        if (fs::exists(project / ".pio")) for (const auto& entry : fs::recursive_directory_iterator(project / ".pio"))
            check(entry.is_directory(), "Only a held-open empty cache scaffold may remain after migration");
        check(get(project / "main/application.cpp") == "// application source\n" && tree_snapshot(project / ".creator/qemu") == qemu &&
              generated_yaml_fields(get(project / "espos.yaml")) == generated_yaml_fields(yaml_before),
              "Native migration changed application data, QEMU state or selected firmware settings");
        check(compact(get(project / "project.json")).find("\"build_system\":\"esp-idf\"") != std::string::npos,
              "Native migration did not commit native project metadata");
#ifdef _WIN32
        cache.check_usable(); image.check_usable();
#endif
    }
}

void test_native_idf_custom_integration_rejection()
{
    auto paths = obsolete_build_files(); paths.push_back("CMakeLists.txt"); paths.push_back("tools/platformio/user_hook.py");
    for (const auto& path : paths) {
        Fixture fixture;
        const auto project = generate(fixture.options).project_directory;
        install_legacy_build_files(project);
        put(project / path, (fs::is_regular_file(project / path) ? get(project / path) : std::string{}) + "\n# custom build integration\n");
        const auto before = tree_snapshot(project);
        std::string problem;
        try { regenerate(fixture.options); } catch (const std::exception& error) { problem = error.what(); }
        check(problem.find("obsolete") != std::string::npos && tree_snapshot(project) == before,
              "Custom obsolete integration was deleted or project files changed before review");
    }
}

void test_native_idf_migration_rollback()
{
    for (const bool cancel_operation : {false, true}) {
        Fixture fixture;
        const auto project = generate(fixture.options).project_directory;
        install_legacy_build_files(project);
        put(project / ".pio/build/espos/cache.bin", "old cache\n");
        install_legacy_ignore_blocks(project);
        fs::create_directories(project / ".pio/libdeps/empty/nested");
        const auto before = tree_snapshot(project);
        bool injected = false; std::atomic_bool cancel{false};
        fails([&] { regenerate(fixture.options, [&](const Progress& progress) {
            if (progress.status == "Updating platformio.ini") {
                injected = true;
                if (cancel_operation) cancel = true;
                else throw std::runtime_error("Injected native migration failure");
            }
        }, &cancel); });
        check(injected && tree_snapshot(project) == before, "Interrupted native migration did not restore all old files and directory structure");
    }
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

void test_regeneration_native_target_and_build_state()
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
    const auto updated = regenerate(options);
    check(get(destination / "CMakePresets.json").find("esp32s3") != std::string::npos, "Regenerated native target is stale");
    check(!fs::exists(destination / "platformio.ini") && get(destination / "CMakeLists.txt").find("ESPOS_PLATFORMIO") == std::string::npos,
          "Native regeneration restored removed backend files or CMake glue");
    for (const auto* stale : {"build", ".pio", "sdkconfig", "sdkconfig.old", "sdkconfig.espos", "sdkconfig.espos.old", "dependencies.lock"})
        check(!fs::exists(destination / stale), "Regeneration left incompatible saved build state active");
    check(backup_contains(updated.backup_directory, "CMakeCache.txt", "old target cache\n"), "Native build cache was not retained in the backup");
    check(backup_contains(updated.backup_directory, "firmware.bin", "old firmware\n"), "PlatformIO firmware was not retained in the backup");
    check(backup_contains(updated.backup_directory, "sdkconfig", "CONFIG_IDF_TARGET=esp32p4\n"), "Saved SDK configuration was not retained in the backup");
    check(get(updated.backup_directory / "build-state/.pio/libdeps/espos/user-library.txt") == "keep library cache\n", "Regeneration lost edited old dependency-cache contents");
    const auto prior_backup = updated.backup_directory;
    options.profile = Profile::Minimal;
    const auto native = regenerate(options);
    check(native.backup_directory != prior_backup && fs::is_directory(prior_backup), "Repeated regeneration overwrote an earlier backup");
    check(!fs::exists(destination / "platformio.ini"), "Native regeneration left a removed backend entry point active");
    check(get(destination / "CMakeLists.txt").find("if(ESPOS_PLATFORMIO)") == std::string::npos,
          "Native regeneration left an obsolete dependency bootstrap active");
    check(compact(get(destination / "project.json")).find("\"build_system\":\"esp-idf\"") != std::string::npos,
          "Native regeneration did not update metadata");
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

fs::path prepare_open_ide_cache_project(Fixture& fixture, std::map<fs::path, std::string>& cache_files)
{
    auto& options = fixture.options;
    options.output_parent = fixture.root / "open-ide-output";
    fs::create_directory(options.output_parent);
    options.profile = Profile::Full;
    const auto destination = espos::creator::generate(options).project_directory;
    install_legacy_build_files(destination);
    for (const auto* base : {"build", ".pio/build/espos"}) {
        const fs::path root = base;
        cache_files[root / "CMakeCache.txt"] = "old target's CMake cache\n";
        cache_files[root / "build.ninja"] = "old target's Ninja rules\n";
        cache_files[root / "generated/config.h"] = "#define OLD_TARGET 1\n";
        cache_files[root / "generated/a-unlocked/chunk.o"] = std::string("\0first object", 13);
        cache_files[root / "generated/b-unlocked/chunk.o"] = "second old object\n";
        cache_files[root / "unlocked-subtree/nested/library.a"] = "old library cache\n";
        fs::create_directories(destination / root / "generated/empty/deep");
        fs::create_directories(destination / root / "unlocked-empty/deep");
    }
    for (const auto* name : {"sdkconfig", "sdkconfig.old", "sdkconfig.espos", "sdkconfig.espos.old", "dependencies.lock"})
        cache_files[name] = std::string("old saved state: ") + name + "\n";
    cache_files["managed_components/old-component/source.c"] = "// old managed component\n";
    cache_files[".pio/libdeps/espos/user-library.txt"] = "independent library cache\n";
#ifdef _WIN32
    // The source remains usable without a long-path manifest, while the
    // mirrored build-state backup necessarily exceeds MAX_PATH.
    const auto deep = fs::path(".pio/build/espos/generated") / std::string(70, 'd') / "deep-cache.bin";
    check((destination / deep).wstring().size() < MAX_PATH, "Active long-backup fixture path is unexpectedly long");
    cache_files[deep] = std::string("deep\0cache", 10);
#endif
    for (const auto& item : cache_files) put(destination / item.first, item.second);
    put(destination / "main/local_application.cpp", "// user's application stays open in the IDE\n");
    put(destination / ".pio/libdeps/espos/user-library.txt", "independent library cache\n");
    put(destination / ".creator/qemu/build-native/running-image.bin", "do not disturb the live QEMU session\n");
    return destination;
}

void change_open_ide_project_settings(Options& options)
{
    options.board = Board::GenericS3;
    options.profile = Profile::Minimal;
}

void test_regeneration_keeps_open_ide_directory_handles()
{
#ifdef _WIN32
    for (const auto* held_relative : {"build/generated", ".pio/build/espos/generated"}) {
        Fixture fixture;
        std::map<fs::path, std::string> cache_files;
        const auto destination = prepare_open_ide_cache_project(fixture, cache_files);
        const auto old_presets = get(destination / "CMakePresets.json");
        const auto old_ini = get(destination / "platformio.ini");
        const auto live_qemu = tree_snapshot(destination / ".creator/qemu");
        NoDeleteShareHandle qemu_image(destination / ".creator/qemu/build-native/running-image.bin", false);
        NoDeleteShareHandle handle(destination / held_relative, true);
        check_open_handle_blocks_parent_rename(destination / (held_relative[0] == '.' ? ".pio/build" : "build"));
        change_open_ide_project_settings(fixture.options);
        const auto result = regenerate(fixture.options);
        handle.check_usable();
        qemu_image.check_usable();
        check(fs::is_directory(destination / held_relative), "The open IDE directory was removed");
        bool long_backup_checked = false;
        for (const auto& item : cache_files) {
            check(!fs::exists(destination / item.first), "An invalidated old cache file remains active after regeneration");
            const auto saved = result.backup_directory / "build-state" / item.first;
            auto readable = fs::absolute(saved).wstring();
            std::replace(readable.begin(), readable.end(), L'/', L'\\');
            if (readable.size() >= MAX_PATH) {
                long_backup_checked = true;
                readable = readable.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + readable.substr(2) : L"\\\\?\\" + readable;
            }
            check(get(fs::path(readable)) == item.second, "The cache backup lost a file or changed its exact bytes");
        }
        check(long_backup_checked, "The real open-directory fixture did not exercise a backup path longer than MAX_PATH");
        for (const auto* root : {"build", ".pio/build"}) if (fs::exists(destination / root))
            for (const auto& entry : fs::recursive_directory_iterator(destination / root))
                check(entry.is_directory(), "An invalidated cache retained active files instead of an empty directory scaffold");
        check(get(result.backup_directory / "files/CMakePresets.json") == old_presets &&
              get(result.backup_directory / "files/platformio.ini") == old_ini,
              "Updating settings with the IDE open did not back up the generated build configuration");
        check(get(destination / "CMakePresets.json").find("esp32s3") != std::string::npos &&
              get(destination / "espos.yaml").find("profile: minimal") != std::string::npos &&
              !fs::exists(destination / "platformio.ini"),
              "Regeneration with an open IDE directory did not apply the new board, profile and backend");
        check(get(destination / "main/local_application.cpp") == "// user's application stays open in the IDE\n" &&
              get(result.backup_directory / "build-state/.pio/libdeps/espos/user-library.txt") == "independent library cache\n" &&
              get(destination / ".creator/qemu/build-native/running-image.bin") == "do not disturb the live QEMU session\n" &&
              tree_snapshot(destination / ".creator/qemu") == live_qemu,
              "Regeneration disturbed application files, unrelated library caches or the isolated QEMU session");
    }
#else
    std::cout << "SKIP Windows no-delete-share directory handle fixtures on this host\n";
#endif
}

void test_regeneration_partial_cache_backup_rolls_back()
{
#ifdef _WIN32
    for (const bool cancel_operation : {false, true}) {
        Fixture fixture;
        std::map<fs::path, std::string> cache_files;
        const auto destination = prepare_open_ide_cache_project(fixture, cache_files);
        NoDeleteShareHandle handle(destination / ".pio/build/espos/generated", true);
        check_open_handle_blocks_parent_rename(destination / ".pio/build");
        const auto before = tree_snapshot(destination);
        change_open_ide_project_settings(fixture.options);
        std::atomic_bool cancel{false};
        bool injected = false;
        std::string problem;
        try {
            regenerate(fixture.options, [&](const Progress& progress) {
                if (injected || progress.status.rfind("Backing up ", 0) != 0) return;
                unsigned moved = 0;
                for (const auto& item : cache_files)
                    if (item.first.generic_u8string().rfind(".pio/build/", 0) == 0 && !fs::exists(destination / item.first)) ++moved;
                if (moved < 2) return;
                injected = true;
                if (cancel_operation) cancel = true;
                else throw std::runtime_error("Injected partial cache-backup callback failure");
            }, &cancel);
        } catch (const std::exception& error) { problem = error.what(); }
        check(injected && !problem.empty(), "The rollback fixture did not interrupt a partially backed-up locked cache");
        if (!cancel_operation) check(problem.find("Injected partial cache-backup") != std::string::npos,
                                    "The callback-failure fixture stopped for an unrelated reason");
        handle.check_usable();
        check(tree_snapshot(destination) == before,
              "Cancelling or failing a partial cache backup did not restore exact bytes and empty directory structure");
    }
#endif
}

void test_regeneration_refuses_locked_cache_file_without_mutation()
{
#ifdef _WIN32
    Fixture fixture;
    std::map<fs::path, std::string> cache_files;
    const auto destination = prepare_open_ide_cache_project(fixture, cache_files);
    const auto locked_file = destination / ".pio/build/espos/generated/z-held-cache.bin";
    put(locked_file, "this regular file must not remain active as stale build state\n");
    NoDeleteShareHandle handle(locked_file, false);
    check_open_handle_blocks_parent_rename(destination / ".pio/build");
    const auto before = tree_snapshot(destination);
    change_open_ide_project_settings(fixture.options);
    bool earlier_native_backup = false, project_files_started = false;
    std::string problem;
    try {
        regenerate(fixture.options, [&](const Progress& progress) {
            if (!fs::exists(destination / "build/CMakeCache.txt")) earlier_native_backup = true;
            if (progress.status.rfind("Updating ", 0) == 0) project_files_started = true;
        });
    } catch (const std::exception& error) { problem = error.what(); }
    check(!problem.empty() && earlier_native_backup && !project_files_started,
          "A locked regular cache file must stop regeneration and restore prior cache moves before settings change");
    handle.check_usable();
    check(tree_snapshot(destination) == before, "A locked cache file left a partial backup or changed project settings");
#endif
}

void test_regeneration_preserves_concurrent_new_cache_file()
{
#ifdef _WIN32
    for (const bool during_apply : {false, true}) {
        Fixture fixture;
        std::map<fs::path, std::string> cache_files;
        const auto destination = prepare_open_ide_cache_project(fixture, cache_files);
        NoDeleteShareHandle handle(destination / ".pio/build/espos/generated", true);
        check_open_handle_blocks_parent_rename(destination / ".pio/build");
        auto expected = tree_snapshot(destination);
        change_open_ide_project_settings(fixture.options);
        const fs::path concurrent = ".pio/build/espos/generated/concurrent-new.txt";
        const std::string concurrent_bytes = "new file written by another process during regeneration\n";
        bool injected = false, project_files_started = false, metadata_committed = false;
        std::string problem;
        try {
            regenerate(fixture.options, [&](const Progress& progress) {
                const bool updating = progress.status.rfind("Updating ", 0) == 0;
                project_files_started = project_files_started || updating;
                metadata_committed = metadata_committed || progress.status == "Updating project.json";
                const bool ready = during_apply ? updating :
                    progress.status.rfind("Backing up ", 0) == 0 &&
                    !fs::exists(destination / ".pio/build/espos/generated/a-unlocked/chunk.o");
                if (!injected && ready) {
                    put(destination / concurrent, concurrent_bytes);
                    injected = true;
                }
            });
        } catch (const std::exception& error) { problem = error.what(); }
        check(injected && !problem.empty() && project_files_started == during_apply && !metadata_committed,
              "A concurrent new cache file must stop regeneration before committing its new metadata");
        expected.emplace(concurrent, "file:" + concurrent_bytes);
        handle.check_usable();
        check(tree_snapshot(destination) == expected,
              "Concurrent cache-file detection lost the new file or failed to restore original cache entries and settings");
    }
#endif
}

void test_regeneration_rejects_nested_cache_reparse_points()
{
#ifdef _WIN32
    for (const auto* base : {"build/generated", ".pio/build/espos/generated"}) {
        Fixture fixture;
        std::map<fs::path, std::string> cache_files;
        const auto destination = prepare_open_ide_cache_project(fixture, cache_files);
        const auto outside = fixture.root / "outside-the-project";
        put(outside / "keep.txt", "outside data must not be followed, moved or overwritten\n");
        CacheDirectoryLink link(destination / base / "unrecognized-cache-link", outside);
        NoDeleteShareHandle handle(destination / base, true);
        check_open_handle_blocks_parent_rename(destination / (base[0] == '.' ? ".pio/build" : "build"));
        const auto outside_before = tree_snapshot(outside);
        const auto project_before = tree_snapshot(destination);
        change_open_ide_project_settings(fixture.options);
        fails([&] { regenerate(fixture.options); });
        handle.check_usable();
        check(tree_snapshot(destination) == project_before && tree_snapshot(outside) == outside_before,
              "Rejecting a cache junction or symlink changed project data or followed its outside target");
    }
#else
    std::cout << "SKIP Windows locked-cache reparse traversal fixtures on this host\n";
#endif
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

void test_esphome_api_selection_and_safe_upgrades()
{
    Fixture fixture;
    auto& options = fixture.options;
    options.grasp = false;
    for (const auto* name : {"CMakeLists.txt", "include/ESPHomeAPI.h", "src/Server.cpp", "src/Proto.h",
            "src/NoiseChannel.h", "src/NoiseChannel.cpp", "src/Noise.cmake", "src/NoiseRandom.cpp",
            "third_party/noise-c/LICENSE", "third_party/noise-c/include/noise/protocol.h",
            "third_party/noise-c/src/protocol/handshakestate.c", "protocol/api.proto",
            "protocol/api_options.proto", "protocol/LICENSE.esphome", "UPSTREAM.json", "LICENSE.md"})
        put(options.source_root / "components/esphome_api" / name, "// ESPHome API v1\n");
    put(options.source_root / "components/esphome_api/tests/native/private.txt", "test workspace\n");
    put(options.source_root / "docs/esphome-api.md", "# API guide v1\n");
    put(options.source_root / "examples/esphome_api/README.md", "# ESPHome API examples\n");
    put(options.source_root / "tools/python/espos_config.py", "# ESPOS_ESPHOME_API_LIBRARY v1\n");
    const auto destination = generate(options).project_directory;
    check(get(destination / "espos.yaml").find("esphome_api: false") != std::string::npos,
          "ESPHome API must be opt-in");
    options.esphome_api = true;
    put(destination / "main/minimal.cpp", "// private application\n");
    regenerate(options);
    auto configuration = get(destination / "espos.yaml");
    check(configuration.find("esphome_api: true") != std::string::npos &&
          configuration.find("grasp: true") != std::string::npos &&
          configuration.find("wifi:\n  enabled: false") != std::string::npos,
          "ESPHome selection must add Grasp without starting Wi-Fi");
    check(compact(get(destination / "project.json")).find("\"esphome_api\":true") != std::string::npos,
          "ESPHome selection metadata missing");
    check(fs::is_regular_file(destination / "components/esphome_api/protocol/api.proto") &&
          fs::is_regular_file(destination / "components/esphome_api/src/NoiseChannel.cpp") &&
          fs::is_regular_file(destination / "docs/esphome-api.md"), "ESPHome sources/protocol/docs missing from export");
    check(!fs::exists(destination / "components/esphome_api/tests"), "ESPHome test workspace leaked into export");
    check(get(destination / "main/minimal.cpp") == "// private application\n", "ESPHome selection changed application code");
    put(options.source_root / "components/esphome_api/src/Server.cpp", "// ESPHome API v2\n");
    put(options.source_root / "docs/esphome-api.md", "# API guide v2\n");
    const auto updated = regenerate(options);
    check(get(destination / "components/esphome_api/src/Server.cpp") == "// ESPHome API v2\n" &&
          backup_contains(updated.backup_directory, "Server.cpp", "// ESPHome API v1\n"),
          "Owned ESPHome library upgrades need exact backups");
    check(get(destination / "docs/esphome-api.md") == "# API guide v2\n" &&
          backup_contains(updated.backup_directory, "esphome-api.md", "# API guide v1\n"),
          "Owned ESPHome guide upgrade or exact backup missing");
    put(destination / "docs/esphome-api.md", "# Private deployment notes\n");
    put(options.source_root / "docs/esphome-api.md", "# API guide v3\n");
    regenerate(options);
    check(get(destination / "docs/esphome-api.md") == "# Private deployment notes\n",
          "Custom ESPHome guide was overwritten");
    put(destination / "components/esphome_api/src/Server.cpp", "// private protocol extension\n");
    const auto original = snapshot(destination);
    fails([&] { regenerate(options); });
    check(snapshot(destination) == original, "Customized ESPHome source rejection changed the project");
    put(destination / "components/esphome_api/src/Server.cpp", "// ESPHome API v2\n");
    options.esphome_api = false;
    regenerate(options);
    configuration = get(destination / "espos.yaml");
    check(configuration.find("esphome_api: false") != std::string::npos &&
          configuration.find("grasp: false") != std::string::npos, "Deselection retained an unneeded ESPHome allocator dependency");
    options.esphome_api = true;
    fs::remove(options.source_root / "components/esphome_api/src/NoiseChannel.cpp");
    check(validate_regeneration(options).find("NoiseChannel.cpp") != std::string::npos,
          "Incomplete ESPHome crypto source must be rejected before regeneration");
}

void discovery_fixture(Fixture& fixture)
{
    fixture.options.ddns_auto_start = fixture.options.upnp_auto_start = false;
    for (const auto* family : {"ddns", "upnp"}) {
        const auto component = fixture.options.source_root / "components" / family;
        for (const auto* path : {"CMakeLists.txt", "README.md", "LICENSE.md"}) put(component / path, "// bounded protocol v1\n");
        put(component / "tests/native/private.cpp", "// Test workspace must not be exported\n");
        put(fixture.options.source_root / "docs" / (std::string(family) + ".md"), "# Protocol guide v1\n");
        put(fixture.options.source_root / "examples" / family / "main.cpp", "// Caller starts after IP\n");
    }
    for (const auto* path : {"include/ddns/Ddns.h", "src/Codec.cpp", "src/Client.cpp", "src/SocketTransport.cpp", "src/Runtime.cpp"})
        put(fixture.options.source_root / "components/ddns" / path, "// DDNS v1\n");
    for (const auto* path : {"include/Upnp.h", "include/upnp/Upnp.h", "include/upnp/UdpSocket.h", "include/upnp/DescriptionServer.h",
            "src/Upnp.cpp", "src/UdpSocket.cpp", "src/DescriptionServer.cpp"})
        put(fixture.options.source_root / "components/upnp" / path, "// UPnP v1\n");
    const auto parser = fixture.options.source_root / "tools/python/espos_config.py";
    put(parser, get(parser) + "\n# ESPOS_DDNS_LIBRARY v1\n# ESPOS_UPNP_LIBRARY v1\n");
}

void test_discovery_libraries_generation_and_safe_upgrades()
{
    for (const auto profile : {Profile::Minimal, Profile::Full}) for (unsigned flags = 0; flags < 4; ++flags) {
        Fixture fixture;discovery_fixture(fixture);
        fixture.options.profile = profile;fixture.options.wifi = false;fixture.options.grasp = false;
        fixture.options.ddns = (flags & 1) != 0;fixture.options.upnp = (flags & 2) != 0;
        const auto destination = generate(fixture.options).project_directory;
        const auto settings = get(destination / "espos.yaml"), metadata = get(destination / "project.json");
        check(settings.find("wifi:\n  enabled: false") != std::string::npos &&
              settings.find(std::string("grasp: ") + (fixture.options.upnp ? "true" : "false")) != std::string::npos,
              "Discovery libraries changed Wi-Fi or did not resolve the UPnP allocator dependency");
        for (const auto* family : {"ddns", "upnp"}) {
            const bool selected = std::string(family) == "ddns" ? fixture.options.ddns : fixture.options.upnp;
            check(settings.find(std::string(family) + ": " + (selected ? "true" : "false")) != std::string::npos,
                  "Discovery library selection was not saved in YAML");
            check(fs::is_regular_file(destination / "components" / family / "CMakeLists.txt") == selected &&
                  fs::is_regular_file(destination / "docs" / (std::string(family) + ".md")) == selected &&
                  fs::is_regular_file(destination / "examples" / family / "main.cpp") == selected,
                  "Discovery selection did not control code, guide and example export");
            check(!fs::exists(destination / "components" / family / "tests"), "A discovery component's test/build workspace leaked into export");
            check((metadata.find(std::string(family) + "_hash.components/") != std::string::npos) == selected,
                  "Discovery component ownership did not follow its selection");
        }
    }
    for (const auto* family : {"ddns", "upnp"}) {
        Fixture fixture;discovery_fixture(fixture);
        bool Options::* selected = std::string(family) == "ddns" ? &Options::ddns : &Options::upnp;
        fixture.options.*selected = true;
        const fs::path code = fs::path("components") / family / "src" / (std::string(family) == "ddns" ? "Client.cpp" : "Upnp.cpp");
        const fs::path header = fs::path("components") / family / "include" / (std::string(family) == "ddns" ? "ddns/Ddns.h" : "Upnp.h");
        const fs::path guide = fs::path("docs") / (std::string(family) + ".md");
        const auto destination = generate(fixture.options).project_directory;
        const auto original_code = get(destination / code);
        put(destination / "main/application.cpp", "// Keep application\n");
        put(destination / "components/GeneratedUI/project.pb", "Keep UI/model\n");
        put(destination / ".creator/qemu/flash.bin", "Keep running emulator\n");
        put(fixture.options.source_root / code, "// Protocol v2\n");
        const auto upgraded = regenerate(fixture.options);
        check(get(destination / code) == "// Protocol v2\n" && get(upgraded.backup_directory / "files" / code) == original_code,
              "Owned discovery source was not upgraded with an exact backup");
        put(destination / guide, "# Application notes\n");
        put(fixture.options.source_root / guide, "# Protocol guide v2\n");
        regenerate(fixture.options);
        check(get(destination / guide) == "# Application notes\n", "Discovery upgrade overwrote local documentation");
        put(destination / code, "// Private protocol replacement\n");
        const auto before = snapshot(destination);
        fails([&] {regenerate(fixture.options);});
        check(snapshot(destination) == before, "Rejecting custom discovery source changed the project");
        fixture.options.*selected = false;
        const auto retired = regenerate(fixture.options);
        check(!fs::exists(destination / header) && fs::is_regular_file(retired.backup_directory / "files" / header),
              "Deselecting discovery did not retire and back up owned source");
        check(get(destination / code) == "// Private protocol replacement\n" && get(destination / guide) == "# Application notes\n",
              "Deselecting discovery removed a custom replacement or notes");
        check(get(destination / "project.json").find(std::string(family) + "_hash.") == std::string::npos,
              "Deselected discovery retained managed source ownership");
        fixture.options.*selected = true;
        const auto disabled = snapshot(destination);
        fails([&] {regenerate(fixture.options);});
        check(snapshot(destination) == disabled, "Re-enabling discovery overwrote its private replacement");
        fs::remove(destination / code);regenerate(fixture.options);
        check(get(destination / code) == "// Protocol v2\n", "Re-enabling discovery did not restore its selected library");
        check(get(destination / "main/application.cpp") == "// Keep application\n" &&
              get(destination / "components/GeneratedUI/project.pb") == "Keep UI/model\n" &&
              get(destination / ".creator/qemu/flash.bin") == "Keep running emulator\n",
              "Discovery changes modified application, authored assets or QEMU state");
        fs::remove(fixture.options.source_root / header);
        check(validate_regeneration(fixture.options).find(header.generic_string()) != std::string::npos,
              "Incomplete discovery source passed generation preflight");
    }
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

void test_fat_p4_defaults()
{
    Fixture fixture;
    fixture.options.output_parent = fixture.root / "native-output";
    fs::create_directory(fixture.options.output_parent);
    fixture.options.fat_filesystem = true;
    fixture.options.fat_backend = FatStorage::InternalFlash;
    fixture.options.profile = Profile::Full;
    fixture.options.lvgl = true;
    put(fixture.options.source_root / "partitions.crowpanel.csv", "nvs,data,nvs,0x9000,24K\nphy_init,data,phy,0xf000,4K\nfactory,app,factory,0x10000,2M\nngram,data,0x40,0x210000,128K,readonly\n");
    put(fixture.options.source_root / "sdkconfig.crowpanel.defaults", "CONFIG_SPIRAM=y\nCONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.crowpanel.csv\"\n");
    const auto destination = generate(fixture.options).project_directory;
    const auto defaults = get(destination / "sdkconfig.project.defaults");
    check(defaults.find("CONFIG_SPIRAM=y") != std::string::npos && defaults.find("partitions.fat.csv") != std::string::npos &&
          defaults.find("partitions.crowpanel.csv") == std::string::npos, "P4 FAT defaults lost PSRAM or retained the wrong partition map");
    check(get(destination / "CMakePresets.json").find("sdkconfig.project.defaults") != std::string::npos,
          "Native FAT build did not select its combined board and storage defaults");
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
    for (unsigned style = 0; style < 3; ++style) {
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
        if (style == 1) legacy = std::regex_replace(legacy, std::regex("\n"), "\r\n");
        else if (style == 2) {
            legacy = get(fs::path(__FILE__).parent_path() /
                "data/startup-pre-shared-keyboard/components/Drivers/CMakeLists.txt");
            check(legacy.find("\r\n") != std::string::npos &&
                  std::count(legacy.begin(), legacy.end(), '\n') > std::count(legacy.begin(), legacy.end(), '\r'),
                  "Reported peripheral build fixture must retain its mixed line endings");
        }
        put(destination / cmake, legacy);
        put(destination / "project.json", std::regex_replace(get(destination / "project.json"),
            std::regex(R"PERIPHERAL(,\s*"peripheral_hash\.[^"]+"\s*:\s*"[^"]*")PERIPHERAL"), ""));
        if (style == 2) {
            put(destination / cmake, legacy +
                "\ntarget_compile_definitions(${COMPONENT_LIB} PRIVATE APPLICATION_PIN_MAP=1)\n");
            const auto before = snapshot(destination);
            std::string problem;
            try { regenerate(fixture.options); }
            catch (const std::exception& error) { problem = error.what(); }
            check(problem.find(cmake.generic_string()) != std::string::npos,
                  "Custom mixed-ending peripheral build was not rejected at its actual file");
            check(snapshot(destination) == before,
                  "Custom mixed-ending peripheral build rejection changed project files");
            put(destination / cmake, legacy);
        }
        const auto upgraded = regenerate(fixture.options);
        check(get(destination / cmake) == get(fixture.options.source_root / cmake), "Pristine legacy Drivers build not upgraded");
        check(get(upgraded.backup_directory / "files" / cmake) == legacy, "Legacy driver build backup missing");
        check(get(destination / "main/main.cpp") == "// preserve application and pin setup\n" &&
              get(destination / "application/custom.bin") == "user data\n", "Peripheral update changed application data");

        // Upgrade the prior code-only ADC/DAC/GPTimer/TWAI package as well.
        auto analog = get(fs::path(__FILE__).parent_path() / "data/native-peripherals-analog/CMakeLists.txt");
        if (style == 1) analog = std::regex_replace(analog, std::regex("\n"), "\r\n");
        else if (style == 2) {
            const auto newline = analog.find('\n');
            check(newline != std::string::npos, "Analog build fixture must contain a newline");
            analog.insert(newline, 1, '\r');
        }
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


void aspect_startup_fixture(Fixture& fixture)
{
    put(fixture.options.source_root / "partitions.ngram.csv",
        "nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\n"
        "factory,app,factory,0x10000,0x100000\nngram,data,0x40,0x110000,0x20000,readonly\n");
    const std::pair<const char*, const char*> sources[] = {
        {"main/CMakeLists.txt", "# ESPOS_ASPECT_STARTUP v1\nset(sources Startup.cpp StartupPlan.cpp)\n# aspect dependency\n"},
        {"main/main.cpp", "// Built-in Full entry v1\n// ESPOS_ASPECT_STARTUP v1\n"},
        {"main/minimal.cpp", "// Built-in Minimal entry v1\n// ESPOS_ASPECT_STARTUP v1\n"},
        {"main/Startup.cpp", "// ESPOS_ASPECT_STARTUP v1\n// Lifecycle implementation v1\n"},
        {"main/Startup.h", "// Boot lifecycle API v1\n"},
        {"main/StartupPlan.cpp", "// Readiness dependency plan v1\n"},
        {"main/StartupPlan.h", "// Readiness dependency plan API v1\n"},
        {"main/WifiStartup.h", "// Network readiness API v1\n"},
        {"main/OOBE_AP.cpp", "// Network startup implementation v1\n"},
        {"components/Configuration/ConfiguredDrivers.h", "// Fallible configured drivers API v1\n"},
        {"components/Configuration/ConfiguredDrivers.cpp", "// Driver readiness registry v1\n"},
        {"components/Configuration/ConfigurationRuntime.h", "// Driver startup helpers v1\n"},
        {"components/espos_trace/CMakeLists.txt", "# src/trace_capture.c src/trace_startup.c\n"},
        {"components/espos_trace/include/espos/Trace.h", "// Trace readiness API v1\n"},
        {"components/espos_trace/src/trace_capture.c", "// Recorder without app_main wrapper v1\n"},
        {"components/espos_trace/src/trace_startup.c", "// ESPOS_ASPECT_STARTUP v1\n// Separate compatibility wrapper v1\n"},
        {"components/cron_scheduler/CMakeLists.txt", "# src/CronScheduler.cpp src/CronStartup.cpp\n"},
        {"components/cron_scheduler/src/CronScheduler.cpp", "// Cron runtime without SDK boot hook v1\n"},
        {"components/cron_scheduler/src/CronStartup.cpp", "// ESPOS_ASPECT_STARTUP v1\n// Cron boot compatibility hook v1\n"},
        {"components/ngram_trie/CMakeLists.txt", "# Headless engine with public benchmark startup include directory\n"},
        {"components/ngram_trie/benchmark.cpp", "// Readiness-aware finite benchmark task v1\n"},
        {"components/ngram_trie/include/ngram_trie/benchmark_startup.h", "// start_benchmark benchmark_status stop_benchmark\n"},
        {"Keyboard/CMakeLists.txt", "# StartupEsp.cpp QemuStartupEsp.cpp GeneratedUIStartup.cpp\n"},
        {"Keyboard/StartupEsp.cpp", "// Hardware UI readiness v1\n"},
        {"Keyboard/QemuStartupEsp.cpp", "// QEMU UI readiness v1\n"},
        {"Keyboard/GeneratedUIStartup.cpp", "// Generated UI readiness v1\n// begin_startup() startup_status() stop_startup()\n"},
        {"Keyboard/CrowPanelDisplayEsp.cpp", "// Required display and touch readiness v1\n"},
        {"Keyboard/include/espos_keyboard/Startup.h", "// UI lifecycle API v1\n"},
        {"Keyboard/include/espos_keyboard/detail/StartupController.h", "// Fixed synchronized UI controller v1\n"},
        {"docs/startup.md", "# Aspect startup dependency and readiness guide v1\n"},
    };
    for (const auto& source : sources) put(fixture.options.source_root / source.first, source.second);
    put(fixture.options.source_root / "tools/python/espos_config.py",
        "# ESPOS_OPTIONAL_CORE_LIBRARIES v1\n# ESPOS_TRACE_CONFIGURATION v1\n# ESPOS_APPLICATION_LIBRARIES v1\n"
        "# ESPOS_COAP_LIBRARY v1\n# ESPOS_DDS_LIBRARY v1\n# ESPOS_LWM2M_LIBRARY v1\n"
        "# ESPOS_WEBSOCKET_LIBRARY v1\n# ESPOS_FAT_FILESYSTEM_LIBRARY v1\n"
        "# ESPOS_FAT_STORAGE_CONFIGURATION v1\n# ESPOS_FAT_STORAGE_AUTOSTART v1\n# ESPOS_FAT_CONTENT_IMAGE v1\n"
        "# espos_fat_storage_start() espos_startup_uses_aspect initialize_configured_drivers_checked\n");
}

void test_aspect_startup_export_and_owned_upgrades()
{
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = profile;
        fixture.options.wifi = true;
        fixture.options.lvgl = profile == Profile::Full;
        fixture.options.trace_enabled = true;
        fixture.options.fat_filesystem = true;
        fixture.options.fat_backend = FatStorage::InternalFlash;
        fixture.options.grasp = false; // The boot dependency remains available.
        aspect_startup_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        const auto metadata = get(destination / "project.json");
        for (const auto* path : {"main/Startup.cpp", "main/Startup.h", "main/StartupPlan.cpp", "main/StartupPlan.h",
                "main/WifiStartup.h", "Keyboard/include/espos_keyboard/detail/StartupController.h",
                "components/espos_trace/src/trace_startup.c", "components/cron_scheduler/src/CronStartup.cpp",
                "components/ngram_trie/include/ngram_trie/benchmark_startup.h", "docs/startup.md"}) {
            check(fs::is_regular_file(destination / path), "Aspect startup dependency missing from export");
            check(metadata.find(std::string("startup_hash.") + path) != std::string::npos,
                  "Aspect source ownership was not recorded");
        }
        check(fs::is_regular_file(destination / "components/aspect/include/Aspect.h") &&
              fs::is_regular_file(destination / "components/grasp/include/Grasp.h"),
              "Builtin boot dependencies missing when application Grasp selection is off");
        check(get(destination / "README.md").find("Aspect manages startup dependencies and readiness in both profiles") != std::string::npos,
              "Generated instructions did not describe built-in Aspect startup");
        put(destination / "main/main.cpp", "// Application-owned Full entry\n");
        put(destination / "main/minimal.cpp", "// Application-owned Minimal entry\n");
        put(destination / "application/data.txt", "keep application data\n");
        put(destination / "docs/startup.md", "User startup notes\n");
        const std::string revised = "// ESPOS_ASPECT_STARTUP v1\n// Lifecycle implementation v2\n";
        put(fixture.options.source_root / "main/Startup.cpp", revised);
        const auto updated = regenerate(fixture.options);
        check(get(destination / "main/Startup.cpp") == revised, "Owned Aspect lifecycle implementation not upgraded");
        check(backup_contains(updated.backup_directory, "Startup.cpp", "// ESPOS_ASPECT_STARTUP v1\n// Lifecycle implementation v1\n"),
              "Previous Aspect implementation was not backed up");
        check(get(destination / "main/main.cpp") == "// Application-owned Full entry\n" &&
              get(destination / "main/minimal.cpp") == "// Application-owned Minimal entry\n" &&
              get(destination / "application/data.txt") == "keep application data\n" &&
              get(destination / "docs/startup.md") == "User startup notes\n", "Aspect upgrade changed user sources or notes");
        const auto compatible = get(destination / "main/CMakeLists.txt") + "# custom build flags\n";
        put(destination / "main/CMakeLists.txt", compatible);
        regenerate(fixture.options);
        check(get(destination / "main/CMakeLists.txt") == compatible, "Compatible custom Aspect wiring overwritten");
        if (profile == Profile::Full) {
            const auto parser = get(fixture.options.source_root / "tools/python/espos_config.py");
            put(destination / "tools/python/espos_config.py", std::regex_replace(parser,
                std::regex("initialize_configured_drivers_checked"), "old_driver_entry") + "# user custom parser\n");
            const auto parser_before = snapshot(destination);
            fails([&] { regenerate(fixture.options); });
            check(snapshot(destination) == parser_before,
                  "Customized parser without checked driver startup changed project files");
            const auto supported_parser = parser + "# compatible custom parser\n";
            put(destination / "tools/python/espos_config.py", supported_parser);
            regenerate(fixture.options);
            check(get(destination / "tools/python/espos_config.py") == supported_parser,
                  "Compatible custom Aspect configuration parser was overwritten");
            put(destination / "tools/python/espos_config.py", parser);
        }
        put(destination / "main/CMakeLists.txt", "# custom legacy boot wiring\n");
        const auto before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Incompatible custom boot wiring rejection changed the project");
        put(destination / "main/CMakeLists.txt", compatible);
        put(destination / "components/espos_trace/src/trace_capture.c", "// custom old wrapper\nvoid __wrap_app_main(void) {}\n");
        const auto trace_before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == trace_before, "Custom old trace wrapper rejection changed the project");
        put(destination / "components/espos_trace/src/trace_capture.c", get(fixture.options.source_root / "components/espos_trace/src/trace_capture.c"));
        if (profile == Profile::Full) {
            put(destination / "components/ngram_trie/benchmark.cpp", "// customized legacy benchmark lifecycle\n");
            const auto benchmark_before = snapshot(destination);
            fails([&] { regenerate(fixture.options); });
            check(snapshot(destination) == benchmark_before,
                  "Customized legacy benchmark rejection changed project files");
            put(destination / "components/ngram_trie/benchmark.cpp", get(fixture.options.source_root / "components/ngram_trie/benchmark.cpp"));
        }
        put(destination / "main/Startup.cpp", "// custom lifecycle implementation\n");
        const auto lifecycle_before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == lifecycle_before, "Custom lifecycle implementation rejection changed the project");
    }
}

void test_aspect_startup_pristine_legacy_and_authored_ui()
{
    for (const bool crlf : {false, true}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = true;
        fixture.options.trace_enabled = true;
        fixture.options.fat_filesystem = true;
        fixture.options.fat_backend = FatStorage::InternalFlash;
        const auto baseline = fs::path(__FILE__).parent_path() / "data/startup-legacy";
        put(fixture.options.source_root / "partitions.ngram.csv",
            "nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\n"
            "factory,app,factory,0x10000,0x100000\nngram,data,0x40,0x110000,0x20000,readonly\n");
        for (const auto& entry : fs::recursive_directory_iterator(baseline)) {
            if (!entry.is_regular_file()) continue;
            auto contents = get(entry.path());
            if (crlf) contents = std::regex_replace(contents, std::regex("\n"), "\r\n");
            put(fixture.options.source_root / entry.path().lexically_relative(baseline), contents);
        }
        const auto destination = generate(fixture.options).project_directory;
        auto metadata = get(destination / "project.json");
        metadata = std::regex_replace(metadata, std::regex(R"BOOT(,\s*"startup_hash\.[^"]+"\s*:\s*"[^"]*")BOOT"), "");
        metadata = std::regex_replace(metadata,
            std::regex(R"BOOT(,\s*"(?:main_cmake_hash|trace_capture_hash|config_tool_hash)"\s*:\s*"[0-9]+")BOOT"), "");
        put(destination / "project.json", metadata);
        const fs::path adapter = "components/GeneratedUI/_espos/GeneratedUIStartup.cpp";
        const auto old_adapter = get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp");
        put(destination / adapter, old_adapter);
        put(destination / "components/GeneratedUI/ui.c", "// Authored application UI\n");
        put(destination / "components/GeneratedUI/espos-ui.json", "{\"user\":true}\n");
        put(destination / "components/GeneratedUI/ui.pb", std::string("user\0UI", 7));
        put(destination / "main/application.cpp", "// Application-owned code\n");
        put(destination / "diagnostics/custom_benchmark_cases.h", "// Application-owned GBU benchmark cases\n");
        aspect_startup_fixture(fixture);
        const auto upgraded = regenerate(fixture.options);
        check(get(destination / "main/main.cpp") == get(fixture.options.source_root / "main/main.cpp") &&
              get(destination / "main/minimal.cpp") == get(fixture.options.source_root / "main/minimal.cpp"),
              "Pristine legacy boot entry points were not upgraded");
        check(get(destination / "components/espos_trace/src/trace_capture.c") ==
              get(fixture.options.source_root / "components/espos_trace/src/trace_capture.c") &&
              fs::is_regular_file(destination / "components/espos_trace/src/trace_startup.c"),
              "Legacy trace wrapper was not split safely");
        check(get(destination / "components/cron_scheduler/src/CronScheduler.cpp") ==
              get(fixture.options.source_root / "components/cron_scheduler/src/CronScheduler.cpp") &&
              fs::is_regular_file(destination / "components/cron_scheduler/src/CronStartup.cpp"),
              "Legacy SDK cron hook was not migrated into its separate adapter");
        check(get(destination / "components/ngram_trie/CMakeLists.txt") ==
              get(fixture.options.source_root / "components/ngram_trie/CMakeLists.txt") &&
              get(destination / "components/ngram_trie/benchmark.cpp") ==
              get(fixture.options.source_root / "components/ngram_trie/benchmark.cpp") &&
              fs::is_regular_file(destination / "components/ngram_trie/include/ngram_trie/benchmark_startup.h"),
              "Legacy manual benchmark source and include wiring were not upgraded together");
        check(get(destination / adapter) == get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp"),
              "Pristine authored-UI startup adapter not upgraded");
        check(get(upgraded.backup_directory / "files" / adapter) == old_adapter,
              "Authored-UI startup adapter backup missing");
        check(get(destination / "components/GeneratedUI/ui.c") == "// Authored application UI\n" &&
              get(destination / "components/GeneratedUI/espos-ui.json") == "{\"user\":true}\n" &&
              get(destination / "components/GeneratedUI/ui.pb") == std::string("user\0UI", 7) &&
              get(destination / "main/application.cpp") == "// Application-owned code\n" &&
              get(destination / "diagnostics/custom_benchmark_cases.h") == "// Application-owned GBU benchmark cases\n",
              "Aspect upgrade changed authored UI documents/assets or application code");
        check(get(destination / "project.json").find("startup_hash." + adapter.generic_string()) != std::string::npos,
              "Authored-UI startup adapter ownership missing");
        const auto revised_adapter = get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp") + "// Adapter v2\n";
        put(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp", revised_adapter);
        regenerate(fixture.options);
        check(get(destination / adapter) == revised_adapter, "Owned authored-UI adapter did not receive a later upgrade");
        put(destination / adapter, "// custom old authored UI startup\n");
        const auto before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Custom authored-UI adapter rejection changed project files");
    }
}

void test_aspect_startup_dependency_validation()
{
    Fixture fixture;
    fixture.options.grasp = false;
    aspect_startup_fixture(fixture);
    fs::remove(fixture.options.source_root / "components/grasp/CMakeLists.txt");
    check(validate(fixture.options).find("components/grasp/CMakeLists.txt") != std::string::npos,
          "Built-in Aspect did not validate its implicit Grasp component");
    put(fixture.options.source_root / "components/grasp/CMakeLists.txt", "# Grasp\n");
    fs::remove(fixture.options.source_root / "components/aspect/CMakeLists.txt");
    check(validate(fixture.options).find("components/aspect/CMakeLists.txt") != std::string::npos,
          "Built-in Aspect component was not validated");
}

void test_aspect_startup_pre_shared_keyboard_migration()
{
    const auto baseline = fs::path(__FILE__).parent_path() / "data/startup-pre-shared-keyboard";
    const fs::path paths[] = {"components/ngram_trie/CMakeLists.txt", "main/CMakeLists.txt",
                              "main/main.cpp", "main/OOBE_AP.cpp"};
    // Early exports contain LF, CRLF and mixed endings. Keep the original mixed
    // entry/network files in the third case, as observed in the reported project.
    for (unsigned style = 0; style < 3; ++style) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.wifi = true;
        fixture.options.lvgl = false;
        aspect_startup_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        auto metadata = get(destination / "project.json");
        metadata = std::regex_replace(metadata, std::regex(R"BOOT(,\s*"startup_hash\.[^"]+"\s*:\s*"[^"]*")BOOT"), "");
        metadata = std::regex_replace(metadata,
            std::regex(R"BOOT(,\s*"main_cmake_hash"\s*:\s*"[0-9]+")BOOT"), "");
        put(destination / "project.json", metadata);
        std::map<fs::path, std::string> originals;
        for (const auto& path : paths) {
            const auto raw = get(baseline / path);
            const auto lf = std::regex_replace(raw, std::regex("\r\n"), "\n");
            auto contents = lf;
            if (style == 1) contents = std::regex_replace(lf, std::regex("\n"), "\r\n");
            else if (style == 2) {
                if (raw.find("\r\n") != std::string::npos) contents = raw;
                else {
                    contents.clear();
                    bool windows_line = true;
                    for (const char character : lf) {
                        if (character == '\n') {
                            if (windows_line) contents += '\r';
                            windows_line = !windows_line;
                        }
                        contents += character;
                    }
                }
                check(contents.find("\r\n") != std::string::npos &&
                      std::count(contents.begin(), contents.end(), '\n') > std::count(contents.begin(), contents.end(), '\r'),
                      "Mixed-ending migration fixture must exercise both newline forms");
            }
            originals.emplace(path, contents);
            put(destination / path, contents);
        }
        put(destination / "main/application.cpp", "// Application-owned source\n");
        put(destination / "components/GeneratedUI/ui.pb", std::string("authored\0UI", 10));
        put(destination / "diagnostics/custom_benchmark_cases.h", "// Application-owned benchmark cases\n");

        if (style == 2) {
            const auto reject_custom = [&](const fs::path& relative, const std::string& changed) {
                const auto original = get(destination / relative);
                put(destination / relative, changed);
                const auto before = snapshot(destination);
                std::string problem;
                try { regenerate(fixture.options); }
                catch (const std::exception& error) { problem = error.what(); }
                check(problem.find(relative.generic_string()) != std::string::npos,
                      "Custom legacy source must fail at its actual incompatible file");
                check(snapshot(destination) == before,
                      "Custom legacy source rejection changed project files");
                put(destination / relative, original);
            };
            const fs::path trie = "components/ngram_trie/CMakeLists.txt";
            reject_custom(trie, originals.at(trie) +
                "\ntarget_compile_definitions(${COMPONENT_LIB} PRIVATE APPLICATION_SETTING=1)\n");
            // Only CRLF pairs are newline aliases. A lone CR must not be erased
            // by a broad whitespace-normalization shortcut to legacy matching.
            reject_custom(trie, originals.at(trie) + '\r');
            const fs::path wifi = "main/OOBE_AP.cpp";
            reject_custom(wifi, originals.at(wifi) + "\nvoid application_wifi_extension() {}\n");
        }

        const auto upgraded = regenerate(fixture.options);
        for (const auto& path : paths) {
            check(get(destination / path) == get(fixture.options.source_root / path),
                  "Pristine early export did not receive current startup integration");
            check(get(upgraded.backup_directory / "files" / path) == originals.at(path),
                  "Early export migration did not preserve exact original backup bytes");
        }
        check(get(destination / "main/main.cpp").find("ESPOS_ASPECT_STARTUP v1") != std::string::npos,
              "Pristine mixed-ending app_main silently retained legacy boot instead of Aspect");
        check(get(destination / "main/application.cpp") == "// Application-owned source\n" &&
              get(destination / "components/GeneratedUI/ui.pb") == std::string("authored\0UI", 10) &&
              get(destination / "diagnostics/custom_benchmark_cases.h") == "// Application-owned benchmark cases\n",
              "Early export migration modified application-owned source, UI or benchmark data");
        if (style == 2) {
            const auto custom_entry = originals.at("main/main.cpp") +
                "\nextern \"C\" void application_hook() {}\n";
            put(destination / "main/main.cpp", custom_entry);
            regenerate(fixture.options);
            check(get(destination / "main/main.cpp") == custom_entry,
                  "Newline-aware migration overwrote a genuinely customized app_main");
        }
    }
}

void test_aspect_startup_fresh_authored_ui_adapter()
{
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.profile = Profile::Full;
    fixture.options.lvgl = true;
    aspect_startup_fixture(fixture);
    const fs::path adapter = "components/GeneratedUI/_espos/GeneratedUIStartup.cpp";
    const auto old = get(fs::path(__FILE__).parent_path() / "data/startup-legacy/Keyboard/GeneratedUIStartup.cpp");
    put(fixture.options.source_root / adapter, old);
    put(fixture.options.source_root / "components/GeneratedUI/ui.c", "// Authored UI source\n");
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / adapter) == get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp"),
          "Fresh authored UI export retained pristine obsolete startup adapter");
    check(get(fixture.options.source_root / adapter) == old &&
          get(destination / "components/GeneratedUI/ui.c") == "// Authored UI source\n",
          "Fresh authored UI adapter upgrade changed source checkout or UI documents");
    put(fixture.options.source_root / adapter, "// incompatible custom old UI startup\n");
    fixture.options.project_name = "unsafe-ui";
    fails([&] { generate(fixture.options); });
    check(!fs::exists(fixture.options.output_parent / fixture.options.project_name),
          "Failed custom source UI adapter export published a project");
}

void test_pinned_keyboard_package_export_and_regeneration()
{
    const fs::path package[] = {"advanced-keyboard.lock.json", "tools/advanced_keyboard_dependency.cmake",
                                "tools/setup_advanced_keyboard.py"};
    const std::string initial_lock =
        "{\"version\":1,\"repository\":\"https://example.invalid/AdvancedKeyboard.git\","
        "\"revision\":\"1111111111111111111111111111111111111111\","
        "\"paths\":{\"espos\":\"third_party/AdvancedKeyboard\"}}\n";
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = profile;
        fixture.options.lvgl = false;
        fixture.options.wifi = false;
        fixture.options.output_parent = fixture.root / "portable-output";
        fs::create_directory(fixture.options.output_parent);
        aspect_startup_fixture(fixture);
        const std::map<fs::path, std::string> original = {
            {package[0], initial_lock},
            {package[1], "# Pinned dependency bridge v1\n"},
            {package[2], "# Pinned dependency setup v1\n"},
        };
        for (const auto& entry : original) put(fixture.options.source_root / entry.first, entry.second);
        put(fixture.options.source_root / "third_party/AdvancedKeyboard/src/private.cpp",
            "// External checkout must not be copied by the generator\n");
        const auto destination = generate(fixture.options).project_directory;
        const auto metadata = get(destination / "project.json");
        for (const auto& path : package) {
            check(get(destination / path) == original.at(path),
                  "Pinned keyboard package is incomplete in the generated project");
            check(metadata.find("startup_hash." + path.generic_string()) != std::string::npos,
                  "Pinned dependency package ownership was not recorded");
        }
        check(!fs::exists(destination / "third_party/AdvancedKeyboard"),
              "Generation copied the external dependency checkout into the project");
        const auto instructions = get(destination / "README.md");
        const auto setup_command = "python tools/setup_advanced_keyboard.py --project-root . --kind espos --init";
        check((instructions.find(setup_command) != std::string::npos) == (profile == Profile::Full),
              "Pinned dependency setup instructions do not follow the selected profile");
        check(!fs::exists(destination / "tools/platformio"), "Native keyboard package export retained an obsolete build helper");

        for (const auto& path : {package[0], package[2]}) {
            fs::remove(fixture.options.source_root / path);
            fixture.options.project_name = path == package[0] ? "missing-lock" : "missing-setup";
            check(validate(fixture.options).find(path.generic_string()) != std::string::npos,
                  "Missing pinned dependency package file did not fail source validation");
            fails([&] { generate(fixture.options); });
            check(!fs::exists(fixture.options.output_parent / fixture.options.project_name),
                  "An incomplete pinned dependency package published a project");
            put(fixture.options.source_root / path, original.at(path));
        }
        fixture.options.project_name = "test-project";

        auto updated_lock = initial_lock;
        updated_lock.replace(updated_lock.find(std::string(40, '1')), 40, std::string(40, '2'));
        const std::map<fs::path, std::string> revised = {
            {package[0], updated_lock},
            {package[1], "# Pinned dependency bridge v2\n"},
            {package[2], "# Pinned dependency setup v2\n"},
        };
        for (const auto& entry : revised) put(fixture.options.source_root / entry.first, entry.second);
        const auto upgraded = regenerate(fixture.options);
        for (const auto& path : package) {
            check(get(destination / path) == revised.at(path), "Owned pinned keyboard package was not upgraded");
            check(get(upgraded.backup_directory / "files" / path) == original.at(path),
                  "Pinned package upgrade did not retain exact original backups");
        }
        for (const auto& path : package) {
            auto customized = revised.at(path);
            if (path == package[0])
                customized.replace(customized.find(std::string(40, '2')), 40, std::string(40, '3'));
            else customized += "# Application-owned dependency customization\n";
            put(destination / path, customized);
            const auto before = snapshot(destination);
            std::string problem;
            try { regenerate(fixture.options); }
            catch (const std::exception& error) { problem = error.what(); }
            check(problem.find(path.generic_string()) != std::string::npos,
                  "Custom pinned dependency package was not rejected at its actual file");
            check(snapshot(destination) == before, "Custom pinned package rejection modified the project");
            put(destination / path, revised.at(path));
        }
    }
}

void boot_screen_fixture(Fixture& fixture)
{
    aspect_startup_fixture(fixture);
    put(fixture.options.source_root / "main/Startup.cpp",
        "// ESPOS_ASPECT_STARTUP v1\n// ESPOS_LVGL_BOOT_SCREEN v1\n// Early display graph\n");
    put(fixture.options.source_root / "main/CMakeLists.txt",
        "# ESPOS_ASPECT_STARTUP v1\nset(sources Startup.cpp StartupPlan.cpp StartupProgress.cpp)\n# aspect\n");
    put(fixture.options.source_root / "main/StartupProgress.h", "// Bounded startup progress snapshot API\n");
    put(fixture.options.source_root / "main/StartupProgress.cpp", "// Startup progress tracking v1\n");
    const char* ui = "// Early display/application handoff\n"
        "// begin_startup() startup_status() stop_startup()\n"
        "// begin_boot_screen() boot_screen_status() update_boot_progress() finish_boot_screen() stop_application_startup()\n";
    for (const auto* path : {"Keyboard/GeneratedUIStartup.cpp", "Keyboard/StartupEsp.cpp", "Keyboard/QemuStartupEsp.cpp"})
        put(fixture.options.source_root / path, ui);
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/Startup.h", ui);
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/DisplayPort.h",
        "// configure_boot_display() configure_display_input()\n");
    put(fixture.options.source_root / "Keyboard/CrowPanelDisplayEsp.cpp", "// Early panel and deferred CrowPanel touch\n");
    put(fixture.options.source_root / "Keyboard/QemuDisplayEsp.cpp", "// Early virtual panel and deferred UART touch\n");
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/detail/BootScreen.h", "// Boot-screen rendering v1\n");
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/detail/UiRuntime.h", "// Shared two-phase UI task\n");
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/detail/StartupController.h", "// Boot-screen mailbox and app readiness\n");
}

void graphical_wifi_fixture(Fixture& fixture)
{
    boot_screen_fixture(fixture);
    put(fixture.options.source_root / "main/Startup.cpp",
        "// ESPOS_ASPECT_STARTUP v1\n// ESPOS_LVGL_BOOT_SCREEN v1\n// ESPOS_LVGL_WIFI_SETUP v1\n// Graphical Wi-Fi handoff\n");
    put(fixture.options.source_root / "main/WifiStartup.h", "void set_wifi_graphical_provisioning(bool);\n");
    put(fixture.options.source_root / "main/StartupPlan.cpp", "// Interactive Wi-Fi wait with station/IP gate\n");
    put(fixture.options.source_root / "Keyboard/CMakeLists.txt",
        "# Wi-Fi startup source\nif(ESPOS_USE_LVGL AND ESPOS_USE_WIFI)\nset(sources WifiSetupEsp.cpp)\nendif()\n");
    put(fixture.options.source_root / "Keyboard/WifiSetupEsp.cpp", "// On-device Wi-Fi setup screen v1\n");
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/WifiSetup.h", "// Fixed Wi-Fi setup backend mailbox v1\n");
    put(fixture.options.source_root / "Keyboard/include/espos_keyboard/detail/UiRuntime.h", "// Shared UI loop polls Wi-Fi setup\n");
}

void test_graphical_wifi_generation_and_regeneration()
{
    for (const bool crlf : {false, true}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = fixture.options.wifi = true;
        boot_screen_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        const auto prior = fs::path(__FILE__).parent_path() / "data/wifi-setup-prior";
        for (const auto* relative : {"main/StartupPlan.cpp", "Keyboard/include/espos_keyboard/detail/UiRuntime.h"}) {
            auto old = std::regex_replace(get(prior / relative), std::regex("\r\n"), "\n");
            if (crlf) old = std::regex_replace(old, std::regex("\n"), "\r\n");
            put(destination / relative, old);
        }
        auto metadata = get(destination / "project.json");
        metadata = std::regex_replace(metadata,
            std::regex(R"WIFI(,\s*"startup_hash\.(main/StartupPlan\.cpp|Keyboard/include/espos_keyboard/detail/UiRuntime\.h)"\s*:\s*"[^"]*")WIFI"), "");
        put(destination / "project.json", metadata);
        put(destination / "main/main.cpp", "// Preserve application entry\n");
        put(destination / "components/GeneratedUI/project.json", "{\"authored\":true}\n");
        put(destination / "components/GeneratedUI/project.pb", std::string("screen\0data", 11));
        put(destination / ".creator/qemu/flash.bin", "running emulator flash\n");
        put(destination / ".creator/qemu/efuse.bin", "running emulator eFuses\n");
        put(destination / ".creator/ui/editor-session/session.json", "unsaved editor context\n");
        const auto old_yaml = get(destination / "espos.yaml") +
            "\n# Keep the application's provisioning notes.\ncustom:\n  value: field-service-notes\n";
        put(destination / "espos.yaml", old_yaml);
        graphical_wifi_fixture(fixture);
        const auto result = regenerate(fixture.options);
        for (const auto* relative : {"Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h",
                "main/StartupPlan.cpp", "Keyboard/include/espos_keyboard/detail/UiRuntime.h"}) {
            check(get(destination / relative) == get(fixture.options.source_root / relative),
                  "Graphical Wi-Fi startup dependency did not upgrade");
            check(get(destination / "project.json").find(std::string("startup_hash.") + relative) != std::string::npos,
                  "Graphical Wi-Fi source ownership was not recorded");
        }
        check(fs::is_regular_file(result.backup_directory / "files/main/StartupPlan.cpp"),
              "Pristine earlier startup graph was not backed up");
        check(generated_yaml_fields(get(destination / "espos.yaml")) == generated_yaml_fields(old_yaml),
              "Wi-Fi setup upgrade changed YAML settings");
        check(get(destination / "espos.yaml").find("# Keep the application's provisioning notes.") != std::string::npos,
              "Wi-Fi setup upgrade lost custom YAML notes");
        check(get(destination / "main/main.cpp") == "// Preserve application entry\n", "Wi-Fi setup upgrade changed application entry");
        check(get(destination / "components/GeneratedUI/project.json") == "{\"authored\":true}\n", "Wi-Fi setup upgrade changed authored JSON");
        check(get(destination / "components/GeneratedUI/project.pb") == std::string("screen\0data", 11), "Wi-Fi setup upgrade changed authored Protobuf");
        check(get(destination / ".creator/qemu/flash.bin") == "running emulator flash\n", "Wi-Fi setup upgrade changed running emulator flash");
        check(get(destination / ".creator/qemu/efuse.bin") == "running emulator eFuses\n", "Wi-Fi setup upgrade changed running emulator eFuses");
        check(get(destination / ".creator/ui/editor-session/session.json") == "unsaved editor context\n", "Wi-Fi setup upgrade changed editor context");
        put(fixture.options.source_root / "Keyboard/WifiSetupEsp.cpp", "// On-device Wi-Fi setup screen v2\n");
        regenerate(fixture.options);
        check(get(destination / "Keyboard/WifiSetupEsp.cpp") == "// On-device Wi-Fi setup screen v2\n",
              "Owned on-device setup screen was not refreshed on later regeneration");
        put(destination / "Keyboard/WifiSetupEsp.cpp", "// Private application setup screen\n");
        const auto before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Custom setup-screen rejection changed project files");
    }
    Fixture incomplete;
    incomplete.options.board = Board::GenericS3;
    incomplete.options.profile = Profile::Full;
    incomplete.options.lvgl = incomplete.options.wifi = true;
    graphical_wifi_fixture(incomplete);
    fs::remove(incomplete.options.source_root / "Keyboard/WifiSetupEsp.cpp");
    check(validate(incomplete.options).find("Keyboard/WifiSetupEsp.cpp") != std::string::npos,
          "Incomplete graphical Wi-Fi source was accepted");
}

void test_graphical_wifi_feature_matrix()
{
    for (unsigned flags = 0; flags < 4; ++flags) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = (flags & 1) != 0;
        fixture.options.wifi = (flags & 2) != 0;
        const bool selected = fixture.options.lvgl && fixture.options.wifi;
        graphical_wifi_fixture(fixture);
        if (!selected) {
            // An SDK source package without the optional screen must still
            // support headless Wi-Fi or LVGL without networking.
            fs::remove(fixture.options.source_root / "Keyboard/WifiSetupEsp.cpp");
            fs::remove(fixture.options.source_root / "Keyboard/include/espos_keyboard/WifiSetup.h");
        }
        check(validate(fixture.options).empty(), "A disabled Wi-Fi selection screen was required by source preflight");
        const auto destination = generate(fixture.options).project_directory;
        const auto metadata = get(destination / "project.json");
        for (const auto* relative : {"Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h"}) {
            check(fs::is_regular_file(destination / relative) == selected,
                  "Wi-Fi selection sources must be exported only with both LVGL and Wi-Fi");
            check((metadata.find(std::string("startup_hash.") + relative) != std::string::npos) == selected,
                  "Disabled Wi-Fi selection source was recorded as generated");
        }
    }
}

void test_graphical_wifi_enable_disable_cleanup()
{
    for (unsigned flags = 0; flags < 3; ++flags) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = fixture.options.wifi = true;
        graphical_wifi_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        put(destination / "components/GeneratedUI/project.pb", "authored UI bytes\n");
        put(destination / ".creator/qemu/flash.bin", "live QEMU flash\n");
        fixture.options.lvgl = (flags & 1) != 0;
        fixture.options.wifi = (flags & 2) != 0;
        const auto disabled = regenerate(fixture.options);
        for (const auto* relative : {"Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h"}) {
            check(!fs::exists(destination / relative), "Deselected managed Wi-Fi selection source was retained");
            check(get(disabled.backup_directory / "files" / relative) == get(fixture.options.source_root / relative),
                  "Deselected Wi-Fi selection source was not archived transactionally");
            check(get(destination / "project.json").find(std::string("startup_hash.") + relative) == std::string::npos,
                  "Deselected Wi-Fi selection source ownership was retained");
        }
        check(get(destination / "components/GeneratedUI/project.pb") == "authored UI bytes\n" &&
              get(destination / ".creator/qemu/flash.bin") == "live QEMU flash\n",
              "Disabling Wi-Fi selection changed authored UI or live QEMU state");
        fixture.options.lvgl = fixture.options.wifi = true;
        regenerate(fixture.options);
        check(get(destination / "Keyboard/WifiSetupEsp.cpp") == get(fixture.options.source_root / "Keyboard/WifiSetupEsp.cpp") &&
              get(destination / "Keyboard/include/espos_keyboard/WifiSetup.h") == get(fixture.options.source_root / "Keyboard/include/espos_keyboard/WifiSetup.h"),
              "Re-enabling both features did not restore their Wi-Fi selection dependencies");
    }
    for (const auto* customized : {"Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h"}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = fixture.options.wifi = true;
        graphical_wifi_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        put(destination / customized, "// Application-owned Wi-Fi selection replacement\n");
        fixture.options.wifi = false;
        regenerate(fixture.options);
        check(get(destination / customized) == "// Application-owned Wi-Fi selection replacement\n",
              "Disabling Wi-Fi selection removed a private replacement");
        const auto before = snapshot(destination);
        fixture.options.wifi = true;
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before,
              "Re-enabling Wi-Fi selection clobbered a private replacement");
    }
}

void test_boot_screen_export_and_owned_upgrade()
{
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = profile;
        fixture.options.lvgl = profile == Profile::Full;
        boot_screen_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        const auto metadata = get(destination / "project.json");
        for (const auto* path : {"main/StartupProgress.h", "main/StartupProgress.cpp",
                "Keyboard/include/espos_keyboard/detail/BootScreen.h", "Keyboard/include/espos_keyboard/detail/UiRuntime.h"}) {
            check(fs::is_regular_file(destination / path), "Boot-screen dependency missing from export");
            check(metadata.find(std::string("startup_hash.") + path) != std::string::npos,
                  "Boot-screen source ownership missing");
        }
        check(get(destination / "README.md").find("ESP-OS boot screen shows service startup text") != std::string::npos,
              "Generated instructions omit graphical boot progress");
        put(destination / "main/main.cpp", "// Keep the application's entry point\n");
        put(destination / "components/GeneratedUI/ui.c", "// Preserve the authored UI\n");
        put(fixture.options.source_root / "main/StartupProgress.cpp", "// Startup progress tracking v2\n");
        put(fixture.options.source_root / "Keyboard/include/espos_keyboard/detail/BootScreen.h", "// Boot-screen rendering v2\n");
        const auto result = regenerate(fixture.options);
        check(get(destination / "main/StartupProgress.cpp") == "// Startup progress tracking v2\n" &&
              get(destination / "Keyboard/include/espos_keyboard/detail/BootScreen.h") == "// Boot-screen rendering v2\n",
              "Owned progress/rendering helpers were not upgraded together");
        check(backup_contains(result.backup_directory, "StartupProgress.cpp", "// Startup progress tracking v1\n"),
              "Progress implementation backup missing");
        check(get(destination / "main/main.cpp") == "// Keep the application's entry point\n" &&
              get(destination / "components/GeneratedUI/ui.c") == "// Preserve the authored UI\n",
              "Boot-screen regeneration changed application or UI source");
    }
}

void test_lvgl_memory_pool_export_and_upgrade()
{
    const fs::path helper = "Keyboard/include/espos_keyboard/detail/LvglMemory.h";
    const fs::path draw_helper = "Keyboard/include/espos_keyboard/detail/LvglDrawMemory.h";
    const fs::path runtime = "Keyboard/include/espos_keyboard/detail/UiRuntime.h";
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.profile = Profile::Full;
    fixture.options.lvgl = true;
    boot_screen_fixture(fixture);
    const auto old_runtime = get(fixture.options.source_root / runtime);
    const auto destination = generate(fixture.options).project_directory;
    put(destination / "components/GeneratedUI/project.pb", "Keep authored model and screen\n");
    put(destination / ".creator/qemu/flash.bin", "Keep running emulator state\n");
    put(destination / "main/application.cpp", "// Keep application code\n");

    put(fixture.options.source_root / runtime, "#include \"LvglMemory.h\"\n#include \"LvglDrawMemory.h\"\n// Shared UI task with Grasp pools\n");
    put(fixture.options.source_root / helper, "// Bounded Grasp LVGL pool v1\n");
    put(fixture.options.source_root / draw_helper, "// Fallible Grasp drawing pixels v1\n");
    const auto introduced = regenerate(fixture.options);
    check(get(destination / helper) == get(fixture.options.source_root / helper) &&
          get(destination / runtime) == get(fixture.options.source_root / runtime),
          "The Grasp LVGL pool helper was not introduced with its UI runtime");
    check(get(introduced.backup_directory / "files" / runtime) == old_runtime,
          "The previous UI runtime was not backed up when adding its memory helper");
    check(get(destination / "project.json").find("startup_hash." + helper.generic_string()) != std::string::npos,
          "The LVGL memory helper was not recorded as managed startup source");
    check(get(destination / draw_helper) == get(fixture.options.source_root / draw_helper) &&
          get(destination / "project.json").find("startup_hash." + draw_helper.generic_string()) != std::string::npos,
          "The LVGL drawing-memory helper was not exported with startup ownership");

    put(fixture.options.source_root / helper, "// Bounded Grasp LVGL pool v2\n");
    put(fixture.options.source_root / draw_helper, "// Fallible Grasp drawing pixels v2\n");
    const auto upgraded = regenerate(fixture.options);
    check(get(destination / helper) == "// Bounded Grasp LVGL pool v2\n" &&
          get(upgraded.backup_directory / "files" / helper) == "// Bounded Grasp LVGL pool v1\n",
          "An owned LVGL memory helper did not upgrade with an exact backup");
    check(get(destination / draw_helper) == "// Fallible Grasp drawing pixels v2\n" &&
          get(upgraded.backup_directory / "files" / draw_helper) == "// Fallible Grasp drawing pixels v1\n",
          "An owned LVGL drawing-memory helper did not upgrade with an exact backup");
    check(get(destination / "components/GeneratedUI/project.pb") == "Keep authored model and screen\n" &&
          get(destination / ".creator/qemu/flash.bin") == "Keep running emulator state\n" &&
          get(destination / "main/application.cpp") == "// Keep application code\n",
          "Updating LVGL memory management changed application, UI or QEMU state");

    put(destination / helper, "// Application-owned pool implementation\n");
    const auto customized = snapshot(destination);
    std::string problem;
    try { regenerate(fixture.options); }
    catch (const std::exception& error) { problem = error.what(); }
    check(problem.find(helper.generic_string()) != std::string::npos,
          "A custom LVGL memory helper was not rejected at its actual path");
    check(snapshot(destination) == customized, "Rejecting a custom LVGL memory helper changed project files");
    put(destination / helper, get(fixture.options.source_root / helper));

    put(destination / draw_helper, "// Application-owned drawing-memory implementation\n");
    const auto customized_draw = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == customized_draw, "Rejecting a custom drawing-memory helper changed project files");
    put(destination / draw_helper, get(fixture.options.source_root / draw_helper));
    fs::remove(fixture.options.source_root / draw_helper);
    check(validate(fixture.options).find(draw_helper.generic_string()) != std::string::npos,
          "A UI runtime with a missing drawing-memory include passed source validation");
    put(fixture.options.source_root / draw_helper, "// Fallible Grasp drawing pixels v2\n");

    fs::remove(fixture.options.source_root / helper);
    const auto incomplete = snapshot(destination);
    check(validate(fixture.options).find(helper.generic_string()) != std::string::npos,
          "A UI runtime with a missing LVGL memory include passed source validation");
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == incomplete, "Missing LVGL memory source rejection changed project files");
    fixture.options.project_name = "incomplete-pool-source";
    fails([&] { generate(fixture.options); });
    check(!fs::exists(fixture.options.output_parent / fixture.options.project_name),
          "A project with a missing LVGL memory helper was published");
    fixture.options.lvgl = false;
    check(validate(fixture.options).empty(), "Inactive LVGL required an unused memory helper");

    Fixture fresh;
    fresh.options.board = Board::GenericS3;
    fresh.options.profile = Profile::Full;
    fresh.options.lvgl = true;
    boot_screen_fixture(fresh);
    put(fresh.options.source_root / runtime, "#include \"LvglMemory.h\"\n#include \"LvglDrawMemory.h\"\n// Shared UI runtime\n");
    put(fresh.options.source_root / helper, "// Bounded Grasp LVGL pool\n");
    put(fresh.options.source_root / draw_helper, "// Fallible Grasp drawing pixels\n");
    const auto exported = generate(fresh.options).project_directory;
    check(get(exported / helper) == get(fresh.options.source_root / helper) &&
          get(exported / "project.json").find("startup_hash." + helper.generic_string()) != std::string::npos,
          "Fresh generation omitted LVGL memory helper source or ownership");
    check(get(exported / draw_helper) == get(fresh.options.source_root / draw_helper) &&
          get(exported / "project.json").find("startup_hash." + draw_helper.generic_string()) != std::string::npos,
          "Fresh generation omitted LVGL drawing-memory helper source or ownership");
}

void test_boot_screen_prior_aspect_migration()
{
    for (const bool crlf : {false, true}) {
        Fixture fixture;
        fixture.options.board = Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.lvgl = true;
        aspect_startup_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        const auto baseline = fs::path(__FILE__).parent_path() / "data/boot-screen-prior-aspect";
        for (const auto& entry : fs::recursive_directory_iterator(baseline)) {
            if (!entry.is_regular_file() || entry.path().extension() == ".json") continue;
            auto contents = std::regex_replace(get(entry.path()), std::regex("\r\n"), "\n");
            if (crlf) contents = std::regex_replace(contents, std::regex("\n"), "\r\n");
            put(destination / entry.path().lexically_relative(baseline), contents);
        }
        auto metadata = get(destination / "project.json");
        metadata = std::regex_replace(metadata, std::regex(R"BOOT(,\s*"startup_hash\.[^"]+"\s*:\s*"[^"]*")BOOT"), "");
        put(destination / "project.json", metadata);
        const fs::path adapter = "components/GeneratedUI/_espos/GeneratedUIStartup.cpp";
        const auto old_adapter = get(destination / "Keyboard/GeneratedUIStartup.cpp");
        put(destination / adapter, old_adapter);
        put(destination / "components/GeneratedUI/ui.c", "// User screen and callbacks\n");
        put(destination / "components/GeneratedUI/espos-ui.json", "{\"screen\":\"user\"}\n");
        put(destination / "components/GeneratedUI/ui.pb", std::string("user\0document", 13));
        put(destination / "main/user.cpp", "// Custom application source\n");
        boot_screen_fixture(fixture);
        const auto result = regenerate(fixture.options);
        for (const auto* path : {"main/Startup.cpp", "main/Startup.h", "main/StartupPlan.h", "main/StartupPlan.cpp",
                "main/CMakeLists.txt", "Keyboard/StartupEsp.cpp", "Keyboard/QemuStartupEsp.cpp",
                "Keyboard/GeneratedUIStartup.cpp", "Keyboard/include/espos_keyboard/Startup.h",
                "Keyboard/include/espos_keyboard/detail/StartupController.h", "Keyboard/CrowPanelDisplayEsp.cpp",
                "Keyboard/QemuDisplayEsp.cpp", "Keyboard/include/espos_keyboard/DisplayPort.h"})
            check(get(destination / path) == get(fixture.options.source_root / path),
                  "Pristine previous Aspect boot source was not migrated");
        check(get(destination / adapter) == get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp"),
              "Prior one-phase authored-UI adapter was not migrated");
        check(get(result.backup_directory / "files" / adapter) == old_adapter,
              "Prior authored-UI boot adapter was not backed up");
        check(get(destination / "components/GeneratedUI/ui.c") == "// User screen and callbacks\n" &&
              get(destination / "components/GeneratedUI/espos-ui.json") == "{\"screen\":\"user\"}\n" &&
              get(destination / "components/GeneratedUI/ui.pb") == std::string("user\0document", 13) &&
              get(destination / "main/user.cpp") == "// Custom application source\n",
              "Early display migration modified authored assets or application code");
    }
}

void test_boot_screen_custom_wiring_and_validation()
{
    Fixture fixture;
    fixture.options.board = Board::GenericS3;
    fixture.options.profile = Profile::Full;
    fixture.options.lvgl = true;
    boot_screen_fixture(fixture);
    const fs::path adapter = "components/GeneratedUI/_espos/GeneratedUIStartup.cpp";
    const auto prior = get(fs::path(__FILE__).parent_path() / "data/boot-screen-prior-aspect/Keyboard/GeneratedUIStartup.cpp");
    put(fixture.options.source_root / adapter, prior);
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / adapter) == get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp") &&
          get(fixture.options.source_root / adapter) == prior,
          "Fresh export did not upgrade a pristine previous adapter without changing its source");
    put(destination / adapter, "// Custom old single-phase UI\n// begin_startup() startup_status() stop_startup()\n");
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Old custom adapter rejection changed application files");
    put(destination / adapter, get(fixture.options.source_root / "Keyboard/GeneratedUIStartup.cpp"));
    put(destination / "main/CMakeLists.txt", "# ESPOS_ASPECT_STARTUP v1\nset(sources Startup.cpp StartupPlan.cpp)\n# aspect and custom flags\n");
    const auto wiring_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == wiring_before, "Missing custom progress source wiring changed application files");
    fs::remove(fixture.options.source_root / "main/StartupProgress.cpp");
    check(validate(fixture.options).find("main/StartupProgress.cpp") != std::string::npos,
          "Missing boot progress implementation was not rejected");
    put(fixture.options.source_root / "main/StartupProgress.cpp", "// Restored progress\n");
    fs::remove(fixture.options.source_root / "Keyboard/include/espos_keyboard/detail/BootScreen.h");
    check(validate(fixture.options).find("BootScreen.h") != std::string::npos,
          "Missing boot rendering helper was not rejected");
}


void branding_fixture(Fixture& fixture)
{
    boot_screen_fixture(fixture);
    put(fixture.options.source_root / "tools/python/espos_config.py",
        get(fixture.options.source_root / "tools/python/espos_config.py") + "\n# ESPOS_BOOT_SCREEN_CONFIGURATION v1\n");
    put(fixture.options.source_root / "tools/python/boot_screen_assets.py", "# ESPOS_BOOT_SCREEN_CONFIGURATION v1\n");
}

void test_boot_branding_round_trip_and_assets()
{
    Fixture fixture;
    fixture.options.profile = Profile::Full; fixture.options.lvgl = true;
    branding_fixture(fixture);
    fixture.options.boot_title = "Caf\xc3\xa9 \"Display\"";
    fixture.options.boot_bar_color = "#AB12ef";
    fixture.options.boot_logo = fixture.root / "host logos" / fs::u8path("company \xc3\xa9.png");
    const auto original = boot_test::png(); put(fixture.options.boot_logo, original);
    const auto destination = generate(fixture.options).project_directory;
    check(get(destination / "assets/boot/logo.png") == original && get(fixture.options.boot_logo) == original,
          "Logo export did not preserve both asset and host original");
    const auto generated_yaml = get(destination / "espos.yaml");
    check(generated_yaml.find("logo: \"assets/boot/logo.png\"") != std::string::npos &&
          generated_yaml.find("bar: \"#AB12ef\"") != std::string::npos && generated_yaml.find(fixture.root.generic_u8string()) == std::string::npos,
          "Branding YAML is not portable");
    Options loaded;
    check(load_boot_configuration(destination, loaded) && loaded.boot_title == fixture.options.boot_title &&
          loaded.boot_bar_color == fixture.options.boot_bar_color && loaded.boot_logo == fs::canonical(destination) / "assets/boot/logo.png",
          "Project branding failed to reload");
    const auto moved = fixture.options.output_parent / "portable-project-copy";
    fs::copy(destination, moved, fs::copy_options::recursive);
    check(load_boot_configuration(moved, loaded) && loaded.boot_logo == fs::canonical(moved) / "assets/boot/logo.png" &&
          validate_boot_configuration(loaded).empty(), "Moved project retained a host-specific logo path");
    const auto second = boot_test::png(2, 1, 48); put(fixture.options.boot_logo, second);
    put(destination / "espos.yaml", get(destination / "espos.yaml") + "\napplication_service:\n  preserve: true\n");
    const auto updated = regenerate(fixture.options);
    check(get(destination / "assets/boot/logo.png") == second && get(updated.backup_directory / "files/assets/boot/logo.png") == original,
          "Replacing an owned logo did not preserve its backup");
    check(get(destination / "espos.yaml").find("application_service:\n  preserve: true") != std::string::npos,
          "Branding regeneration changed unrelated YAML configuration");
    fixture.options.boot_logo.clear(); fixture.options.boot_title = "ESP-OS";
    const auto removed = regenerate(fixture.options);
    check(!fs::exists(destination / "assets/boot/logo.png") && get(removed.backup_directory / "files/assets/boot/logo.png") == second,
          "Removing a managed logo failed to retain backup");
    check(load_boot_configuration(destination, loaded) && loaded.boot_logo.empty() && loaded.boot_title == "ESP-OS",
          "No-logo branding did not restore defaults");
    const auto good_yaml = get(destination / "espos.yaml");
    put(destination / "espos.yaml", good_yaml + "\nboot_screen:\n  title: Duplicate\n");
    const auto duplicate_before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == duplicate_before, "Duplicate boot YAML rejection mutated project");
    put(destination / "espos.yaml", good_yaml);
    put(destination / "assets/boot/logo.png", "application-owned asset");
    regenerate(fixture.options);
    check(get(destination / "assets/boot/logo.png") == "application-owned asset", "Clearing a logo removed a custom asset");
    fixture.options.boot_logo = fixture.root / "new.png"; put(fixture.options.boot_logo, original);
    const auto before = snapshot(destination);
    fails([&] { regenerate(fixture.options); });
    check(snapshot(destination) == before, "Refusing custom asset replacement changed project files");
}

void test_boot_branding_legacy_migration_and_custom_preflight()
{
    const auto data = fs::path(__FILE__).parent_path() / "data/boot-branding-prior";
    for (bool crlf : {false, true}) {
        Fixture fixture; fixture.options.profile = Profile::Full; fixture.options.lvgl = true;
        boot_screen_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        for (const auto* path : {"tools/python/espos_config.py", "Keyboard/CMakeLists.txt", "Keyboard/include/espos_keyboard/detail/BootScreen.h"}) {
            auto contents = std::regex_replace(get(data / path), std::regex("\r\n"), "\n");
            if (crlf) contents = std::regex_replace(contents, std::regex("\n"), "\r\n");
            put(destination / path, contents);
        }
        auto metadata = std::regex_replace(get(destination / "project.json"), std::regex(R"BRAND(,\s*"startup_hash\.[^"]+"\s*:\s*"[^"]*")BRAND"), "");
        metadata = std::regex_replace(metadata, std::regex(R"BRAND(,\s*"config_tool_hash"\s*:\s*"[^"]*")BRAND"), "");
        put(destination / "project.json", metadata);
        put(destination / "main/main.cpp", "// Keep application entry point\n");
        branding_fixture(fixture);
        const auto upgraded = regenerate(fixture.options);
        check(get(destination / "tools/python/espos_config.py") == get(fixture.options.source_root / "tools/python/espos_config.py") &&
              fs::is_regular_file(destination / "tools/python/boot_screen_assets.py"), "Pristine pre-branding parser/helper did not migrate");
        check(get(destination / "main/main.cpp") == "// Keep application entry point\n" &&
              fs::is_regular_file(upgraded.backup_directory / "files/Keyboard/include/espos_keyboard/detail/BootScreen.h"),
              "Branding migration lost user entry point or old renderer backup");
        const auto parser = get(destination / "tools/python/espos_config.py");
        put(destination / "tools/python/espos_config.py", std::regex_replace(parser,
            std::regex("ESPOS_BOOT_SCREEN_CONFIGURATION v1"), "user old parser") + "# custom\n");
        const auto before = snapshot(destination);
        fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Incompatible custom parser rejection mutated project");
    }
    Fixture legacy;
    const auto destination = generate(legacy.options).project_directory;
    auto metadata = get(destination / "project.json");
    metadata = std::regex_replace(metadata, std::regex(R"BRAND(,\s*"boot_[^"]+"\s*:\s*(?:"(?:\\.|[^"\\])*"|1))BRAND"), "");
    put(destination / "project.json", metadata);
    Options loaded; loaded.boot_title = "Old preference"; loaded.boot_logo = "old.png";
    check(load_boot_configuration(destination, loaded) && loaded.boot_title == "ESP-OS" && loaded.boot_logo.empty(), "Legacy project retained branding from another project");
    put(destination / "project.json", std::regex_replace(get(destination / "project.json"), std::regex("\"format\": 1"), "\"boot_screen_version\": 2, \"format\": 1"));
    const auto old_title = loaded.boot_title;
    check(!load_boot_configuration(destination, loaded) && loaded.boot_title == old_title, "Malformed branding changed loaded options");
}

void sntp_fixture(Fixture& fixture)
{
    branding_fixture(fixture);
    put(fixture.options.source_root / "tools/python/espos_config.py",
        get(fixture.options.source_root / "tools/python/espos_config.py") + "\n# ESPOS_SNTP_CONFIGURATION v1\n");
    put(fixture.options.source_root / "components/sntp/CMakeLists.txt", "# Native SNTP client\n");
    put(fixture.options.source_root / "components/sntp/include/espos/Sntp.h", "// Optional native system-clock sync API\n");
    put(fixture.options.source_root / "docs/sntp.md", "# Native SNTP usage\n");
    put(fixture.options.source_root / "examples/sntp/main.cpp", "// Application-owned Ethernet/manual example\n");
    put(fixture.options.source_root / "main/WifiStartup.h", "bool wifi_station_has_ip() noexcept;\n");
    put(fixture.options.source_root / "main/OOBE_AP.cpp", "bool wifi_station_has_ip() noexcept { return true; }\n");
    put(fixture.options.source_root / "main/CMakeLists.txt", get(fixture.options.source_root / "main/CMakeLists.txt") +
        "\n# ESPOS_SNTP_CONFIGURATION v1 ESPOS_CONFIGURED_SNTP generated\n");
}

void test_sntp_profiles_manual_mode_and_round_trip()
{
    for (const auto profile : {Profile::Minimal, Profile::Full}) for (const bool manual : {false, true}) {
        Fixture fixture; sntp_fixture(fixture);
        fixture.options.profile = profile; fixture.options.lvgl = false;
        fixture.options.sntp = true; fixture.options.wifi = !manual;
        fixture.options.board = manual ? Board::GenericH2 : Board::GenericS3;
        fixture.options.sntp_sync_on_startup = !manual; fixture.options.sntp_daily_sync = !manual;
        fixture.options.task_scheduler = false; fixture.options.grasp = false;
        fixture.options.sntp_server = "time.example.org"; fixture.options.sntp_timeout_ms = 23000;
        const auto destination = generate(fixture.options).project_directory;
        const auto output = get(destination / "espos.yaml");
        check(output.find("  sntp: true") != std::string::npos && output.find("  task_scheduler: true") != std::string::npos &&
              output.find("  grasp: true") != std::string::npos && output.find("  core_sntp: false") != std::string::npos,
              "Native SNTP dependencies or protocol-only distinction were lost");
        check(output.find(std::string("sntp:\n  enabled: ") + (manual ? "false" : "true")) != std::string::npos &&
              output.find("server: \"time.example.org\"") != std::string::npos, "SNTP service settings were not exported");
        check(fs::is_regular_file(destination / "components/sntp/include/espos/Sntp.h") && fs::is_regular_file(destination / "docs/sntp.md") &&
              fs::is_regular_file(destination / "examples/sntp/main.cpp"), "SNTP source, docs or example missing");
        Options loaded; loaded.board = fixture.options.board;
        check(load_sntp_configuration(destination, loaded) && loaded.sntp && loaded.sntp_server == "time.example.org" &&
              loaded.sntp_timeout_ms == 23000 && loaded.sntp_daily_sync == !manual && loaded.sntp_sync_on_startup == !manual &&
              loaded.task_scheduler && loaded.grasp, "SNTP project settings failed to reload");
        put(destination / "main/main.cpp", "// User's application\n");
        fixture.options.sntp_server = "192.0.2.1"; fixture.options.sntp_timeout_ms = 45000;
        put(fixture.options.source_root / "components/sntp/include/espos/Sntp.h", "// Updated native sync API\n");
        const auto updated = regenerate(fixture.options);
        check(get(destination / "components/sntp/include/espos/Sntp.h") == "// Updated native sync API\n" &&
              fs::is_regular_file(updated.backup_directory / "files/components/sntp/include/espos/Sntp.h") &&
              get(destination / "main/main.cpp") == "// User's application\n", "SNTP upgrade lost source ownership, backup or user code");
        check(load_sntp_configuration(destination, loaded) && loaded.sntp_server == "192.0.2.1" && loaded.sntp_timeout_ms == 45000,
              "Regenerated SNTP settings were not saved");
    }
    Fixture protocol; protocol.options.core_sntp = true; protocol.options.grasp = false;
    const auto output = yaml(protocol.options);
    check(output.find("  core_sntp: true") != std::string::npos && output.find("  sntp: false") != std::string::npos &&
          output.find("sntp:\n  enabled: false") != std::string::npos, "coreSNTP unexpectedly enabled the native client");
}

void test_sntp_pristine_migration_and_custom_preflight()
{
    for (bool crlf : {false, true}) {
        Fixture fixture; branding_fixture(fixture);
        const auto destination = generate(fixture.options).project_directory;
        const auto baseline = fs::path(__FILE__).parent_path() / "data/sntp-prior";
        for (const auto* path : {"main/CMakeLists.txt", "main/Startup.cpp", "main/StartupPlan.h", "main/StartupPlan.cpp",
                               "main/StartupProgress.h", "main/StartupProgress.cpp", "main/WifiStartup.h", "main/OOBE_AP.cpp", "tools/python/espos_config.py"}) {
            auto bytes = std::regex_replace(get(baseline / path), std::regex("\r\n"), "\n");
            if (crlf) bytes = std::regex_replace(bytes, std::regex("\n"), "\r\n");
            put(destination / path, bytes);
        }
        auto metadata = std::regex_replace(get(destination / "project.json"), std::regex(R"SNTP(,\s*"startup_hash\.[^"]+"\s*:\s*"[^"]*")SNTP"), "");
        metadata = std::regex_replace(metadata, std::regex(R"SNTP(,\s*"config_tool_hash"\s*:\s*"[^"]*")SNTP"), "");
        put(destination / "project.json", metadata);
        sntp_fixture(fixture); fixture.options.sntp = true; fixture.options.wifi = true; fixture.options.board = Board::GenericS3;
        const auto result = regenerate(fixture.options);
        for (const auto* path : {"main/CMakeLists.txt", "main/Startup.cpp", "main/StartupPlan.h", "main/StartupPlan.cpp", "main/WifiStartup.h", "main/OOBE_AP.cpp", "tools/python/espos_config.py"})
            check(get(destination / path) == get(fixture.options.source_root / path), "Pristine pre-SNTP source did not migrate");
        check(fs::is_regular_file(result.backup_directory / "files/main/Startup.cpp"), "Pre-SNTP startup backup missing");
        for (const auto* path : {"main/WifiStartup.h", "main/OOBE_AP.cpp"}) {
            const auto current = get(destination / path);
            put(destination / path, get(baseline / path) + "\n// Custom station integration\n");
            const auto custom_before = snapshot(destination);
            std::string rejection;
            try { regenerate(fixture.options); } catch (const std::exception& error) { rejection = error.what(); }
            check(rejection.find("wifi_station_has_ip()") != std::string::npos && snapshot(destination) == custom_before,
                  "Custom pre-SNTP Wi-Fi adapter was not rejected without mutation");
            put(destination / path, current);
        }
        const auto parser = get(destination / "tools/python/espos_config.py");
        put(destination / "tools/python/espos_config.py", std::regex_replace(parser, std::regex("ESPOS_SNTP_CONFIGURATION v1"), "custom old parser"));
        const auto before = snapshot(destination); fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == before, "Old custom parser SNTP rejection mutated project");
        put(destination / "tools/python/espos_config.py", parser);
        put(destination / "main/CMakeLists.txt", "# ESPOS_ASPECT_STARTUP v1\n# Startup.cpp StartupPlan.cpp StartupProgress.cpp aspect\n# custom pre-SNTP wiring\n");
        const auto cmake_before = snapshot(destination); fails([&] { regenerate(fixture.options); });
        check(snapshot(destination) == cmake_before, "Old custom startup CMake rejection mutated project");
    }
    Fixture legacy; const auto destination = generate(legacy.options).project_directory;
    auto metadata = std::regex_replace(get(destination / "project.json"), std::regex(R"SNTP(,\s*"sntp(?:_[^"]*)?"\s*:\s*(?:"(?:\\.|[^"\\])*"|true|false|[0-9]+))SNTP"), "");
    put(destination / "project.json", metadata); Options loaded; loaded.sntp = true; loaded.sntp_server = "old.example";
    check(load_sntp_configuration(destination, loaded) && !loaded.sntp && loaded.sntp_server == "pool.ntp.org" && loaded.sntp_daily_sync &&
          loaded.sntp_sync_on_startup && loaded.sntp_timeout_ms == 15000, "Legacy project did not restore disabled SNTP defaults");
}

void test_sntp_source_wifi_readiness_preflight()
{
    Fixture fixture; sntp_fixture(fixture);
    fixture.options.sntp = true; fixture.options.wifi = true;
    for (const auto* path : {"main/WifiStartup.h", "main/OOBE_AP.cpp"}) {
        const auto current = get(fixture.options.source_root / path);
        put(fixture.options.source_root / path, "// Custom Wi-Fi adapter without live station readiness\n");
        check(validate(fixture.options).find("wifi_station_has_ip()") != std::string::npos,
              "Source Wi-Fi adapter lacking live readiness was accepted");
        fails([&] { generate(fixture.options); });
        check(!fs::exists(fixture.options.output_parent / fixture.options.project_name),
              "Rejected source Wi-Fi adapter published a project");
        fixture.options.sntp_sync_on_startup = false; fixture.options.sntp_daily_sync = false;
        check(validate(fixture.options).empty(), "Manual SNTP unexpectedly required the managed Wi-Fi API");
        fixture.options.sntp_sync_on_startup = true; fixture.options.sntp_daily_sync = true;
        put(fixture.options.source_root / path, current);
    }
}

void test_graphical_pre_shared_keyboard_migration()
{
    const auto baseline = fs::path(__FILE__).parent_path() / "data/startup-pre-shared-keyboard";
    const auto actual = fs::path(ESPOS_SOURCE_DIR);
    const fs::path paths[] = {"Keyboard/CMakeLists.txt", "Keyboard/CrowPanelDisplayEsp.cpp",
                              "Keyboard/QemuDisplayEsp.cpp", "Keyboard/AdvancedKeyboard/CMakeLists.txt"};
    const fs::path serializer_headers[] = {
        "components/GeneratedUI/runtime/LVSerial/Serialization/ObjectSerializer.h",
        "components/GeneratedUI/runtime/LVSerial/Serialization/LVCheckBox.h",
    };
    const fs::path json_provider = "components/GeneratedUI/runtime/LVSerial/Serialization/Json.h";
    const std::string old_json_include = "#include \"../../3rdParty/JSON/json.hpp\"";
    const std::string modern_provider = get(actual / "tools/LVGL_UI_Creator/LVSerial/Serialization/Json.h");
    check(modern_provider.find(old_json_include) != std::string::npos &&
          modern_provider.find("#include <grasp/json/Json.h>") != std::string::npos,
          "Modern serializer provider must retain its independent desktop fallback");
    for (unsigned style = 0; style < 3; ++style) {
        Fixture fixture;
        sntp_fixture(fixture);
        fixture.options.board = style == 1 ? Board::CrowPanelP4 : Board::GenericS3;
        fixture.options.profile = Profile::Full;
        fixture.options.wifi = true;
        fixture.options.sntp = true;
        fixture.options.trace_enabled = true;
        fixture.options.trace_stream = true;
        fixture.options.lvgl = false;
        fixture.options.output_parent = fixture.root / "graphical-output";
        fs::create_directory(fixture.options.output_parent);

        // Use the real consumer build adapters, without copying the portable
        // implementation into either the fixture source or generated project.
        for (const auto* path : {"Keyboard/CMakeLists.txt", "Keyboard/AdvancedKeyboard/CMakeLists.txt"})
            put(fixture.options.source_root / path, get(actual / path));
        put(fixture.options.source_root / "tools/advanced_keyboard_dependency.cmake", "# Pinned dependency bridge\n");
        put(fixture.options.source_root / "tools/setup_advanced_keyboard.py", "# Pinned checkout installer\n");
        put(fixture.options.source_root / "advanced-keyboard.lock.json",
            "{\"version\":1,\"repository\":\"https://example.invalid/AdvancedKeyboard.git\","
            "\"revision\":\"1111111111111111111111111111111111111111\","
            "\"paths\":{\"espos\":\"third_party/AdvancedKeyboard\"}}\n");
        const auto destination = generate(fixture.options).project_directory;
        if (style == 0) {
            put(destination / "project.json", std::regex_replace(get(destination / "project.json"),
                std::regex(R"BOOT(,\s*"startup_hash\.[^"]+"\s*:\s*"[^"]*")BOOT"), ""));
        }
        // CRLF and mixed cases retain stale canonical ownership hashes, as
        // happens when an earlier regeneration preserves inactive LVGL files.
        std::map<fs::path, std::string> originals;
        for (const auto& path : paths) {
            const auto lf = std::regex_replace(get(baseline / path), std::regex("\r\n"), "\n");
            auto contents = lf;
            if (style == 1) contents = std::regex_replace(lf, std::regex("\n"), "\r\n");
            else if (style == 2) {
                contents.clear();
                bool windows_line = true;
                for (const char character : lf) {
                    if (character == '\n') {
                        if (windows_line) contents += '\r';
                        windows_line = !windows_line;
                    }
                    contents += character;
                }
                check(contents.find("\r\n") != std::string::npos &&
                      std::count(contents.begin(), contents.end(), '\n') > std::count(contents.begin(), contents.end(), '\r'),
                      "Graphical migration must exercise genuinely mixed newlines");
            }
            originals.emplace(path, contents);
            put(destination / path, contents);
        }
        std::map<fs::path, std::string> serializer_originals, serializer_replacements;
        for (const auto& path : serializer_headers) {
            auto contents = std::regex_replace(get(baseline / path), std::regex("\r\n"), "\n");
            if (style == 1) contents = std::regex_replace(contents, std::regex("\n"), "\r\n");
            else if (style == 2) {
                const auto newline = contents.find('\n');
                check(newline != std::string::npos, "Serializer fixture must contain a newline");
                contents.insert(newline, 1, '\r');
            }
            auto replacement = contents;
            const auto include = replacement.find(old_json_include);
            check(include != std::string::npos && replacement.find(old_json_include, include + 1) == std::string::npos,
                  "Serializer fixture must have exactly one legacy JSON include");
            replacement.replace(include, old_json_include.size(), "#include \"Json.h\"");
            serializer_originals.emplace(path, contents);
            serializer_replacements.emplace(path, replacement);
            put(destination / path, contents);
        }
        put(destination / json_provider, modern_provider);
        const std::map<fs::path, std::string> application = {
            {"main/application.cpp", "// Authored application callbacks\n"},
            {"components/GeneratedUI/ui.c", "// Authored screen implementation\n"},
            {"components/GeneratedUI/ui.h", "// Authored screen API\n"},
            {"components/GeneratedUI/espos-ui.json", "{\"screen\":\"application\"}\n"},
            {"components/GeneratedUI/ui.pb", std::string("authored\0UI", 10)},
            {"components/GeneratedUI/assets/icon.bin", std::string("icon\0asset", 10)},
            {"components/GeneratedUI/runtime/application-json-extension.h", old_json_include + "\n// Application-owned desktop-only include\n"},
            {"Keyboard/application-keyboard-notes.md", "Keep application keyboard notes.\n"},
            {"Keyboard/AdvancedKeyboard/application-owned.txt", "Keep local dependency notes.\n"},
            {"Keyboards/application-keyboard.json", "{\"name\":\"application keyboard\"}\n"},
        };
        for (const auto& entry : application) put(destination / entry.first, entry.second);
        put(destination / "espos.yaml", get(destination / "espos.yaml") +
            "\napplication_preferences:\n  theme: \"user\"\n");
        fixture.options.lvgl = true;

        if (style == 2) {
            for (const auto& path : paths) {
                const auto original = get(destination / path);
                const auto extension = path.filename() == "CMakeLists.txt"
                    ? "\ntarget_compile_definitions(${COMPONENT_LIB} PRIVATE APPLICATION_PANEL_SETTING=1)\n"
                    : "\nnamespace { constexpr unsigned application_panel_setting = 17; }\n";
                put(destination / path, original + extension);
                const auto before = snapshot(destination);
                std::string problem;
                try { regenerate(fixture.options); }
                catch (const std::exception& error) { problem = error.what(); }
                check(problem.find(path.generic_string()) != std::string::npos,
                      "Customized graphical source must be rejected at its actual file");
                check(snapshot(destination) == before,
                      "Customized graphical source rejection changed project files");
                put(destination / path, original);
            }
            for (const auto& path : serializer_headers) {
                put(destination / path, serializer_originals.at(path) +
                    "\nvoid application_serializer_extension();\n");
                const auto before = snapshot(destination);
                std::string problem;
                try { regenerate(fixture.options); }
                catch (const std::exception& error) { problem = error.what(); }
                check(problem.find(path.generic_string()) != std::string::npos,
                      "Customized legacy serializer must be rejected at its actual file");
                check(snapshot(destination) == before,
                      "Customized legacy serializer rejection changed application files");
                put(destination / path, serializer_originals.at(path));
            }
            for (const bool missing : {true, false}) {
                if (missing) fs::remove(destination / json_provider);
                else put(destination / json_provider, "#pragma once\n" + old_json_include + "\n");
                const auto before = snapshot(destination);
                std::string problem;
                try { regenerate(fixture.options); }
                catch (const std::exception& error) { problem = error.what(); }
                check(problem.find("Json.h") != std::string::npos,
                      "Legacy serializer repair accepted a missing or incompatible JSON provider");
                check(snapshot(destination) == before,
                      "Rejected JSON provider changed application files");
                put(destination / json_provider, modern_provider);
            }
        }

        const auto migrated = regenerate(fixture.options);
        const auto metadata = get(destination / "project.json");
        for (const auto& path : paths) {
            check(get(destination / path) == get(fixture.options.source_root / path),
                  "Enabling LVGL left a stale graphical build or display adapter behind");
            check(get(migrated.backup_directory / "files" / path) == originals.at(path),
                  "Graphical migration lost exact original backup bytes");
            check(metadata.find("startup_hash." + path.generic_string()) != std::string::npos,
                  "Graphical adapter ownership was not recorded for later upgrades");
        }
        for (const auto& entry : application)
            check(get(destination / entry.first) == entry.second,
                  "Graphical migration modified authored UI, application data or keyboard notes");
        for (const auto& path : serializer_headers) {
            check(get(destination / path) == serializer_replacements.at(path),
                  "Legacy serializer repair changed more than its one JSON include");
            check(get(migrated.backup_directory / "files" / path) == serializer_originals.at(path),
                  "Serializer repair lost exact original backup bytes");
        }
        check(get(destination / json_provider) == modern_provider,
              "Serializer repair changed the provider or its desktop fallback");
        check(generated_yaml_fields(get(destination / "espos.yaml")).at("lvgl.enabled") == "true" &&
              generated_yaml_fields(get(destination / "espos.yaml")).at("sntp.enabled") == "true" &&
              generated_yaml_fields(get(destination / "espos.yaml")).at("application_preferences.theme") == "\"user\"",
              "Graphical migration lost display/time selection or application YAML");
        check(get(destination / "Keyboard/CMakeLists.txt").find("${ADVANCED_KEYBOARD_ROOT}/integrations/espos/TypingView.cpp") != std::string::npos &&
              get(destination / "Keyboard/AdvancedKeyboard/CMakeLists.txt").find("advanced_keyboard_dependency.cmake") != std::string::npos &&
              !fs::exists(destination / "third_party/AdvancedKeyboard") &&
              !fs::exists(destination / "Keyboard/AdvancedKeyboard/Keyboard.cpp"),
              "Graphical migration restored copied runtime sources instead of the pinned dependency");
        if (style == 2) {
            const fs::path wrapper = "Keyboard/AdvancedKeyboard/CMakeLists.txt";
            const auto previous = get(destination / wrapper);
            const auto next = previous + "\n# Canonical wrapper revision two\n";
            put(fixture.options.source_root / wrapper, next);
            const auto customized_modern_header = serializer_replacements.at(serializer_headers[0]) +
                "\nvoid application_modern_serializer_extension();\n";
            put(destination / serializer_headers[0], customized_modern_header);
            const auto upgraded = regenerate(fixture.options);
            check(get(destination / wrapper) == next &&
                  get(upgraded.backup_directory / "files" / wrapper) == previous,
                  "Owned external-keyboard wrapper did not upgrade with an exact backup");
            check(get(destination / serializer_headers[0]) == customized_modern_header &&
                  get(destination / serializer_headers[1]) == serializer_replacements.at(serializer_headers[1]) &&
                  get(destination / json_provider) == modern_provider,
                  "Later regeneration rewrote already-modern or application-customized serializers");
            for (const auto& entry : application)
                check(get(destination / entry.first) == entry.second,
                      "Owned graphical wrapper upgrade modified application assets");
        }
        if (style == 0) {
            fixture.options.lvgl = false;
            for (const auto& path : serializer_headers)
                put(destination / path, serializer_originals.at(path) + "\nvoid disabled_application_serializer();\n");
            fs::remove(destination / json_provider);
            const auto disabled = regenerate(fixture.options);
            (void)disabled;
            for (const auto& path : serializer_headers)
                check(get(destination / path) == serializer_originals.at(path) + "\nvoid disabled_application_serializer();\n",
                      "Disabled LVGL unexpectedly rewrote a customized serializer");
            check(!fs::exists(destination / json_provider),
                  "Disabled LVGL unexpectedly installed a JSON provider");
        }
    }
}

void network_services_fixture(Fixture& f) {
    aspect_startup_fixture(f); discovery_fixture(f);
    auto& o = f.options; o.board = Board::GenericS3; o.wifi = true; o.mqtt_auto_start = false;
    o.ddns = o.upnp = true; o.ddns_auto_start = o.upnp_auto_start = true;
    o.ddns_server = "192.0.2.53"; o.ddns_zone = "example.test"; o.ddns_hostname = "office.example.test";
    o.ddns_allow_unsigned_updates = true;
    put(o.source_root / "main/Startup.cpp", get(o.source_root / "main/Startup.cpp") + "// ESPOS_NETWORK_SERVICES_STARTUP v1\n");
    put(o.source_root / "main/NetworkServices.h", "// Network service API v1\n");
    put(o.source_root / "main/NetworkServices.cpp", "// Network worker v1\n");
    const auto parser = o.source_root / "tools/python/espos_config.py";
    put(parser, get(parser) + "\n# ESPOS_NETWORK_SERVICES_CONFIGURATION v1\n# ESPOS_MQTT_LIBRARY v1\n# ESPOS_MQTT_CONFIGURATION v1\n");
    for (const auto* family : {"mqtt", "mqtt_agent"}) {
        put(o.source_root / "components" / family / "CMakeLists.txt", "# Optional client component\n");
        put(o.source_root / "components" / family / "tests/private.cpp", "Never export\n");
        put(o.source_root / "examples" / family / "main.cpp", "// Client example\n");
    }
    for (const auto* path : {"include/mqtt/Mqtt.h", "include/mqtt/NativeTransport.h", "include/mqtt/Resolver.h", "src/Mqtt.cpp", "src/NativeTransport.cpp", "src/Resolver.cpp",
            "vendor/coreMQTT/LICENSE", "vendor/coreMQTT/source/core_mqtt.c", "vendor/coreMQTT/source/core_mqtt_serializer.c",
            "vendor/coreMQTT/source/core_mqtt_state.c", "private/BackendSymbols.cmake"})
        put(o.source_root / "components/mqtt" / path, "// Private bounded backend v1\n");
    put(o.source_root / "components/mqtt_agent/include/mqtt_agent/Agent.h", "// Agent API v1\n");
    put(o.source_root / "components/mqtt_agent/src/Agent.cpp", "// Agent v1\n");
    put(o.source_root / "docs/mqtt.md", "# MQTT guide\n"); put(o.source_root / "docs/mqtt-agent.md", "# Agent guide\n");
}

void test_network_setup_and_mqtt_owned_exports() {
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        Fixture f; network_services_fixture(f); f.options.profile = profile;
        f.options.grasp = false; f.options.mqtt_agent = true;
        const auto project = generate(f.options).project_directory;
        const auto first = get(project / "espos.yaml"), metadata = get(project / "project.json");
        check(first.find("ddns:\n  enabled: true") != std::string::npos && first.find("upnp:\n  enabled: true") != std::string::npos,
              "Automatic service blocks were not exported");
        check(first.find("mqtt: true") != std::string::npos && first.find("mqtt_agent: true") != std::string::npos &&
              first.find("task_scheduler: true") != std::string::npos && first.find("grasp: true") != std::string::npos,
              "MQTTAgent dependencies were not selected");
        check(fs::is_regular_file(project / "components/mqtt/vendor/coreMQTT/source/core_mqtt.c") &&
              !fs::exists(project / "components/mqtt/tests") && !fs::exists(project / "components/mqtt_agent/tests"),
              "Private MQTT backend missing or its test workspace was exported");
        check(metadata.find("startup_hash.main/NetworkServices.cpp") != std::string::npos && metadata.find("mqtt_hash.components/mqtt/") != std::string::npos &&
              metadata.find("mqtt_agent_hash.components/mqtt_agent/") != std::string::npos, "Network/MQTT ownership missing");
        Options loaded;
        check(load_network_services_configuration(project, loaded) && loaded.ddns && loaded.upnp && loaded.ddns_auto_start && loaded.upnp_auto_start &&
              loaded.ddns_hostname == f.options.ddns_hostname && loaded.mqtt && loaded.mqtt_agent, "Network metadata did not round trip");
        put(project / "main/application.cpp", "Application stays\n"); put(project / "components/GeneratedUI/project.pb", "Authored bytes\n");
        put(project / ".creator/qemu/flash.bin", "Active QEMU bytes\n");
        put(f.options.source_root / "main/NetworkServices.cpp", "// Network worker v2\n");
        const auto upgrade = regenerate(f.options);
        check(get(project / "main/NetworkServices.cpp") == "// Network worker v2\n" &&
              get(upgrade.backup_directory / "files/main/NetworkServices.cpp") == "// Network worker v1\n",
              "Owned network worker failed protected upgrade");
        f.options.ddns_hostname = "kitchen.example.test"; f.options.upnp_device_name = "Kitchen & hall";
        regenerate(f.options);
        check(generated_yaml_fields(get(project / "espos.yaml")) == generated_yaml_fields(yaml(f.options)), "Regeneration kept stale network YAML settings");
        const auto before = snapshot(project);
        put(project / "main/NetworkServices.cpp", "// Customized worker\n");
        const auto custom = snapshot(project); fails([&] { regenerate(f.options); });
        check(snapshot(project) == custom, "Rejecting customized network worker changed project");
        put(project / "main/NetworkServices.cpp", "// Network worker v2\n");
        put(f.options.source_root / "components/mqtt/src/Mqtt.cpp", "// MQTT v2\n");
        regenerate(f.options); check(get(project / "components/mqtt/src/Mqtt.cpp") == "// MQTT v2\n", "Owned MQTT did not upgrade");
        put(project / "components/mqtt/src/Mqtt.cpp", "Private MQTT replacement\n");
        const auto private_mqtt = snapshot(project); fails([&] {regenerate(f.options);});
        check(snapshot(project) == private_mqtt, "Custom MQTT rejection mutated application");
        f.options.mqtt = f.options.mqtt_agent = false; f.options.ddns_auto_start = f.options.upnp_auto_start = false; f.options.wifi = false;
        regenerate(f.options);
        check(!fs::exists(project / "components/mqtt_agent/include/mqtt_agent/Agent.h") &&
              get(project / "components/mqtt/src/Mqtt.cpp") == "Private MQTT replacement\n", "MQTT deselection removed private code or retained owned agent");
        check(get(project / "main/application.cpp") == "Application stays\n" && get(project / "components/GeneratedUI/project.pb") == "Authored bytes\n" &&
              get(project / ".creator/qemu/flash.bin") == "Active QEMU bytes\n", "Network regeneration touched application/UI/QEMU assets");
        (void)before;
    }
    Fixture f; network_services_fixture(f);
    fs::remove(f.options.source_root / "main/NetworkServices.h");
    check(validate(f.options).find("NetworkServices.h") != std::string::npos, "Missing automatic service source passed preflight");
    // Old metadata remains caller-started until the user explicitly enables startup.
    put(f.root / "legacy/project.json", "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"ddns\":true,\"upnp\":true,\"core_mqtt_agent\":true}");
    Options old;
    check(load_network_services_configuration(f.root / "legacy", old) && !old.ddns_auto_start && !old.upnp_auto_start &&
          old.mqtt && old.mqtt_agent && !old.core_mqtt_agent, "Legacy network metadata migration changed automatic startup semantics");
    put(f.root / "legacy/project.json", "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"ddns\":false,\"upnp\":false}");
    old.ddns_auto_start = old.upnp_auto_start = false;
    check(load_network_services_configuration(f.root / "legacy", old) && !old.ddns && !old.upnp && old.ddns_auto_start && old.upnp_auto_start,
          "Unchecked legacy project flags must restore automatic defaults for first use");
    put(f.root / "legacy/project.json", "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"ddns\":false,\"upnp\":true}");
    check(load_network_services_configuration(f.root / "legacy", old) && !old.ddns && old.ddns_auto_start && old.upnp && !old.upnp_auto_start,
          "Mixed legacy project selections did not migrate startup independently");
}
void mqtt_connection_fixture(Fixture& f) {
    network_services_fixture(f);
    auto& o = f.options; o.ddns = o.upnp = false; o.mqtt_agent = true; o.mqtt_auto_start = true;
    o.mqtt_broker = "mqtt.example.test"; o.mqtt_username = "device";
    o.mqtt_password = "fixture-only-sensitive-value"; o.mqtt_password_provided = true;
    o.mqtt_ca_certificate = f.root / "public-ca.pem";
    put(o.mqtt_ca_certificate, "-----BEGIN CERTIFICATE-----\nAA==\n-----END CERTIFICATE-----\n");
    put(o.source_root / "main/MqttStartup.h", "// ESPOS_MQTT_STARTUP v1\n// manager API\n");
    put(o.source_root / "main/MqttStartup.cpp", "// ESPOS_MQTT_STARTUP v1\n// manager v1\n");
    put(o.source_root / "main/Startup.cpp", get(o.source_root / "main/Startup.cpp") + "// ESPOS_MQTT_STARTUP v1\n");
    put(o.source_root / "main/WifiStartup.h", "bool wifi_station_has_ip() noexcept;\n");
    put(o.source_root / "main/OOBE_AP.cpp", "bool wifi_station_has_ip() noexcept { return true; }\n");
    put(o.source_root / "components/sntp/CMakeLists.txt", "# system clock\n");
    put(o.source_root / "components/sntp/include/espos/Sntp.h", "// clock API\n");
    const auto parser = o.source_root / "tools/python/espos_config.py";
    put(parser, get(parser) + "\n# ESPOS_SNTP_CONFIGURATION v1\n");
}
void test_mqtt_configuration_secrets_and_protected_regeneration() {
    for (const auto profile : {Profile::Minimal, Profile::Full}) {
        Fixture f; mqtt_connection_fixture(f); auto& o = f.options; o.profile = profile;
        o.sntp = false; o.sntp_sync_on_startup = false; o.sntp_daily_sync = false; o.sntp_server = "time.custom.test";
        std::string progress;
        const auto result = generate(o, [&](const Progress& p) { progress += p.status; }); const auto project = result.project_directory;
        const fs::path secret = ".espos/secrets/mqtt-password.txt", cert = "config/mqtt-ca.pem";
        check(get(project / secret) == o.mqtt_password && get(project / cert) == get(o.mqtt_ca_certificate), "Password/CA project assets were not exported correctly");
        for (const auto* name : {"project.json", "espos.yaml", "README.md"})
            check(get(project / name).find(o.mqtt_password) == std::string::npos, "A password leaked into public project output");
        check(progress.find(o.mqtt_password) == std::string::npos && result.build_instructions.find(o.mqtt_password) == std::string::npos,
              "A password leaked through progress/instructions");
        check(get(project / "project.json").find(std::to_string(detail::content_fingerprint(o.mqtt_password))) == std::string::npos,
              "Project metadata contained a password-derived hash");
        check(get(project / ".gitignore").find("/.espos/secrets/") != std::string::npos &&
              get(project / ".gitignore").find("/.creator/regeneration-backups/") != std::string::npos,
              "Private credentials or their backups were not ignored");
        const auto fields = generated_yaml_fields(get(project / "espos.yaml"));
        check(fields.at("mqtt.enabled") == "true" && fields.at("mqtt.password_file") == "\".espos/secrets/mqtt-password.txt\"" &&
              fields.at("mqtt.ca_certificate") == "\"config/mqtt-ca.pem\"" && fields.at("sntp.enabled") == "true" &&
              fields.at("sntp.sync_on_startup") == "true" && fields.at("sntp.server") == "\"time.custom.test\"",
              "MQTT configuration lost portable references or clock dependencies");
        Options loaded; check(load_mqtt_configuration(project, loaded) && loaded.mqtt_password == o.mqtt_password &&
              !loaded.mqtt_password_provided && loaded.mqtt_ca_certificate == project / cert && loaded.mqtt_broker == o.mqtt_broker,
              "Project reload did not recover the private password and portable CA safely");
        put(project / "main/custom.cpp", "Application bytes\n"); put(project / ".creator/qemu/flash.bin", "QEMU bytes\n");
        o.mqtt_password.clear(); o.mqtt_password_provided = false; o.mqtt_retry_seconds = 11;
        regenerate(o); check(get(project / secret) == "fixture-only-sensitive-value", "Unrelated regeneration cleared a stored password");
        check(generated_yaml_fields(get(project / "espos.yaml")) == generated_yaml_fields(yaml(o)), "MQTT regeneration retained stale nonsecret YAML");
        o.mqtt_password = "replacement-secret"; o.mqtt_password_provided = true;
        const auto replaced = regenerate(o);
        check(get(project / secret) == o.mqtt_password && get(replaced.backup_directory / "files" / secret) == "fixture-only-sensitive-value",
              "Explicit password replacement lacked an exact private backup");
        const auto before = snapshot(project); o.mqtt_password = "rollback-secret";
        fails([&] { regenerate(o, [&](const Progress& p) { if (p.status == "Updating " + secret.generic_string()) throw std::runtime_error("Injected transaction stop"); }); });
        check(snapshot(project) == before, "Password transaction failure failed to restore exact project bytes");
        o.mqtt_password.clear(); regenerate(o); check(get(project / secret).empty(), "Explicit blank did not clear the password");
        o.mqtt_password_provided = false;
        put(project / cert, "-----BEGIN CERTIFICATE-----\nAQ==\n-----END CERTIFICATE-----\n");
        const auto custom_cert = snapshot(project); fails([&] { regenerate(o); });
        check(snapshot(project) == custom_cert, "Custom CA rejection changed project files");
        o.mqtt_ca_certificate = project / cert; regenerate(o);
        o.mqtt_auto_start = false; o.mqtt_password = "prepared-before-start"; o.mqtt_password_provided = true;
        regenerate(o);
        check(fs::is_regular_file(project / cert) && get(project / secret) == o.mqtt_password,
              "Manual setup discarded the bundled CA or explicitly prepared password");
        o.mqtt_password_provided = false; o.mqtt_password.clear(); o.mqtt_retry_seconds = 13;
        regenerate(o);
        check(fs::is_regular_file(project / cert) && get(project / secret) == "prepared-before-start",
              "Unrelated manual regeneration lost prepared connection assets");
        o.mqtt_auto_start = true; regenerate(o);
        check(get(project / secret) == "prepared-before-start" && fs::is_regular_file(project / cert),
              "Re-enabling automatic startup lost the prepared CA/password");
        o.mqtt_auto_start = false; o.mqtt_password_provided = true; o.mqtt_password.clear();
        regenerate(o); check(get(project / secret).empty(), "Manual explicit password clear was ignored");
        check(get(project / "main/custom.cpp") == "Application bytes\n" && get(project / ".creator/qemu/flash.bin") == "QEMU bytes\n",
              "MQTT configuration changed authored code or active QEMU state");
    }
    Fixture legacy; mqtt_connection_fixture(legacy);
    put(legacy.root / "legacy/project.json", "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"mqtt_agent\":true}");
    Options loaded;
    check(load_mqtt_configuration(legacy.root / "legacy", loaded) && !loaded.mqtt_auto_start, "Old selected Agent must remain manual");
    put(legacy.root / "legacy/project.json", "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"mqtt_agent\":false}");
    check(load_mqtt_configuration(legacy.root / "legacy", loaded) && loaded.mqtt_auto_start, "Old unchecked Agent must retain automatic first-use default");
    fs::remove(legacy.options.source_root / "main/MqttStartup.h");
    check(validate(legacy.options).find("MqttStartup.h") != std::string::npos, "Incomplete automatic MQTT source passed preflight");
    Fixture prepared; prepared.options.mqtt_password = "private-before-libraries"; prepared.options.mqtt_password_provided = true;
    const auto project = generate(prepared.options).project_directory;
    check(get(project / ".espos/secrets/mqtt-password.txt") == prepared.options.mqtt_password &&
          get(project / ".gitignore").find("/.espos/secrets/") != std::string::npos,
          "Explicit password preparation without libraries failed to write an ignored private file");
}
}  // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 2 && std::string(argv[1]) == "--submodules") {
            test_submodule_export_and_regeneration();
            test_pinned_vendor_rejects_git_metadata();
            std::cout << "Submodule source exports, Git metadata exclusion and content-based regeneration passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--native-idf") {
            test_native_idf_export();
            test_full_generic_flash_defaults();
            test_full_generic_flash_legacy_migration();
            test_full_generic_flash_custom_and_rollback_safety();
            test_native_idf_legacy_migration();
            test_native_idf_custom_integration_rejection();
            test_native_idf_migration_rollback();
            std::cout << "Native ESP-IDF export, safe legacy migration, exact backups and transactional rollback passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--lvgl-display") {
            test_lvgl_display_export_and_legacy_migration();
            test_lvgl_psram_buffer_generation();
            test_advance7_restores_octal_psram_from_custom_quad_cache();
            test_custom_psram_mode_preserves_panel_geometry();
            test_p4_caller_framebuffer_generation();
            test_lvgl_display_custom_and_source_preflight();
            std::cout << "LVGL display presets, native exports, legacy migration, FAT and customization protection passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--locked-build") {
            test_regeneration_keeps_open_ide_directory_handles();
            test_regeneration_partial_cache_backup_rolls_back();
            test_regeneration_refuses_locked_cache_file_without_mutation();
            test_regeneration_preserves_concurrent_new_cache_file();
            test_regeneration_rejects_nested_cache_reparse_points();
            std::cout << "Open IDE cache invalidation, exact rollback, concurrent-file safety and reparse-point protection passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--sntp") {
            test_sntp_profiles_manual_mode_and_round_trip(); test_sntp_pristine_migration_and_custom_preflight(); test_sntp_source_wifi_readiness_preflight();
            std::cout << "Native SNTP profiles, dependencies, settings persistence and safe migrations passed.\n"; return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--boot-screen") {
            test_boot_branding_round_trip_and_assets();
            test_boot_branding_legacy_migration_and_custom_preflight();
            std::cout << "Boot branding portability, asset backups, defaults and migration preflight passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--startup") {
            test_boot_screen_export_and_owned_upgrade();
            test_lvgl_memory_pool_export_and_upgrade();
            test_boot_screen_prior_aspect_migration();
            test_boot_screen_custom_wiring_and_validation();
            test_aspect_startup_export_and_owned_upgrades();
            test_aspect_startup_pristine_legacy_and_authored_ui();
            test_aspect_startup_pre_shared_keyboard_migration();
            test_graphical_pre_shared_keyboard_migration();
            test_aspect_startup_dependency_validation();
            test_aspect_startup_fresh_authored_ui_adapter();
            test_pinned_keyboard_package_export_and_regeneration();
            std::cout << "Aspect startup export, readiness integration, owned/pristine upgrades and customization preservation passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--wifi-setup") {
            test_graphical_wifi_generation_and_regeneration();
            test_graphical_wifi_feature_matrix();
            test_graphical_wifi_enable_disable_cleanup();
            std::cout << "Graphical Wi-Fi feature matrix, migration, managed cleanup and UI/settings preservation passed.\n";
            return 0;
        }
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
            test_fat_p4_defaults();
            std::cout << "Configured FAT generation, regeneration, host content, defaults and partition preservation checks passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--esphome-api") {
            test_esphome_api_selection_and_safe_upgrades();
            std::cout << "ESPHome API selection, dependencies, exports and protected regeneration passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--discovery") {
            test_discovery_libraries_generation_and_safe_upgrades();
            std::cout << "DDNS/UPnP selection, allocator independence, protected upgrades and removal passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--network-services") {
            test_network_setup_and_mqtt_owned_exports();
            std::cout << "Network settings, legacy migration, MQTT dependencies and protected regeneration passed.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--mqtt-configuration") {
            test_mqtt_configuration_secrets_and_protected_regeneration();
            std::cout << "MQTT setup, private secrets, clock dependency, redaction and transaction protection passed.\n";
            return 0;
        }
        test_submodule_export_and_regeneration();
        test_pinned_vendor_rejects_git_metadata();
        test_validation();
        test_processor_catalog_and_export_matrix();
        test_minimal_export();
        test_full_wifi_export();
        test_generic_s3();
        test_lvgl_s3_export_and_regeneration();
        test_native_idf_export();
        test_full_generic_flash_defaults();
        test_full_generic_flash_legacy_migration();
        test_full_generic_flash_custom_and_rollback_safety();

        test_cancel_and_failed_callback();
        test_source_links();
        test_destination_created_during_export();
        test_unknown_source_version();
        test_regeneration_preserves_code_and_yaml();
        test_regeneration_native_target_and_build_state();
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
        test_esphome_api_selection_and_safe_upgrades();
        test_regeneration_rejects_unsupported_yaml_without_changing_files();
        std::cout << "Generator validation, export, regeneration, feature, portability, preservation and cancellation tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Generator test failed: " << error.what() << '\n';
        return 1;
    }
}

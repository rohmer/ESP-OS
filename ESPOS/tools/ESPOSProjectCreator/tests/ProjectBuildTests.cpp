#include "ProjectBuild.h"
#include "QemuRunner.h"
#include "FatConfiguration.h"
#include "BootScreenConfiguration.h"
#include "BootScreenTestPng.h"
#include "SntpConfiguration.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include "LvglConfiguration.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace espos::creator;
namespace {
#ifdef _WIN32
const std::string suffix = ".exe";
#else
const std::string suffix;
#endif
void check(bool condition, const char* error) { if (!condition) throw std::runtime_error(error); }
void put(const fs::path& path, const std::string& value) { fs::create_directories(path.parent_path()); std::ofstream output(path, std::ios::binary); output << value; check(output.good(), "Cannot create fixture"); }
template<class Action> void fails(Action action) { bool failed = false; try { action(); } catch (const std::exception&) { failed = true; } check(failed, "Invalid build request was accepted"); }
bool contains(const std::vector<std::string>& arguments, const std::string& value) { return std::find(arguments.begin(), arguments.end(), value) != arguments.end(); }

struct UnsetEnvironment {
#ifdef _WIN32
    std::wstring name, original;
    explicit UnsetEnvironment(const char* key) : name(fs::path(key).wstring()) {
        const auto length = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
        if (length) {
            original.resize(length);
            GetEnvironmentVariableW(name.c_str(), original.data(), length);
            original.resize(length - 1);
        }
        SetEnvironmentVariableW(name.c_str(), nullptr);
    }
    ~UnsetEnvironment() { SetEnvironmentVariableW(name.c_str(), original.empty() ? nullptr : original.c_str()); }
#else
    std::string name, original;
    bool existed = false;
    explicit UnsetEnvironment(const char* key) : name(key) {
        if (const auto value = std::getenv(key)) { original = value; existed = true; }
        unsetenv(key);
    }
    ~UnsetEnvironment() { if (existed) setenv(name.c_str(), original.c_str(), 1); else unsetenv(name.c_str()); }
#endif
};

struct Fixture {
    fs::path temporary = fs::canonical(fs::temp_directory_path());
    fs::path root = temporary / (".espos-build-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    BuildRequest request;
    Fixture() {
        check(fs::create_directory(root), "Fixture must be new");
        request.project_directory = root / "project";
        request.options.project_name = "my-project";
        request.options.board = Board::GenericS3;
        request.tools.cmake_executable = root / ("bin/cmake" + suffix);
        request.tools.idf_path = root / "sdk";
#ifdef _WIN32
        request.tools.idf_python = root / "installation/tools/python/v6.1/venv/Scripts/python.exe";
#else
        request.tools.idf_python = root / "installation/tools/python/v6.1/venv/bin/python";
#endif
        for (const auto& path : {request.tools.cmake_executable, request.tools.idf_python}) put(path, "fixture\n");
        put(request.tools.idf_path / "tools/cmake/project.cmake", "# fixture\n");
        put(request.tools.idf_path / "tools/cmake/version.cmake", "set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\nset(IDF_VERSION_PATCH 0)\n");
        put(request.tools.idf_path / "tools/idf.py", "# fixture\n");
        put(request.project_directory / "CMakeLists.txt", "project(my-project)\n");
        put(request.tools.idf_path / "tools/tools.json", R"({"tools":[
{"name":"xtensa-esp-elf","versions":[{"name":"fixture-version","status":"recommended"}],"export_paths":[["xtensa-esp-elf","bin"]]},
{"name":"riscv32-esp-elf","versions":[{"name":"fixture-version","status":"recommended"}],"export_paths":[["riscv32-esp-elf","bin"]]},
{"name":"ninja","versions":[{"name":"fixture-version","status":"recommended"}],"export_paths":[[""]]},
{"name":"esp-rom-elfs","versions":[{"name":"fixture-version","status":"recommended"}],"export_paths":[[""]],"export_vars":{"ESP_ROM_ELF_DIR":"${TOOL_PATH}/"}}
]})");
        for (const auto& processor : supported_targets()) {
            const std::string compiler = processor.compiler;
            const auto directory = compiler.rfind("riscv", 0) == 0
                ? "installation/tools/riscv32-esp-elf/fixture-version/riscv32-esp-elf/bin"
                : "installation/tools/xtensa-esp-elf/fixture-version/xtensa-esp-elf/bin";
            put(root / directory / (compiler + suffix), "fixture\n");
        }
        put(root / ("installation/tools/ninja/fixture-version/ninja" + suffix), "fixture\n");
        fs::create_directories(root / "installation/tools/esp-rom-elfs/fixture-version");
        request.options.mqtt_auto_start = false;
        metadata();
    }
    void metadata(bool legacy = false) {
        const auto& options = request.options;
        const auto target = target_info(options.board).id;
        put(request.project_directory / "project.json", "{\"format\":1,\"generator\":\"ESPOS Project Creator\",\"name\":\"" + options.project_name + "\",\"target\":\"" + target
            + "\",\"profile\":\"" + (options.profile == Profile::Minimal ? "minimal" : "full") + "\",\"wifi\":" + (options.wifi ? "true" : "false")
            + ",\"lvgl\":" + (options.lvgl ? "true" : "false") + (legacy ? "" : std::string(",\"build_system\":\"esp-idf\",\"core_mqtt\":") + (options.core_mqtt || options.core_mqtt_agent ? "true" : "false")
                + ",\"core_mqtt_agent\":" + (options.core_mqtt_agent ? "true" : "false")
                + ",\"core_sntp\":" + (options.core_sntp ? "true" : "false")
                + ",\"core_json\":" + (options.core_json ? "true" : "false")
                + ",\"core_pkcs11\":" + (options.core_pkcs11 ? "true" : "false")
                + ",\"task_scheduler\":" + (options.task_scheduler || options.profile == Profile::Full || options.sntp || options.mqtt_agent ? "true" : "false")
                + ",\"grasp\":" + (options.grasp || options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || options.esphome_api || options.upnp || options.lvgl || options.sntp || options.mqtt || options.mqtt_agent ? "true" : "false")
                + ",\"vault\":" + (options.vault ? "true" : "false")
                + ",\"amqp\":" + (options.amqp ? "true" : "false")
                + ",\"coap\":" + (options.coap ? "true" : "false")
                + ",\"dds\":" + (options.dds ? "true" : "false")
                + ",\"lwm2m\":" + (options.lwm2m ? "true" : "false")
                  + ",\"websocket\":" + (options.websocket ? "true" : "false")
                  + ",\"esphome_api\":" + (options.esphome_api ? "true" : "false")
                  + ",\"mqtt\":" + (options.mqtt || options.mqtt_agent ? "true" : "false")
                  + ",\"mqtt_agent\":" + (options.mqtt_agent ? "true" : "false")
                  + ",\"ddns\":" + (options.ddns ? "true" : "false")
                  + ",\"upnp\":" + (options.upnp ? "true" : "false")
                  + ",\"fat_filesystem\":" + (options.fat_filesystem ? "true" : "false")
                  + ",\"sntp\":" + (options.sntp ? "true" : "false")
                + ",\"trace_enabled\":" + (options.trace_enabled ? "true" : "false")
                + ",\"trace_stream\":" + (options.trace_enabled && options.trace_stream ? "true" : "false")
                + ",\"trace_buffer_events\":" + std::to_string(options.trace_buffer_events) + detail::fat_metadata(options) + detail::sntp_metadata(options) + detail::network_services_metadata(options) + detail::mqtt_metadata(options) + detail::lvgl_metadata(options)) + "}\n");
        put(request.project_directory / "CMakePresets.json", std::string("{\"configurePresets\":[{\"name\":\"espos\",\"cacheVariables\":{\"IDF_TARGET\":\"") + target + "\"}}]}\n");
    }
    ~Fixture() {
        try { if (fs::weakly_canonical(root).parent_path() == temporary && root.filename().u8string().rfind(".espos-build-tests-", 0) == 0) fs::remove_all(root); } catch (...) {}
    }
};

void test_optional_library_build_validation() {
    Fixture fixture;
    fixture.request.options.ddns_auto_start = fixture.request.options.upnp_auto_start = false;
    fixture.metadata(true);
    check(validate_build(fixture.request).empty(), "Legacy metadata must default optional libraries to disabled");
    for (auto field : {&Options::core_mqtt, &Options::core_mqtt_agent, &Options::mqtt, &Options::mqtt_agent, &Options::core_sntp, &Options::core_json, &Options::core_pkcs11,
                       &Options::task_scheduler, &Options::vault, &Options::amqp, &Options::coap, &Options::dds, &Options::lwm2m, &Options::websocket, &Options::esphome_api, &Options::ddns, &Options::upnp, &Options::fat_filesystem}) {
        fixture.request.options.*field = true;
        check(validate_build(fixture.request).find("library settings") != std::string::npos, "Changing a library must require regeneration");
        fixture.metadata();
        check(validate_build(fixture.request).empty(), "Matching optional library metadata should build");
        fixture.request.options.*field = false;
        check(validate_build(fixture.request).find("library settings") != std::string::npos, "Disabling a library must require regeneration");
        fixture.metadata();
    }
    fixture.request.options.core_mqtt_agent = true;
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "MQTT Agent dependency metadata must accept implicit MQTT");
    fixture.request.options.core_mqtt_agent = false;
    fixture.request.options.grasp = false;
    fixture.metadata(true);
    check(validate_build(fixture.request).find("library settings") != std::string::npos, "Legacy projects included Grasp; disabling it needs regeneration");
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "Explicit Grasp-off metadata must build");
    for (auto dependent : {&Options::vault, &Options::amqp, &Options::coap, &Options::dds, &Options::lwm2m, &Options::websocket, &Options::esphome_api}) {
        fixture.request.options.*dependent = true;
        fixture.metadata();
        check(validate_build(fixture.request).empty(), "Dependent libraries must accept effective Grasp metadata");
        fixture.request.options.*dependent = false;
    }
    fixture.request.options.profile = Profile::Full;
    fixture.request.options.grasp = true;
    fixture.metadata(true);
    check(validate_build(fixture.request).empty(), "Legacy full projects included Task Scheduler");
    fixture.request.options.grasp = false;
    fixture.request.options.lvgl = true;
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "LVGL must record effective Grasp and full Task Scheduler dependencies");
}

void test_boot_screen_build_validation() {
    Fixture fixture; auto& options = fixture.request.options;
    check(validate_project_settings(fixture.request).empty(), "Legacy default branding must build");
    options.boot_title = "Acme Console";
    check(validate_project_settings(fixture.request).find("boot screen settings") != std::string::npos, "Changed title must require regeneration");
    const auto metadata = [&] {
        fixture.metadata();
        std::ifstream input(fixture.request.project_directory / "project.json", std::ios::binary);
        std::string value{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        input.close(); value.erase(value.rfind('}'));
        value += detail::boot_metadata(options);
        if (!options.boot_logo.empty()) {
            std::ifstream logo(options.boot_logo, std::ios::binary);
            const std::string bytes{std::istreambuf_iterator<char>(logo), std::istreambuf_iterator<char>()};
            put(fixture.request.project_directory / detail::boot_logo_asset, bytes);
            value += ",\"boot_logo_hash\":\"" + std::to_string(detail::content_fingerprint(bytes)) + "\"";
        }
        put(fixture.request.project_directory / "project.json", value + "}\n");
    };
    metadata(); check(validate_project_settings(fixture.request).empty(), "Matching title rejected");
    for (const auto& color : detail::boot_colors) {
        options.*color.member = "#123456";
        check(validate_project_settings(fixture.request).find("boot screen settings") != std::string::npos, "Changed color must require regeneration");
        metadata(); check(validate_project_settings(fixture.request).empty(), "Matching color rejected");
    }
    options.boot_logo = fixture.root / "external logo.png"; put(options.boot_logo, boot_test::png());
    check(validate_project_settings(fixture.request).find("boot screen settings") != std::string::npos, "Selecting logo must require regeneration");
    metadata(); check(validate_project_settings(fixture.request).empty(), "Identical external and portable logo contents rejected");
    options.boot_logo = fixture.request.project_directory / detail::boot_logo_asset;
    check(validate_project_settings(fixture.request).empty(), "Reloaded project logo path must match external original by content");
    options.boot_logo = fixture.root / "external logo.png"; put(options.boot_logo, boot_test::png(2, 1, 32));
    check(validate_project_settings(fixture.request).find("logo content") != std::string::npos, "Modified host logo must require regeneration");
    metadata(); check(validate_project_settings(fixture.request).empty(), "Regenerated logo contents rejected");
    put(fixture.request.project_directory / detail::boot_logo_asset, boot_test::png(2, 1, 16));
    check(validate_project_settings(fixture.request).find("logo content") != std::string::npos, "Modified project logo must require regeneration");
    options.boot_logo.clear();
    check(validate_project_settings(fixture.request).find("boot screen settings") != std::string::npos, "Removing logo must require regeneration");
    metadata(); check(validate_project_settings(fixture.request).empty(), "No-logo branding rejected");
    options.boot_title.clear(); check(!validate_project_settings(fixture.request).empty(), "Invalid title accepted before build");
}

void test_sntp_build_validation() {
    Fixture fixture; auto& options = fixture.request.options;
    options.sntp = true; options.wifi = true; options.task_scheduler = false; options.grasp = false;
    check(!validate_project_settings(fixture.request).empty(), "Enabling native SNTP must require regeneration");
    fixture.metadata(); check(validate_project_settings(fixture.request).empty(), "Matching automatic SNTP settings rejected");
    options.sntp_server = "time.example.org";
    check(validate_project_settings(fixture.request).find("SNTP settings") != std::string::npos, "Changing SNTP server must require regeneration");
    fixture.metadata(); options.sntp_timeout_ms = 30000;
    check(validate_project_settings(fixture.request).find("SNTP settings") != std::string::npos, "Changing SNTP timeout must require regeneration");
    fixture.metadata(); options.sntp_sync_on_startup = false;
    check(validate_project_settings(fixture.request).find("SNTP settings") != std::string::npos, "Changing startup synchronization must require regeneration");
    fixture.metadata(); options.sntp_daily_sync = false;
    check(validate_project_settings(fixture.request).find("SNTP settings") != std::string::npos, "Changing daily synchronization must require regeneration");
    options.wifi = false; options.board = Board::GenericH2; fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Manual/Ethernet SNTP mode rejected on H2");
    options.sntp_server = "http://time.example.org";
    check(!validate_project_settings(fixture.request).empty(), "Invalid SNTP server accepted for build");
    options.sntp_server = "pool.ntp.org"; options.sntp = false; options.core_sntp = true; fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Protocol-only coreSNTP unexpectedly required Wi-Fi or managed service");
}

void test_lvgl_display_build_validation() {
    Fixture fixture;
    auto& options = fixture.request.options;
    options.profile = Profile::Full; options.lvgl = true;
    fixture.metadata(true);
    check(validate_project_settings(fixture.request).empty(), "Legacy LVGL metadata must accept the original display defaults");
    options.lvgl_rotation = 90;
    check(validate_project_settings(fixture.request).find("LVGL display settings") != std::string::npos,
          "Changing legacy display settings must require regeneration");
    fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Matching versioned display metadata was rejected");
    for (const auto member : {&Options::lvgl_width, &Options::lvgl_height, &Options::lvgl_buffer_lines}) {
        const auto original = options.*member;
        options.*member = original + 1;
        check(validate_project_settings(fixture.request).find("LVGL display settings") != std::string::npos,
              "Changing display geometry or buffers did not require regeneration");
        options.*member = original;
    }
    options.lvgl_double_buffer = true;
    check(validate_project_settings(fixture.request).find("LVGL display settings") != std::string::npos, "Changing buffer count did not require regeneration");
    fixture.metadata(); options.lvgl_board = "custom";
    check(validate_project_settings(fixture.request).find("LVGL display settings") != std::string::npos, "Changing the display port did not require regeneration");
    options.lvgl_draw_buffers_in_psram = true;
    fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Matching PSRAM buffer metadata was rejected");
    options.lvgl_draw_buffers_in_psram = false;
    check(validate_project_settings(fixture.request).find("LVGL display settings") != std::string::npos,
          "Changing draw-buffer memory must require regeneration");
    options.lvgl_board = "crowpanel_advance_7_s3"; options.lvgl_width = 800; options.lvgl_height = 480;
    options.lvgl_buffer_lines = 40; fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Matching Advance7 settings rejected for S3");
    options.board = Board::CrowPanelP4; fixture.metadata();
    check(!validate_project_settings(fixture.request).empty(), "Advance7 display accepted on the P4 processor");
    options.lvgl = false; fixture.metadata(); options.lvgl_rotation = 180; options.lvgl_width = 900;
    check(validate_project_settings(fixture.request).empty(), "Dormant display preferences must not invalidate a headless build");
    options.lvgl_width = 0; check(!validate_project_settings(fixture.request).empty(), "Invalid dormant display dimensions were accepted");
}

void test_fat_storage_build_validation() {
    Fixture fixture;
    auto& options = fixture.request.options;
    options.fat_filesystem = true;
    options.fat_backend = FatStorage::InternalFlash;
    fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Matching internal FAT settings should build");
    options.fat_partition_label = "files";
    check(validate_project_settings(fixture.request).find("FAT storage settings") != std::string::npos,
          "Changed FAT label must require regeneration");
    fixture.metadata();
    options.fat_partition_size_kib = 768;
    check(validate_project_settings(fixture.request).find("FAT storage settings") != std::string::npos,
          "Changed FAT size must require regeneration");
    fixture.metadata();
    options.fat_sdspi_host = 3;
    check(validate_project_settings(fixture.request).empty(), "Inactive storage settings should not require regeneration");
    options.fat_content_directory = fixture.root;
    check(validate_project_settings(fixture.request).find("FAT storage settings") != std::string::npos,
          "Changed FAT content directory must require regeneration");
    options.fat_backend = FatStorage::Sdmmc;
    options.fat_sdmmc_clk = 4; options.fat_sdmmc_cmd = 5; options.fat_sdmmc_d0 = 6;
    fixture.metadata();
    check(validate_project_settings(fixture.request).empty(), "Matching SDMMC settings should build");
    options.fat_sdmmc_clk = 7;
    check(validate_project_settings(fixture.request).find("FAT storage settings") != std::string::npos,
          "Changed active SD pin must require regeneration");
    fixture.metadata();
    options.fat_sdmmc_d1 = 8;
    check(validate_project_settings(fixture.request).empty(), "Inactive four-bit SD pin should not affect one-bit build");
    options.fat_mount_path = "/newfat";
    check(validate_project_settings(fixture.request).find("FAT storage settings") != std::string::npos,
          "Changed FAT mount path must require regeneration");
}

void test_native_pipeline() {
    Fixture fixture;
    check(validate_build(fixture.request).empty(), "Native fixture should validate");
    const auto commands = plan_build(fixture.request);
    check(commands.size() == 3, "Native build should prepare, configure and build");
    check(commands[0].executable == fixture.request.tools.idf_python, "Preparation should use the selected IDF Python");
    check(commands[0].arguments[0] == "-c" && commands[0].arguments[1].find("PyYAML==6.0.3") != std::string::npos, "Missing conditional YAML preparation");
    check(commands[1].arguments == std::vector<std::string>({"--preset", "espos", "-DPYTHON=" + fixture.request.tools.idf_python.generic_u8string()}), "Native configure command is wrong");
    check(commands[2].arguments == std::vector<std::string>({"--build", "--preset", "espos", "--parallel", "4"}), "Native build command is wrong");
    for (const auto& command : commands) {
        check(command.working_directory == fixture.request.project_directory, "Wrong build working directory");
        check(command.environment.at("IDF_PATH") == fixture.request.tools.idf_path.u8string(), "Native IDF environment missing");
        check(command.environment.at("IDF_TARGET") == "esp32s3", "Wrong target environment");
        check(command.environment.at("PATH").find("xtensa-esp-elf") != std::string::npos, "IDF compiler was not exported");
        check(command.environment.at("PATH").find("ninja") != std::string::npos, "Ninja was not exported");
        check(command.environment.at("ESP_ROM_ELF_DIR").find("${TOOL_PATH}") == std::string::npos, "SDK export variable was not expanded");
        check(!contains(command.arguments, "flash"), "Build must not upload");
        check(command.environment.at("IDF_PYTHON_CHECK_CONSTRAINTS") == "1", "Native builds must keep dependency checks enabled");
    }
    fixture.request.upload = true;
    check(!validate_build(fixture.request).empty(), "Upload must require an explicit port");
    fixture.request.serial_port = "COM12";
    const auto upload = plan_build(fixture.request);
    check(upload.size() == 4, "Native upload must build first");
    check(upload.back().executable == fixture.request.tools.cmake_executable, "Native upload should reuse CMake's build preset");
    check(upload.back().arguments == std::vector<std::string>({"--build", "--preset", "espos", "--target", "flash"}), "Native upload does not reuse the built project");
    check(upload.back().environment.at("ESPPORT") == "COM12", "Native upload must pass the selected port to IDF's flash target");
}

void test_trace_build_validation() {
    Fixture fixture;
    fixture.metadata(true);
    check(validate_build(fixture.request).empty(), "Older projects must default recorder to disabled");
    fixture.request.options.trace_enabled = true;
    check(validate_build(fixture.request).find("trace settings") != std::string::npos, "Enabling recorder must require regeneration");
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "Matching recorder configuration should build");
    fixture.request.options.trace_buffer_events = 2048;
    check(validate_build(fixture.request).find("trace settings") != std::string::npos, "Changed ring size must require regeneration");
    fixture.metadata();
    fixture.request.options.trace_stream = true;
    check(validate_build(fixture.request).find("trace settings") != std::string::npos, "Changed streaming mode must require regeneration");
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "Matching streaming configuration should build");
}

void test_native_keyboard_dependency_preparation() {
    Fixture fixture;
    fixture.request.options.profile = Profile::Full;
    fixture.request.options.lvgl = false;
    fixture.metadata();
    put(fixture.request.project_directory / "tools/advanced_keyboard_dependency.cmake", "# explicit pinned dependency bridge\n");
    put(fixture.request.project_directory / "espos.yaml", "espos:\n  profile: full\nlvgl:\n  enabled: false\n");
    const auto commands = plan_build(fixture.request);
    check(commands.size() == 3, "Dependency preparation must retain the native prepare/configure/build stages");
    check(commands.front().executable == fixture.request.tools.idf_python &&
          commands.front().working_directory == fixture.request.project_directory,
          "Dependency preparation must use the selected Python in the generated project");
    const auto& prepare = commands.front().arguments;
    check(prepare.size() == 2 && prepare.front() == "-c", "Native preparation must use explicit Python argv");
    const auto& script = prepare[1];
    const auto gate = script.find("if dependency_bridge.is_file():");
    const auto configuration = script.find("document = yaml.safe_load(stream)");
    const auto bootstrap = script.find("subprocess.check_call([sys.executable, str(setup)");
    check(gate != std::string::npos && configuration != std::string::npos && bootstrap != std::string::npos &&
          configuration > gate && bootstrap > configuration,
          "Only modern projects should parse their actual YAML before initializing the pinned dependency");
    check(script.find("profile == \"full\" or lvgl_enabled is True") != std::string::npos &&
          script.find("type(lvgl_enabled) is not bool") != std::string::npos &&
          script.find("profile not in (\"minimal\", \"full\")") != std::string::npos,
          "Dependency preparation must validate Full/LVGL selection rather than guessing from malformed settings");
    check(script.find("\"setup_advanced_keyboard.py\"") != std::string::npos &&
          script.find("\"advanced-keyboard.lock.json\"") != std::string::npos &&
          script.find("\"--project-root\", str(project_root), \"--kind\", \"espos\", \"--init\"") != std::string::npos,
          "Native builds must invoke the project's canonical pinned dependency installer");
    check(commands[1].executable == fixture.request.tools.cmake_executable &&
          contains(commands[1].arguments, "--preset") && contains(commands[1].arguments, "espos"),
          "Pinned dependency preparation must finish before native CMake configuration");
}

void test_mismatch_and_invalid_input() {
    Fixture fixture;
    fixture.request.options.wifi = true;
    fails([&] { plan_build(fixture.request); });
    fixture.request.options.wifi = false;
    fixture.request.options.board = Board::CrowPanelP4;
    fails([&] { plan_build(fixture.request); });
    fixture.request.options.board = Board::GenericS3;
    fixture.request.tools.cmake_executable = fixture.root / "missing-cmake";
    check(!validate_build(fixture.request).empty(), "Missing CMake should be reported");
    fixture.request.tools.cmake_executable = fixture.root / ("bin/cmake" + suffix);
    put(fixture.request.project_directory / "project.json", "{\"format\":1,\"format\":1}");
    fails([&] { plan_build(fixture.request); });
    fixture.metadata();
    put(fixture.request.project_directory / "CMakePresets.json", "{\"configurePresets\":[{\"name\":\"espos\",\"cacheVariables\":{\"IDF_TARGET\":\"esp32p4\"}}]}");
    check(!validate_build(fixture.request).empty(), "Wrong preset target must be refused");
    fixture.metadata();
    fixture.request.serial_port = "COM1\nflash";
    check(!validate_build(fixture.request).empty(), "Malformed serial port must be refused");
}

void test_network_settings_require_regeneration() {
    Fixture f;
    f.request.options.upnp = true; f.request.options.wifi = true;
    f.metadata(); check(validate_build(f.request).empty(), "Matching UPnP setup did not build");
    f.request.options.upnp_device_name = "Kitchen";
    check(validate_build(f.request).find("network service settings") != std::string::npos, "Changing UPnP name did not require regeneration");
    f.metadata(); check(validate_build(f.request).empty(), "Matching updated UPnP name rejected");
    f.request.options.upnp_auto_start = false;
    check(validate_build(f.request).find("network service settings") != std::string::npos, "Changing automatic startup did not require regeneration");
    f.metadata(); check(validate_build(f.request).empty(), "Caller-started UPnP did not build");
    f.request.options.ddns = true; f.request.options.ddns_auto_start = false;
    f.request.options.ddns_server = "192.0.2.53"; f.request.options.ddns_zone = "example.test"; f.request.options.ddns_hostname = "office.example.test";
    f.metadata(); check(validate_build(f.request).empty(), "Caller-started DDNS did not build");
    f.request.options.ddns_refresh_seconds = 120;
    check(validate_build(f.request).find("network service settings") != std::string::npos, "Changing DNS timing did not require regeneration");
}

void test_discovery_and_crowpanel_environment() {
    Fixture fixture;
    auto configured = discover_build_tools(fixture.root, fixture.request.tools);
    check(configured.idf_path == fixture.request.tools.idf_path && configured.idf_python == fixture.request.tools.idf_python, "Explicit SDK paths were changed");
    check(configured.cmake_executable == fixture.request.tools.cmake_executable, "Explicit CMake path was changed");
    fixture.request.options.board = Board::CrowPanelP4;
    fixture.request.options.profile = Profile::Full;
    fixture.request.options.lvgl = true;
    fixture.metadata();
    const auto commands = plan_build(fixture.request);
    check(commands[1].environment.at("IDF_TARGET") == "esp32p4", "P4 target environment missing");
    check(commands[1].environment.at("IDF_COMPONENT_MANAGER") == "1", "The CrowPanel display dependencies require the component manager");
    check(commands[1].environment.at("IDF_TOOLS_PATH") == (fixture.root / "installation").u8string(), "SDK tool root was not inferred from the Python environment");
}

void test_nested_native_sdk_discovery() {
    Fixture fixture;
    auto configured = fixture.request.tools;
    const auto container = fixture.root / "installer";
    const auto nested = container / "v6.1/esp-idf/v6.1/esp-idf";
    fs::create_directories(nested);
    fs::copy(configured.idf_path, nested, fs::copy_options::recursive);
    configured.idf_path = container;
    auto found = discover_build_tools({}, configured);
    check(found.idf_path == nested, "A saved versioned installer container did not find its native SDK");
    check(found.idf_python == configured.idf_python && found.cmake_executable == configured.cmake_executable,
          "SDK discovery changed explicitly selected native tools");
    auto request = fixture.request;
    request.tools = found;
    check(validate_build(request).empty(), "The discovered native SDK did not use its official tool installation");

    configured.idf_path = fixture.root / "missing-sdk";
    check(discover_build_tools({}, configured).idf_path == configured.idf_path,
          "An invalid explicit SDK selection was silently replaced by an unrelated installation");

    const auto unrelated = fixture.root / "unrelated";
    fs::create_directories(unrelated / "components/esp-idf");
    fs::copy(nested, unrelated / "components/esp-idf", fs::copy_options::recursive);
    configured.idf_path = unrelated;
    check(discover_build_tools({}, configured).idf_path == unrelated,
          "SDK discovery must not recursively inspect component trees");

    configured.idf_path = container;
    put(nested / "tools/cmake/version.cmake", "set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 0)\n");
    check(discover_build_tools({}, configured).idf_path == container,
          "An SDK with a different minor version must not satisfy ESP-IDF 6.1 discovery");
}

void test_native_installer_python_discovery() {
    Fixture fixture;
    UnsetEnvironment python_environment("IDF_PYTHON_ENV_PATH"), tools_environment("IDF_TOOLS_PATH");
    const auto root = fixture.root / "installation";
    const auto sdk = root / "v6.1.1/esp-idf";
    fs::create_directories(sdk);
    fs::copy(fixture.request.tools.idf_path, sdk, fs::copy_options::recursive);
    put(sdk / "tools/cmake/version.cmake", "set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\nset(IDF_VERSION_PATCH 1)\n");
#ifdef _WIN32
    const auto python = root / "tools/python/v6.1.1/venv/Scripts/python.exe";
#else
    const auto python = root / "tools/python/v6.1.1/venv/bin/python";
#endif
    put(python, "native installer Python\n");
    auto configured = fixture.request.tools;
    configured.idf_path = root;
    configured.idf_python.clear();
    const auto found = discover_build_tools({}, configured);
    check(found.idf_path == sdk, "A 6.1.1 native SDK did not resolve from its installer container");
    check(found.idf_python == python, "The SDK's native installer Python was not found through its ancestor tool root");
    auto request = fixture.request;
    request.tools = found;
    check(validate_build(request).empty(), "A native 6.1.1 installation must pass target tool validation");
    check(plan_build(request)[1].environment.at("IDF_TOOLS_PATH") == root.u8string(),
          "The native build did not export the SDK's ancestor tool installation");
}

void test_native_build_system_metadata() {
    Fixture fixture;
    const auto path = fixture.request.project_directory / "project.json";
    std::ifstream input(path);
    const std::string valid{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    input.close();
    const std::string field = "\"build_system\":\"esp-idf\"";
    const auto offset = valid.find(field);
    check(offset != std::string::npos, "New metadata must identify native ESP-IDF");
    for (const auto* value : {"\"other\"", "\"\"", "null", "true", "1", "{}"}) {
        auto invalid = valid;
        invalid.replace(offset, field.size(), std::string("\"build_system\":") + value);
        put(path, invalid);
        check(validate_project_settings(fixture.request).find("unsupported build system") != std::string::npos,
              "An explicit unsupported build system was accepted");
    }
    fixture.metadata(true);
    check(validate_build(fixture.request).empty(), "Legacy native presets without a build_system field must remain usable");
}

void test_processor_matrix() {
    Fixture fixture;
    for (const auto& processor : supported_targets()) {
        fixture.request.options.board = processor.board;
        fixture.request.options.profile = Profile::Full;
        fixture.request.options.lvgl = true;
        fixture.request.options.wifi = false;
        fixture.request.upload = false;
        fixture.metadata();
        check(validate_project_settings(fixture.request).empty(), "Saved settings did not match the selected processor");
        check(validate_build(fixture.request).empty(), "Native processor fixture should validate");
        const auto commands = plan_build(fixture.request);
        check(commands.size() == 3, "Every native processor needs the same prepare/configure/build stages");
        for (const auto& command : commands) {
            check(command.environment.at("IDF_TARGET") == processor.id, "Native build used another processor's target");
            check(command.environment.at("IDF_COMPONENT_MANAGER") == "1", "LVGL must remain enabled across processors");
        }
        fixture.request.upload = true;
        fixture.request.serial_port = "COM28";
        const auto upload = plan_build(fixture.request);
        check(upload.back().environment.at("IDF_TARGET") == processor.id, "Native upload lost the selected processor");
        check(upload.back().environment.at("ESPPORT") == "COM28", "Processor upload lost its explicit serial port");

        fixture.request.upload = false;
        if (!processor.wifi) {
            fixture.request.options.wifi = true;
            fixture.metadata();
            check(validate_build(fixture.request).find("Wi-Fi") != std::string::npos,
                  "A processor without Wi-Fi must not silently accept radio settings");
            fixture.request.options.wifi = false;
        }
    }
    fixture.request.options.board = Board::GenericS3;
    fixture.metadata();
    fixture.request.options.board = Board::CrowPanelP4;
    check(!validate_project_settings(fixture.request).empty(), "Changing processor must require regeneration");
}

void test_isolated_qemu_build() {
    Fixture fixture;
    fixture.request.options.source_root = fixture.root / "source";
    const auto bundle = fixture.root / "source/tools/qemu";
    put(bundle / "run.py", "# runner\n");
#ifdef _WIN32
    put(bundle / "windows-x64/qemu/bin/qemu-system-xtensa.exe", "fixture\n");
#elif defined(__APPLE__) && defined(__aarch64__)
    put(bundle / "macos-arm64/qemu/bin/qemu-system-xtensa", "fixture\n");
#elif defined(__APPLE__)
    put(bundle / "macos-x64/qemu/bin/qemu-system-xtensa", "fixture\n");
#elif defined(__aarch64__)
    put(bundle / "linux-arm64/qemu/bin/qemu-system-xtensa", "fixture\n");
#else
    put(bundle / "linux-x64/qemu/bin/qemu-system-xtensa", "fixture\n");
#endif
    const auto commands = plan_qemu_build(fixture.request, bundle);
    check(commands.size() == 4, "QEMU must prepare its isolated configuration before building");
    check(commands[0].arguments.front() == "-c", "The selected SDK Python must prepare dependencies before QEMU configuration");
    check(commands[1].arguments == std::vector<std::string>{fs::absolute(bundle / "prepare.py").u8string(), "--project",
          fixture.request.project_directory.u8string(), "--source", fixture.request.options.source_root.u8string()},
          "QEMU must prepare the native overlay using explicit project and source paths");
    check(contains(commands[2].arguments, "-DESPOS_QEMU_DISPLAY=ON"), "QEMU must compile the guest display port");
    check(commands.back().arguments[1].find("build-native") != std::string::npos, "QEMU must not overwrite the hardware build directory");
    const auto run = plan_qemu(fixture.request, bundle, fixture.root / "creator.exe", true,
                               fixture.root / "touch.txt", fixture.root / "guest.bmp");
    check(contains(run.arguments, "--graphics") && contains(run.arguments, "--viewer-headless") &&
          contains(run.arguments, "--viewer-input-script") && contains(run.arguments, "--sdkconfig"),
          "Graphical QEMU must launch the framebuffer viewer with the matching SDK configuration");
    const auto state = fs::absolute(fixture.request.project_directory / ".creator/qemu");
    check(contains(run.arguments, (state / "build-native").u8string()) &&
          contains(run.arguments, (state / "sdkconfig-native").u8string()),
          "The viewer must consume the native QEMU build without changing hardware configuration");
    fixture.request.options.trace_enabled = true;
    fixture.metadata();
    const auto traced = plan_qemu_build(fixture.request,bundle);
    check(std::any_of(traced.begin(),traced.end(),[](const auto& command) { return contains(command.arguments,"--live-trace"); }),
          "QEMU preparation must enable its own console trace stream");
    fixture.request.options.trace_enabled = false;
    fixture.metadata();
    fixture.request.upload = true;
    fails([&] { plan_qemu_build(fixture.request, bundle); });
}
}


int main() {
    try {
        test_native_pipeline();
        test_native_keyboard_dependency_preparation();
        test_optional_library_build_validation();
        test_boot_screen_build_validation();
        test_sntp_build_validation();
        test_lvgl_display_build_validation();
        test_fat_storage_build_validation();
        test_trace_build_validation();
        test_mismatch_and_invalid_input();
        test_discovery_and_crowpanel_environment();
        test_network_settings_require_regeneration();
        test_nested_native_sdk_discovery();
        test_native_installer_python_discovery();
        test_native_build_system_metadata();
        test_processor_matrix();
        test_isolated_qemu_build();
        std::cout << "Build routing, native SDK environment, project validation and explicit upload-port tests passed.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

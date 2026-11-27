#include "ProjectBuild.h"
#include "QemuRunner.h"
#include "FatConfiguration.h"

#include <algorithm>
#include <chrono>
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

struct Fixture {
    fs::path temporary = fs::canonical(fs::temp_directory_path());
    fs::path root = temporary / (".espos-build-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    BuildRequest request;
    Fixture() {
        check(fs::create_directory(root), "Fixture must be new");
        request.project_directory = root / "project";
        request.options.project_name = "my-project";
        request.options.board = Board::GenericS3;
        request.tools.platformio_executable = root / ("bin/pio" + suffix);
        request.tools.cmake_executable = root / ("bin/cmake" + suffix);
        request.tools.idf_path = root / "sdk";
#ifdef _WIN32
        request.tools.idf_python = root / "installation/tools/python/v6.1/venv/Scripts/python.exe";
#else
        request.tools.idf_python = root / "installation/tools/python/v6.1/venv/bin/python";
#endif
        for (const auto& path : {request.tools.platformio_executable, request.tools.cmake_executable, request.tools.idf_python}) put(path, "fixture\n");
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
        metadata();
    }
    void metadata(bool platformio = false, bool legacy = false) {
        const auto& options = request.options;
        const auto target = target_info(options.board).id;
        put(request.project_directory / "project.json", "{\"format\":1,\"name\":\"" + options.project_name + "\",\"target\":\"" + target
            + "\",\"profile\":\"" + (options.profile == Profile::Minimal ? "minimal" : "full") + "\",\"wifi\":" + (options.wifi ? "true" : "false")
            + ",\"lvgl\":" + (options.lvgl ? "true" : "false") + (legacy ? "" : std::string(",\"platformio\":") + (platformio ? "true" : "false")
                + ",\"core_mqtt\":" + (options.core_mqtt || options.core_mqtt_agent ? "true" : "false")
                + ",\"core_mqtt_agent\":" + (options.core_mqtt_agent ? "true" : "false")
                + ",\"core_sntp\":" + (options.core_sntp ? "true" : "false")
                + ",\"core_json\":" + (options.core_json ? "true" : "false")
                + ",\"core_pkcs11\":" + (options.core_pkcs11 ? "true" : "false")
                + ",\"task_scheduler\":" + (options.task_scheduler || options.profile == Profile::Full ? "true" : "false")
                + ",\"grasp\":" + (options.grasp || options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || options.lvgl ? "true" : "false")
                + ",\"vault\":" + (options.vault ? "true" : "false")
                + ",\"amqp\":" + (options.amqp ? "true" : "false")
                + ",\"coap\":" + (options.coap ? "true" : "false")
                + ",\"dds\":" + (options.dds ? "true" : "false")
                + ",\"lwm2m\":" + (options.lwm2m ? "true" : "false")
                  + ",\"websocket\":" + (options.websocket ? "true" : "false")
                  + ",\"fat_filesystem\":" + (options.fat_filesystem ? "true" : "false")
                + ",\"trace_enabled\":" + (options.trace_enabled ? "true" : "false")
                + ",\"trace_stream\":" + (options.trace_enabled && options.trace_stream ? "true" : "false")
                + ",\"trace_buffer_events\":" + std::to_string(options.trace_buffer_events) + detail::fat_metadata(options)) + "}\n");
        put(request.project_directory / "CMakePresets.json", std::string("{\"configurePresets\":[{\"name\":\"espos\",\"cacheVariables\":{\"IDF_TARGET\":\"") + target + "\"}}]}\n");
        if (platformio) put(request.project_directory / "platformio.ini", "[env:espos]\nframework=espidf\n");
    }
    ~Fixture() {
        try { if (fs::weakly_canonical(root).parent_path() == temporary && root.filename().u8string().rfind(".espos-build-tests-", 0) == 0) fs::remove_all(root); } catch (...) {}
    }
};

void test_optional_library_build_validation() {
    Fixture fixture;
    fixture.metadata(false, true);
    check(validate_build(fixture.request).empty(), "Legacy metadata must default optional libraries to disabled");
    for (auto field : {&Options::core_mqtt, &Options::core_mqtt_agent, &Options::core_sntp, &Options::core_json, &Options::core_pkcs11,
                       &Options::task_scheduler, &Options::vault, &Options::amqp, &Options::coap, &Options::dds, &Options::lwm2m, &Options::websocket, &Options::fat_filesystem}) {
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
    fixture.metadata(false, true);
    check(validate_build(fixture.request).find("library settings") != std::string::npos, "Legacy projects included Grasp; disabling it needs regeneration");
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "Explicit Grasp-off metadata must build");
    for (auto dependent : {&Options::vault, &Options::amqp, &Options::coap, &Options::dds, &Options::lwm2m, &Options::websocket}) {
        fixture.request.options.*dependent = true;
        fixture.metadata();
        check(validate_build(fixture.request).empty(), "Dependent libraries must accept effective Grasp metadata");
        fixture.request.options.*dependent = false;
    }
    fixture.request.options.profile = Profile::Full;
    fixture.request.options.grasp = true;
    fixture.metadata(false, true);
    check(validate_build(fixture.request).empty(), "Legacy full projects included Task Scheduler");
    fixture.request.options.grasp = false;
    fixture.request.options.lvgl = true;
    fixture.metadata();
    check(validate_build(fixture.request).empty(), "LVGL must record effective Grasp and full Task Scheduler dependencies");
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
    fixture.metadata(false, true);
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

void test_platformio_and_capability() {
    Fixture fixture;
    fixture.request.options.platformio = true;
    fails([&] { plan_build(fixture.request); });
    fixture.metadata(true);
    auto commands = plan_build(fixture.request);
    check(commands.size() == 1, "PlatformIO should run its own build pipeline");
    check(commands[0].executable == fixture.request.tools.platformio_executable, "Wrong PlatformIO executable");
    check(commands[0].arguments == std::vector<std::string>({"run", "-e", "espos", "--jobs", "4"}), "Wrong PlatformIO build command");
    fixture.request.upload = true;
    fails([&] { plan_build(fixture.request); });
    fixture.request.serial_port = "/dev/ttyUSB0";
    commands = plan_build(fixture.request);
    check(contains(commands[0].arguments, "upload") && contains(commands[0].arguments, "/dev/ttyUSB0"), "PlatformIO upload must select the explicit port");
    check(contains(commands[0].arguments, "--upload-port"), "PlatformIO port argument missing");
    fixture.request.options.platformio = false;
    check(validate_build(fixture.request).empty(), "A PlatformIO export must still support native builds");
    check(plan_build(fixture.request).size() == 4, "Native upload selection should override the PlatformIO backend");
    fixture.request.upload = false;
    fixture.metadata(false, true);
    check(validate_build(fixture.request).empty(), "Legacy native metadata without a PlatformIO key should work");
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

void test_discovery_and_crowpanel_environment() {
    Fixture fixture;
    auto configured = discover_build_tools(fixture.root, fixture.request.tools);
    check(configured.idf_path == fixture.request.tools.idf_path && configured.idf_python == fixture.request.tools.idf_python, "Explicit SDK paths were changed");
    check(configured.platformio_executable == fixture.request.tools.platformio_executable, "Explicit PlatformIO executable was changed");
#ifdef _WIN32
    const auto local_pio = fixture.root / ".cache/platformio-creator-venv/Scripts/pio.exe";
#else
    const auto local_pio = fixture.root / ".cache/platformio-creator-venv/bin/pio";
#endif
    put(local_pio, "fixture\n");
    configured.platformio_executable.clear();
    const auto discovered = discover_build_tools(fixture.root / "src/nested", configured);
    check(discovered.platformio_executable == local_pio, "Workspace's tested PlatformIO environment was not preferred");
    fixture.request.options.board = Board::CrowPanelP4;
    fixture.request.options.profile = Profile::Full;
    fixture.request.options.lvgl = true;
    fixture.metadata();
    const auto commands = plan_build(fixture.request);
    check(commands[1].environment.at("IDF_TARGET") == "esp32p4", "P4 target environment missing");
    check(commands[1].environment.at("IDF_COMPONENT_MANAGER") == "1", "The CrowPanel display dependencies require the component manager");
    check(commands[1].environment.at("IDF_TOOLS_PATH") == (fixture.root / "installation").u8string(), "SDK tool root was not inferred from the Python environment");
}

void test_processor_matrix() {
    Fixture fixture;
    for (const auto& processor : supported_targets()) {
        fixture.request.options.board = processor.board;
        fixture.request.options.profile = Profile::Full;
        fixture.request.options.lvgl = true;
        fixture.request.options.wifi = false;
        fixture.request.options.platformio = false;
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
        fixture.request.options.platformio = true;
        fixture.metadata(true);
        if (processor.platformio_board && *processor.platformio_board) {
            const auto platformio = plan_build(fixture.request);
            check(platformio.size() == 1 && platformio.front().executable == fixture.request.tools.platformio_executable,
                  "Supported processor did not route to PlatformIO");
        } else {
            check(validate_build(fixture.request).find("PlatformIO") != std::string::npos,
                  "Unsupported PlatformIO processor needs a clear explanation");
            fails([&] { plan_build(fixture.request); });
        }
        fixture.request.options.platformio = false;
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
    for (const bool platformio : {false, true}) {
        fixture.request.options.platformio = platformio;
        fixture.metadata(platformio);
        const auto commands = plan_qemu_build(fixture.request, bundle);
        check(commands.size() == (platformio ? 2u : 4u), "QEMU must prepare its isolated configuration before building");
        if (platformio) {
            check(contains(commands.back().arguments, "--project-conf") && contains(commands.back().arguments, "espos-qemu"), "QEMU must use its separate PlatformIO environment");
        } else {
            check(contains(commands[2].arguments, "-DESPOS_QEMU_DISPLAY=ON"), "QEMU must compile the guest display port");
            check(commands.back().arguments[1].find("build-native") != std::string::npos, "QEMU must not overwrite the hardware build directory");
        }
        const auto run = plan_qemu(fixture.request, bundle, fixture.root / "creator.exe", true,
                                   fixture.root / "touch.txt", fixture.root / "guest.bmp");
        check(contains(run.arguments, "--graphics") && contains(run.arguments, "--viewer-headless") &&
              contains(run.arguments, "--viewer-input-script") && contains(run.arguments, "--sdkconfig"),
              "Graphical QEMU must launch the framebuffer viewer with the matching SDK configuration");
        fixture.request.options.trace_enabled = true;
        fixture.metadata(platformio);
        const auto traced = plan_qemu_build(fixture.request,bundle);
        check(std::any_of(traced.begin(),traced.end(),[](const auto& command) { return contains(command.arguments,"--live-trace"); }),
              "QEMU preparation must enable its own console trace stream");
        fixture.request.options.trace_enabled = false;
        fixture.metadata(platformio);
    }
    fixture.request.upload = true;
    fails([&] { plan_qemu_build(fixture.request, bundle); });
}
}


int main() {
    try {
        test_native_pipeline();
        test_optional_library_build_validation();
        test_fat_storage_build_validation();
        test_trace_build_validation();
        test_platformio_and_capability();
        test_mismatch_and_invalid_input();
        test_discovery_and_crowpanel_environment();
        test_processor_matrix();
        test_isolated_qemu_build();
        std::cout << "Build routing, native SDK environment, project validation and explicit upload-port tests passed.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

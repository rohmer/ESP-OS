#include "DesktopHost.h"
#include "ProjectCreatorUI.h"
#include "Settings.h"
#include "SerialMonitor.h"
#include "QemuViewer.h"
#include "UiDesigner.h"

#include <lvgl.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

using namespace espos::creator;
namespace {
std::filesystem::path find_source(const std::filesystem::path& executable) {
    std::vector<std::filesystem::path> starts{std::filesystem::current_path(), executable.parent_path()};
#ifdef ESPOS_CREATOR_SOURCE_DIR
    starts.push_back(std::filesystem::u8path(ESPOS_CREATOR_SOURCE_DIR));
#endif
    for (auto path : starts) {
        for (int depth = 0; depth < 8 && !path.empty(); ++depth, path = path.parent_path()) {
            for (const auto& candidate : {path, path / "ESPOS"}) {
                if (std::filesystem::is_regular_file(candidate / "tools/python/espos_config.py") &&
                    std::filesystem::is_regular_file(candidate / "third_party/freertos/CMakeLists.txt"))
                    return std::filesystem::absolute(candidate);
            }
            if (path == path.parent_path()) break;
        }
    }
    return {};
}

void flush_memory_display(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}

uint32_t steady_tick() {
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

int run(const std::vector<std::string>& arguments) {
    if (std::find(arguments.begin(), arguments.end(), "--qemu-viewer") != arguments.end()) {
        std::filesystem::path frame, screenshot, script;
        bool headless = false;
        for (size_t i = 1; i < arguments.size(); ++i) {
            const auto& key = arguments[i];
            if (key == "--headless") { headless = true; continue; }
            if (++i == arguments.size()) throw std::runtime_error("Missing viewer option value");
            const auto path = std::filesystem::u8path(arguments[i]);
            if (key == "--qemu-viewer") frame = path;
            else if (key == "--screenshot") screenshot = path;
            else if (key == "--viewer-input-script") script = path;
            else throw std::runtime_error("Unknown viewer option: " + key);
        }
        return run_qemu_viewer(frame, headless, screenshot, script);
    }
    Options options;
    options.source_root = find_source(std::filesystem::u8path(arguments.front()));
    options.output_parent = options.source_root.empty() ? std::filesystem::current_path() : options.source_root.parent_path();
    bool no_settings = false, command_line = false, regenerate_project = false;
    bool headless = false, smoke = false, smoke_build = false;
    bool smoke_regenerate = false;
    bool smoke_qemu = false, qemu_verified = false;
    bool show_monitor = false, smoke_monitor = false;
    bool show_designer = false, open_designer = false;
    bool show_libraries = false;
    bool show_trace = false;
    bool show_fat_storage = false;
    std::filesystem::path screenshot;
    std::filesystem::path qemu_script, qemu_screenshot;
    for (const auto& arg : arguments) if (arg == "--no-settings" || arg == "--generate" || arg == "--regenerate" || arg == "--smoke-test" || arg == "--smoke-regenerate" || arg == "--smoke-build" || arg == "--smoke-qemu" || arg == "--smoke-monitor") no_settings = true;
    const auto settings = no_settings ? std::filesystem::path{} : default_settings_path();
    if (!no_settings) options = load_settings(settings, options);
    auto host = no_settings ? HostPreferences{} : load_host_preferences(settings);
    for (size_t i = 1; i < arguments.size(); ++i) {
        const auto& key = arguments[i];
        const auto value = [&]() -> const std::string& {
            if (++i >= arguments.size()) throw std::runtime_error("Missing value for " + key);
            return arguments[i];
        };
        const auto integer = [&]() {
            const auto& input = value();
            int result = 0;
            const auto parsed = std::from_chars(input.data(), input.data() + input.size(), result);
            if (parsed.ec != std::errc{} || parsed.ptr != input.data() + input.size()) throw std::runtime_error("Expected an integer for " + key);
            return result;
        };
        if (key == "--source") options.source_root = std::filesystem::u8path(value());
        else if (key == "--output") options.output_parent = std::filesystem::u8path(value());
        else if (key == "--name") options.project_name = value();
        else if (key == "--target") {
            options.board = board_for_target(value());
        } else if (key == "--profile") {
            const auto profile = value();
            if (profile != "minimal" && profile != "full") throw std::runtime_error("Profile must be minimal or full");
            options.profile = profile == "minimal" ? Profile::Minimal : Profile::Full;
        } else if (key == "--wifi") options.wifi = true;
        else if (key == "--no-wifi") options.wifi = false;
        else if (key == "--lvgl") options.lvgl = true;
        else if (key == "--no-lvgl") options.lvgl = false;
        else if (key == "--platformio") options.platformio = true;
        else if (key == "--no-platformio") options.platformio = false;
        else if (key == "--task-scheduler") options.task_scheduler = true;
        else if (key == "--no-task-scheduler") options.task_scheduler = false;
        else if (key == "--grasp") options.grasp = true;
        else if (key == "--no-grasp") options.grasp = false;
        else if (key == "--vault") options.vault = true;
        else if (key == "--no-vault") options.vault = false;
        else if (key == "--amqp") options.amqp = true;
        else if (key == "--no-amqp") options.amqp = false;
        else if (key == "--coap") options.coap = true;
        else if (key == "--no-coap") options.coap = false;
        else if (key == "--dds") options.dds = true;
        else if (key == "--no-dds") options.dds = false;
        else if (key == "--lwm2m") options.lwm2m = true;
        else if (key == "--no-lwm2m") options.lwm2m = false;
        else if (key == "--websocket") options.websocket = true;
        else if (key == "--no-websocket") options.websocket = false;
        else if (key == "--fat-filesystem") options.fat_filesystem = true;
        else if (key == "--no-fat-filesystem") options.fat_filesystem = false;
        else if (key == "--fat-backend") options.fat_backend = fat_storage_for_name(value());
        else if (key == "--fat-mount-path") options.fat_mount_path = value();
        else if (key == "--fat-partition-label") options.fat_partition_label = value();
        else if (key == "--fat-content-directory") options.fat_content_directory = std::filesystem::u8path(value());
        else if (key == "--no-fat-content") options.fat_content_directory.clear();
        else if (key == "--fat-partition-size-kib") {
            const int size = integer();
            if (size < 64 || size > 16384 || size % 4) throw std::runtime_error("FAT partition size must be 64..16384 KiB, in multiples of 4");
            options.fat_partition_size_kib = static_cast<unsigned>(size);
        }
        else if (key == "--fat-sdmmc-width") options.fat_sdmmc_width = integer();
        else if (key == "--fat-sdmmc-slot") options.fat_sdmmc_slot = integer();
        else if (key == "--fat-sdmmc-clk") options.fat_sdmmc_clk = integer();
        else if (key == "--fat-sdmmc-cmd") options.fat_sdmmc_cmd = integer();
        else if (key == "--fat-sdmmc-d0") options.fat_sdmmc_d0 = integer();
        else if (key == "--fat-sdmmc-d1") options.fat_sdmmc_d1 = integer();
        else if (key == "--fat-sdmmc-d2") options.fat_sdmmc_d2 = integer();
        else if (key == "--fat-sdmmc-d3") options.fat_sdmmc_d3 = integer();
        else if (key == "--fat-sdspi-host") options.fat_sdspi_host = integer();
        else if (key == "--fat-sdspi-clk") options.fat_sdspi_clk = integer();
        else if (key == "--fat-sdspi-mosi") options.fat_sdspi_mosi = integer();
        else if (key == "--fat-sdspi-miso") options.fat_sdspi_miso = integer();
        else if (key == "--fat-sdspi-cs") options.fat_sdspi_cs = integer();
        else if (key == "--core-mqtt") options.core_mqtt = true;
        else if (key == "--no-core-mqtt") options.core_mqtt = false;
        else if (key == "--core-mqtt-agent") options.core_mqtt_agent = true;
        else if (key == "--no-core-mqtt-agent") options.core_mqtt_agent = false;
        else if (key == "--core-sntp") options.core_sntp = true;
        else if (key == "--no-core-sntp") options.core_sntp = false;
        else if (key == "--core-json") options.core_json = true;
        else if (key == "--no-core-json") options.core_json = false;
        else if (key == "--core-pkcs11") options.core_pkcs11 = true;
        else if (key == "--no-core-pkcs11") options.core_pkcs11 = false;
        else if (key == "--trace") options.trace_enabled = true;
        else if (key == "--no-trace") options.trace_enabled = false;
        else if (key == "--trace-stream") options.trace_stream = true;
        else if (key == "--no-trace-stream") options.trace_stream = false;
        else if (key == "--trace-buffer") {
            const auto count_text = value();
            unsigned count = 0;
            const auto parsed = std::from_chars(count_text.data(), count_text.data() + count_text.size(), count);
            if (parsed.ec != std::errc{} || parsed.ptr != count_text.data() + count_text.size() || count < 128 || count > 4096)
                throw std::runtime_error("Trace buffer must contain 128 to 4096 events");
            options.trace_buffer_events = count;
        }
        else if (key == "--pio-executable") host.tools.platformio_executable = std::filesystem::u8path(value());
        else if (key == "--idf-path") host.tools.idf_path = std::filesystem::u8path(value());
        else if (key == "--idf-python") host.tools.idf_python = std::filesystem::u8path(value());
        else if (key == "--cmake") host.tools.cmake_executable = std::filesystem::u8path(value());
        else if (key == "--port") host.serial_port = value();
        else if (key == "--baud") {
            const auto rate_text = value();
            unsigned rate = 0;
            const auto parsed = std::from_chars(rate_text.data(), rate_text.data() + rate_text.size(), rate);
            const auto& supported = serial_baud_rates();
            if (parsed.ec != std::errc{} || parsed.ptr != rate_text.data() + rate_text.size()
                || std::find(supported.begin(), supported.end(), rate) == supported.end()) {
                std::string message = "Choose a supported monitor baud rate:";
                for (const auto item : supported) message += " " + std::to_string(item);
                throw std::runtime_error(message);
            }
            host.monitor_baud = rate;
        }
        else if (key == "--show-monitor") show_monitor = true;
        else if (key == "--show-ui-designer") show_designer = true;
        else if (key == "--open-ui-designer") show_designer = open_designer = true;
        else if (key == "--show-libraries") show_libraries = true;
        else if (key == "--show-trace") show_trace = true;
        else if (key == "--show-fat-storage") show_fat_storage = true;
        else if (key == "--qemu-trace") host.qemu_trace = true;
        else if (key == "--no-qemu-trace") host.qemu_trace = false;
        else if (key == "--qemu-trace-port") {
            const auto port_text = value();
            unsigned port = 0;
            const auto parsed = std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
            if (parsed.ec != std::errc{} || parsed.ptr != port_text.data() + port_text.size() || !port || port > 65535)
                throw std::runtime_error("QEMU trace port must be from 1 to 65535");
            host.qemu_trace_port = port;
        }
        else if (key == "--ui-format") {
            const auto format = value();
            if (format != "c" && format != "protobuf") throw std::runtime_error("UI format must be c or protobuf");
            host.ui_format = format;
        }
        else if (key == "--smoke-monitor") show_monitor = smoke_monitor = true;
        else if (key == "--generate") command_line = true;
        else if (key == "--regenerate") { command_line = true; regenerate_project = true; }
        else if (key == "--headless") headless = true;
        else if (key == "--smoke-build") { smoke = smoke_build = true; }
        else if (key == "--smoke-qemu") { smoke = smoke_build = smoke_qemu = true; }
        else if (key == "--qemu-input-script") qemu_script = std::filesystem::u8path(value());
        else if (key == "--qemu-screenshot") qemu_screenshot = std::filesystem::u8path(value());
        else if (key == "--smoke-regenerate") smoke = smoke_regenerate = true;
        else if (key == "--screenshot") screenshot = std::filesystem::u8path(value());
        else if (key == "--smoke-test") {
            smoke = true;
            options.output_parent = std::filesystem::u8path(value());
            options.project_name = "creator_ui_smoke";
        } else if (key == "--no-settings") {}
        else if (key == "--help" || key == "-h") {
            std::cout << "ESPOS Project Creator\n"
                "  --source DIR    ESPOS firmware baseline\n"
                "  --output DIR    Existing parent for the new project\n"
                "  --name NAME     Project directory and application name\n"
                "  --target CHIP   ESP32 processor (default esp32s3; see list below)\n"
                "  --profile minimal|full\n"
                "  --wifi|--no-wifi --lvgl|--no-lvgl\n"
                "  --platformio|--no-platformio  Include PlatformIO project files\n"
                "  --[no-]task-scheduler --[no-]grasp --[no-]vault --[no-]amqp --[no-]coap --[no-]dds --[no-]lwm2m --[no-]websocket --[no-]fat-filesystem\n"
                "  --fat-backend library_only|internal_flash|sdmmc|sdspi\n"
                "  --fat-mount-path PATH --fat-partition-label LABEL --fat-partition-size-kib KIB\n"
                "  --fat-content-directory DIR | --no-fat-content  Build/upload a FAT image from host files\n"
                "  --fat-sdmmc-width 1|4 --fat-sdmmc-slot -1|0|1 --fat-sdmmc-clk GPIO --fat-sdmmc-cmd GPIO\n"
                "  --fat-sdmmc-d0 GPIO --fat-sdmmc-d1 GPIO --fat-sdmmc-d2 GPIO --fat-sdmmc-d3 GPIO\n"
                "  --fat-sdspi-host 2|3 --fat-sdspi-clk GPIO --fat-sdspi-mosi GPIO --fat-sdspi-miso GPIO --fat-sdspi-cs GPIO\n"
                "  --show-fat-storage  Open FAT storage controls\n"
                "  --[no-]core-mqtt --[no-]core-mqtt-agent  Optional MQTT libraries\n"
                "  --[no-]core-sntp --[no-]core-json --[no-]core-pkcs11\n"
                "  --show-libraries  Open the optional Libraries tab\n"
                "  --trace|--no-trace --trace-stream|--no-trace-stream --trace-buffer EVENTS\n"
                "  --show-trace    Open tracing controls and the desktop viewer launcher\n"
                "  --qemu-trace|--no-qemu-trace  Open live trace automatically with QEMU\n"
                "  --qemu-trace-port PORT  Local QEMU trace port (default 45678)\n"
                "  --pio-executable FILE --idf-path DIR --idf-python FILE --cmake FILE\n"
                "  --port DEVICE   Remember the selected serial port\n"
                "  --baud RATE     Monitor baud rate (default 115200)\n"
                "  --show-monitor  Open the Monitor tab without connecting\n"
                "  --show-ui-designer|--open-ui-designer  Show or launch the project's UI Designer\n"
                "  --ui-format c|protobuf  UI integration format (default c)\n"
                "  --generate      Generate without opening the UI\n"
                "  --regenerate    Update an existing generated project, keeping application code\n"
                "  --no-settings   Skip saved preferences\n"
                "  --headless --screenshot FILE.bmp  Render the UI without a window\n"
                "  --smoke-test DIR  Run generation through the UI for verification\n"
                "  --smoke-build     Build an existing project through the UI (no upload)\n"
                "  --smoke-qemu      Verify the emulated LVGL UI and display viewer\n"
                "  --qemu-input-script FILE --qemu-screenshot FILE.bmp  Verify emulated touch\n"
                "  --smoke-regenerate  Regenerate an existing project through the UI\n"
                "  --smoke-monitor   Check monitor controls and sample rendering (no port opened)\n";
            std::cout << "Targets:";
            for (const auto& target : supported_targets()) std::cout << " " << target.id << (target.preview ? "(preview)" : "");
            std::cout << '\n';
            return 0;
        } else throw std::runtime_error("Unknown option: " + key);
    }
    if (command_line) {
        const auto progress_callback = [](const Progress& progress) {
            if (progress.files_done == progress.total_files)
                std::cout << progress.status << '\n';
        };
        const auto result = regenerate_project ? espos::creator::regenerate(options, progress_callback) :
                                                 espos::creator::generate(options, progress_callback);
        if (options.lvgl && project_has_designed_ui(result.project_directory))
            mark_designed_ui_applied(result.project_directory);
        std::cout << (regenerate_project ? "Regenerated " : "Created ") << result.project_directory.u8string() << "\n" << result.build_instructions << '\n';
        if (!result.backup_directory.empty()) std::cout << "Backup: " << result.backup_directory.u8string() << '\n';
        return 0;
    }
    lv_init();
    std::vector<uint8_t> pixels;
    if (headless) {
        lv_tick_set_cb(steady_tick);
        auto display = lv_display_create(1280, 900);
        pixels.resize(1280 * 900 * 4);
        lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
        lv_display_set_buffers(display, pixels.data(), nullptr, static_cast<uint32_t>(pixels.size()), LV_DISPLAY_RENDER_MODE_FULL);
        lv_display_set_flush_cb(display, flush_memory_display);
    } else if (!create_desktop(1280, 900, "ESPOS Project Creator")) {
        throw std::runtime_error("Unable to create the LVGL desktop display");
    }
    lv_lock();
    auto ui = std::make_unique<ProjectCreatorUI>(options, settings, host.tools, host.serial_port, host.monitor_baud, host.ui_format, host.qemu_trace, host.qemu_trace_port);
    ui->configure_qemu_viewer(std::filesystem::absolute(std::filesystem::u8path(arguments.front())),
        headless, qemu_script, qemu_screenshot);
    if (show_monitor) ui->show_monitor();
    if (show_designer) ui->show_ui_designer();
    if (show_libraries) ui->show_libraries();
    if (show_trace) ui->show_trace();
    if (show_fat_storage) ui->show_fat_storage();
    if (open_designer) ui->open_ui_designer();
    if (smoke_monitor) {
        ui->verify_monitor_preview();
        std::cout << "Serial monitor preview checks passed.\n";
    }
    if (smoke_build) ui->begin_build(false, smoke_qemu);
    else if (smoke) {
        if (smoke_regenerate) {
            if (const auto problem = validate_regeneration(options); !problem.empty())
                throw std::runtime_error("Regeneration verification requires an existing generated project: " + problem);
        }
        ui->verify_interactions();
        ui->begin_generation();
    }
    lv_unlock();
    const auto start = std::chrono::steady_clock::now();
    bool captured = false;
    auto completed_at = std::chrono::steady_clock::time_point{};
    int exit_code = 0;
    while (headless || desktop_running()) {
        lv_lock();
        ui->poll();
        if (smoke_qemu && !qemu_verified &&
            (ui->output_contains("ESP_QEMU_KEYBOARD_READY") || ui->output_contains("ESP_QEMU_UI_READY")) && ui->output_contains("QEMU_VIEWER_READY")) {
            qemu_verified = true;
            if (qemu_script.empty() && qemu_screenshot.empty()) ui->cancel_operation();
            std::cout << "QEMU firmware UI and display viewer verified.\n";
        }
        const bool complete = ui->finished();
        const bool passed = smoke_qemu ? qemu_verified : ui->succeeded();
        lv_unlock();
        lv_timer_handler();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        if (complete && completed_at == std::chrono::steady_clock::time_point{}) completed_at = std::chrono::steady_clock::now();
        const bool settled = !smoke || (complete && std::chrono::steady_clock::now() - completed_at > std::chrono::milliseconds(350));
        if (settled && !screenshot.empty() && elapsed > std::chrono::milliseconds(500)) {
            lv_lock();
            lv_refr_now(nullptr);
            lv_unlock();
            captured = save_screenshot(screenshot);
            if (!captured) { std::cerr << "Unable to save screenshot\n"; exit_code = 1; }
            if (!smoke || complete) break;
        }
        if (smoke && complete && (screenshot.empty() || captured)) {
            exit_code = passed ? 0 : 1;
            break;
        }
        if (smoke_monitor && screenshot.empty() && elapsed > std::chrono::milliseconds(500)) break;
        if (headless && !smoke && screenshot.empty()) break;
        if ((headless || smoke || !screenshot.empty()) && elapsed > std::chrono::seconds(smoke_build ? 900 : 90)) {
            std::cerr << "UI verification timed out\n"; exit_code = 1; break;
        }
        if (headless) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        else desktop_tick();
    }
    lv_lock();
    try { ui->remember(); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
    if (smoke && (smoke_qemu ? !qemu_verified : !ui->succeeded())) exit_code = 1;
    ui.reset();
    lv_unlock();
    if (!headless) close_desktop();
    // Win32's message thread owns its display teardown. The process releases
    // LVGL after the UI and worker have finished; it must not free that thread's objects.
    return exit_code;
}

int safe_run(const std::vector<std::string>& arguments) {
    try { return run(arguments); }
    catch (const std::exception& error) {
        std::cerr << "ESPOS Project Creator: " << error.what() << '\n';
#ifdef _WIN32
        if (arguments.size() == 1) MessageBoxA(nullptr, error.what(), "ESPOS Project Creator", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }
}
}

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count = 0;
    auto wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide) return 1;
    std::vector<std::string> args;
    for (int i = 0; i < count; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string arg(size, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, arg.data(), size, nullptr, nullptr);
        arg.resize(size - 1);
        args.push_back(std::move(arg));
    }
    LocalFree(wide);
    return safe_run(args);
}
#else
int main(int argc, char** argv) {
    return safe_run(std::vector<std::string>(argv, argv + argc));
}
#endif

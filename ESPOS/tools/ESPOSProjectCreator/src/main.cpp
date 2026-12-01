#include "DesktopHost.h"
#include "ProjectCreatorUI.h"
#include "Settings.h"
#include "SerialMonitor.h"
#include "QemuViewer.h"
#include "UiDesigner.h"
#include "SntpConfiguration.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"
#include "LvglConfiguration.h"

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
    bool show_services = false;
    unsigned service_page = 0;
    bool show_trace = false;
    bool show_fat_storage = false, show_boot_screen = false, show_sntp = false, show_lvgl = false, show_network_services = false, show_mqtt = false;
    bool mqtt_port_explicit = false, verify_mqtt_secrets = false;
    std::filesystem::path screenshot;
    std::filesystem::path qemu_script, qemu_screenshot;
    for (const auto& arg : arguments) if (arg == "--no-settings" || arg == "--generate" || arg == "--regenerate" || arg == "--smoke-test" || arg == "--smoke-regenerate" || arg == "--smoke-build" || arg == "--smoke-qemu" || arg == "--smoke-monitor") no_settings = true;
    const auto settings = no_settings ? std::filesystem::path{} : default_settings_path();
    if (!no_settings) options = load_settings(settings, options);
    auto host = no_settings ? HostPreferences{} : load_host_preferences(settings);
    // Loading is a read-only base layer. Apply every explicit CLI setting in
    // the normal pass below, even when it precedes --load-project.
    std::filesystem::path project_to_load;
    for (size_t i = 1; i < arguments.size(); ++i) {
        if (arguments[i] != "--load-project") continue;
        if (++i >= arguments.size()) throw std::runtime_error("Missing value for --load-project");
        if (!project_to_load.empty()) throw std::runtime_error("Specify --load-project only once.");
        project_to_load = std::filesystem::u8path(arguments[i]);
        if (project_to_load.empty()) throw std::runtime_error("Select a project directory for --load-project.");
    }
    if (!project_to_load.empty()) options = load_project_options(project_to_load, options);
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
        if (key == "--show-services") { show_services = true; continue; }
        if (key == "--services-page") {
            const auto& selected=value(); const char* pages[]={"ota","settings","diagnostics","state","mdns","http","outbox"}; bool found=false;
            for(unsigned n=0;n<7;++n) if(selected==pages[n] || selected==detail::service_libraries[n].key) { service_page=n; found=true; break; }
            if(!found) throw std::runtime_error("Services page must be ota, settings, diagnostics, state, mdns, http or outbox.");
            show_services=true; continue;
        }
        bool service_argument = false;
        const auto flag_name = [](std::string name) { std::replace(name.begin(),name.end(),'_','-'); return name; };
        for (const auto& f : detail::service_libraries) if (key == "--"+flag_name(f.key) || key == "--no-"+flag_name(f.key)) {
            options.*f.member = key == "--"+flag_name(f.key); service_argument = true; break;
        }
        if (service_argument) continue;
        for (const auto& f : detail::service_booleans) if (key == "--"+flag_name(f.key) || key == "--no-"+flag_name(f.key)) {
            options.*f.member = key == "--"+flag_name(f.key); service_argument = true; break;
        }
        if (service_argument) continue;
        for (const auto& f : detail::service_texts) if (key == "--"+flag_name(f.key)) { options.*f.member = value(); service_argument = true; break; }
        if (service_argument) continue;
        for (const auto& f : detail::service_numbers) if (key == "--"+flag_name(f.key)) {
            const auto n = integer(); if (n < 0 || static_cast<unsigned>(n) < f.minimum || static_cast<unsigned>(n) > f.maximum) throw std::runtime_error(key+" is outside its supported range");
            options.*f.member = static_cast<unsigned>(n); service_argument = true; break;
        }
        if (service_argument) continue;
        if (key == "--ota-ca-certificate") { options.ota_ca_certificate=fs::u8path(value()); continue; }
        if (key == "--http-server-certificate") { options.http_server_certificate=fs::u8path(value()); continue; }
        if (key == "--http-private-key-file") { options.http_private_key_file=fs::u8path(value()); options.http_private_key_provided=true; continue; }
        if (key == "--http-token-file") { options.http_token_file=fs::u8path(value()); options.http_token_provided=true; continue; }
        if (key.rfind("--http-token",0)==0 || key.rfind("--http-private-key",0)==0) throw std::runtime_error("Use private input files for HTTP credentials; plaintext token/key arguments are not supported.");
        if (key == "--ddns" || key == "--no-ddns" || key == "--upnp" || key == "--no-upnp") {
            if (key == "--ddns" || key == "--no-ddns") options.ddns = key == "--ddns";
            else options.upnp = key == "--upnp";
            continue;
        }
        if (key == "--show-mqtt") { show_mqtt = true; continue; }
        if (key == "--verify-mqtt-secret-regeneration") { verify_mqtt_secrets = true; continue; }
        if (key.rfind("--mqtt-password", 0) == 0 && key != "--mqtt-password-file")
            throw std::runtime_error("Use --mqtt-password-file with a private UTF-8 file; plaintext password arguments are not supported.");
        if (key == "--mqtt-password-file") { options.mqtt_password = detail::read_mqtt_password_file(std::filesystem::u8path(value())); options.mqtt_password_provided = true; continue; }
        if (key == "--mqtt-ca-certificate") { options.mqtt_ca_certificate = std::filesystem::u8path(value()); continue; }
        bool mqtt_argument = false;
        for (const auto& f : detail::mqtt_booleans) {
            std::string flag = f.key; std::replace(flag.begin(), flag.end(), '_', '-');
            if (key == "--" + flag || key == "--no-" + flag) {
                const bool enabled = key == "--" + flag;
                if (f.member == &Options::mqtt_tls && !mqtt_port_explicit && options.mqtt_port == (options.mqtt_tls ? 8883u : 1883u))
                    options.mqtt_port = enabled ? 8883 : 1883;
                options.*f.member = enabled; mqtt_argument = true; break;
            }
        }
        if (mqtt_argument) continue;
        for (const auto& f : detail::mqtt_texts) {
            std::string flag = f.key; std::replace(flag.begin(), flag.end(), '_', '-');
            if (key == "--" + flag) { options.*f.member = value(); mqtt_argument = true; break; }
        }
        if (mqtt_argument) continue;
        for (const auto& f : detail::mqtt_numbers) {
            std::string flag = f.key; std::replace(flag.begin(), flag.end(), '_', '-');
            if (key == "--" + flag) {
                const auto number = integer(); if (number < 0 || static_cast<unsigned>(number) < f.minimum || static_cast<unsigned>(number) > f.maximum)
                    throw std::runtime_error(key + " is outside its supported range");
                options.*f.member = static_cast<unsigned>(number); if (f.member == &Options::mqtt_port) mqtt_port_explicit = true; mqtt_argument = true; break;
            }
        }
        if (mqtt_argument) continue;
        if (key == "--show-network-services") { show_network_services = true; continue; }
        if (key == "--mqtt" || key == "--no-mqtt" || key == "--core-mqtt" || key == "--no-core-mqtt") {
            options.mqtt = key == "--mqtt" || key == "--core-mqtt"; options.core_mqtt = false; continue;
        }
        if (key == "--mqtt-agent" || key == "--no-mqtt-agent" || key == "--core-mqtt-agent" || key == "--no-core-mqtt-agent") {
            options.mqtt_agent = key == "--mqtt-agent" || key == "--core-mqtt-agent"; options.core_mqtt_agent = false; continue;
        }
        bool network_argument = false;
        for (const auto& f : detail::network_booleans) {
            std::string flag = f.key; std::replace(flag.begin(), flag.end(), '_', '-');
            if (key == "--" + flag || key == "--no-" + flag) { options.*f.member = key == "--" + flag; network_argument = true; break; }
        }
        if (network_argument) continue;
        for (const auto& f : detail::network_texts) {
            std::string flag = f.key; std::replace(flag.begin(), flag.end(), '_', '-');
            if (key == "--" + flag) { options.*f.member = value(); network_argument = true; break; }
        }
        if (network_argument) continue;
        for (const auto& f : detail::network_numbers) {
            std::string flag = f.key; std::replace(flag.begin(), flag.end(), '_', '-');
            if (key == "--" + flag) {
                const auto number = integer();
                if (number < 0 || static_cast<unsigned>(number) < f.minimum || static_cast<unsigned>(number) > f.maximum)
                    throw std::runtime_error(key + " is outside its supported range");
                options.*f.member = static_cast<unsigned>(number); network_argument = true; break;
            }
        }
        if (network_argument) continue;
        if (key == "--lvgl-psram-mode") {
            options.lvgl_psram_mode = value();
            if (!detail::valid_lvgl_psram_mode(options.lvgl_psram_mode)) throw std::runtime_error("LVGL PSRAM mode must be automatic, quad or octal");
            continue;
        }
        if (key == "--load-project") { value(); continue; }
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
        else if (key == "--lvgl-board") {
            options.lvgl_board = value();
            if (!detail::valid_lvgl_board(options.lvgl_board)) throw std::runtime_error("Unknown LVGL display board");
            if (options.lvgl_board == "crowpanel_advance_7_s3") {
                options.lvgl_width = 800; options.lvgl_height = 480;
                options.lvgl_buffer_lines = 40; options.lvgl_double_buffer = true;
                options.lvgl_draw_buffers_in_psram = false;
                options.lvgl_psram_mode = "automatic";
            } else if (options.lvgl_board == "crowpanel_p4") {
                options.lvgl_width = 1024; options.lvgl_height = 600;
                options.lvgl_buffer_lines = 16; options.lvgl_double_buffer = false;
                options.lvgl_draw_buffers_in_psram = false;
                options.lvgl_psram_mode = "automatic";
            }
        }
        else if (key == "--lvgl-width" || key == "--lvgl-height") {
            const int pixels = integer();
            if (pixels < 64 || pixels > 4096) throw std::runtime_error("LVGL dimensions must be 64..4096 pixels");
            (key == "--lvgl-width" ? options.lvgl_width : options.lvgl_height) = static_cast<unsigned>(pixels);
        }
        else if (key == "--lvgl-rotation") {
            const int rotation = integer();
            if (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270) throw std::runtime_error("LVGL rotation must be 0, 90, 180 or 270");
            options.lvgl_rotation = static_cast<unsigned>(rotation);
        }
        else if (key == "--lvgl-buffer-lines") {
            const int lines = integer();
            if (lines < 1 || lines > 128) throw std::runtime_error("LVGL buffers must contain 1..128 lines");
            options.lvgl_buffer_lines = static_cast<unsigned>(lines);
        }
        else if (key == "--lvgl-double-buffer") options.lvgl_double_buffer = true;
        else if (key == "--no-lvgl-double-buffer") options.lvgl_double_buffer = false;
        else if (key == "--lvgl-draw-buffers-in-psram") options.lvgl_draw_buffers_in_psram = true;
        else if (key == "--no-lvgl-draw-buffers-in-psram") options.lvgl_draw_buffers_in_psram = false;
        else if (key == "--show-lvgl") show_lvgl = true;
        else if (key == "--sntp") options.sntp = true;
        else if (key == "--no-sntp") options.sntp = false;
        else if (key == "--sntp-server") options.sntp_server = value();
        else if (key == "--sntp-startup") options.sntp_sync_on_startup = true;
        else if (key == "--no-sntp-startup") options.sntp_sync_on_startup = false;
        else if (key == "--sntp-daily") options.sntp_daily_sync = true;
        else if (key == "--no-sntp-daily") options.sntp_daily_sync = false;
        else if (key == "--sntp-timeout-ms") {
            const int timeout = integer();
            if (timeout < 1000 || timeout > 120000) throw std::runtime_error("SNTP timeout must be 1000..120000 milliseconds");
            options.sntp_timeout_ms = static_cast<unsigned>(timeout);
        }
        else if (key == "--show-sntp") show_sntp = true;
        else if (key == "--boot-title") options.boot_title = value();
        else if (key == "--boot-logo") options.boot_logo = std::filesystem::u8path(value());
        else if (key == "--no-boot-logo") options.boot_logo.clear();
        else if (key == "--boot-background") options.boot_background_color = value();
        else if (key == "--boot-title-color") options.boot_title_color = value();
        else if (key == "--boot-text-color") options.boot_text_color = value();
        else if (key == "--boot-muted-color") options.boot_muted_color = value();
        else if (key == "--boot-bar-background") options.boot_bar_background_color = value();
        else if (key == "--boot-bar-color") options.boot_bar_color = value();
        else if (key == "--boot-error-color") options.boot_error_color = value();
        else if (key == "--show-boot-screen") show_boot_screen = true;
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
        else if (key == "--esphome-api") options.esphome_api = true;
        else if (key == "--no-esphome-api") options.esphome_api = false;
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
                "  --load-project DIR  Load existing project settings before explicit overrides (read only)\n"
                "  --output DIR    Existing parent for the new project\n"
                "  --name NAME     Project directory and application name\n"
                "  --target CHIP   ESP32 processor (default esp32s3; see list below)\n"
                "  --profile minimal|full\n"
                "  --wifi|--no-wifi --lvgl|--no-lvgl\n"
                "  --show-lvgl  Open display, resolution, rotation and draw-buffer controls\n"
                "  --lvgl-board automatic|custom|crowpanel_p4|crowpanel_advance_7_s3\n"
                "  --lvgl-width 64..4096 --lvgl-height 64..4096 --lvgl-rotation 0|90|180|270\n"
                "  --lvgl-buffer-lines 1..128 --lvgl-double-buffer|--no-lvgl-double-buffer\n"
                "  --lvgl-draw-buffers-in-psram|--no-lvgl-draw-buffers-in-psram (default: internal RAM)\n"
                "  --lvgl-psram-mode automatic|quad|octal  PSRAM bus for a custom ESP32-S3 display\n"
                "  --show-boot-screen  Open boot title, PNG logo and color controls\n"
                "  --[no-]sntp --sntp-server HOST --sntp-timeout-ms 1000..120000\n"
                "  --[no-]sntp-startup --[no-]sntp-daily --show-sntp\n"
                "  Automatic SNTP selects Wi-Fi on supported targets; clearing both sync flags leaves the manual API.\n"
                "  --boot-title TEXT --boot-logo PNG | --no-boot-logo\n"
                "  --boot-background COLOR --boot-title-color COLOR --boot-text-color COLOR\n"
                "  --boot-muted-color COLOR --boot-bar-background COLOR --boot-bar-color COLOR --boot-error-color COLOR\n"
                "  --[no-]task-scheduler --[no-]grasp --[no-]vault --[no-]amqp --[no-]coap --[no-]dds --[no-]lwm2m --[no-]websocket --[no-]esphome-api --[no-]fat-filesystem\n"
                "  --[no-]mqtt --[no-]mqtt-agent  Include ESP-OS MQTT libraries\n"
                "  --[no-]mqtt-auto-start --mqtt-broker HOST --mqtt-port N\n"
                "  --mqtt-client-id ID --mqtt-username USER --mqtt-password-file FILE\n"
                "  --[no-]mqtt-tls --mqtt-ca-certificate FILE --mqtt-tls-server-name HOST\n"
                "  --[no-]mqtt-sync-time --[no-]mqtt-allow-plaintext-credentials\n"
                "  --mqtt-keepalive-seconds N --mqtt-connect-timeout-ms N\n"
                "  --mqtt-retry-seconds N --mqtt-poll-interval-ms N --show-mqtt\n"
                "  --[no-]ddns --[no-]upnp       Include network libraries\n"
                "  --[no-]ddns-auto-start --[no-]upnp-auto-start\n"
                "  --ddns-server IP --ddns-zone DOMAIN --ddns-hostname FQDN\n"
                "  --ddns-allow-unsigned-updates  Acknowledge trusted-LAN unsigned updates\n"
                "  --ddns-port N --ddns-ttl-seconds N --ddns-refresh-seconds N\n"
                "  --ddns-timeout-ms N --ddns-protocol tcp|udp\n"
                "  --upnp-device-name NAME --upnp-http-port N --upnp-max-age-seconds N\n"
                "  --show-network-services      Open DDNS / UPnP setup\n"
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
                "  --[no-]ota-manager --[no-]runtime-settings --[no-]diagnostics --[no-]app-state\n"
                "  --[no-]mdns-service --[no-]http-service --[no-]mqtt-outbox --show-services\n"
                "  --services-page ota|settings|diagnostics|state|mdns|http|outbox\n"
                "  --[no-]ota-auto-start --ota-url HTTPS_URL --ota-ca-certificate FILE\n"
                "  --ota-flash-capacity-mib 0|2|4|8|16|32|64|128 --ota-slot-size-kib KIB (0: fit automatically)\n"
                "  --[no-]ota-require-signed --[no-]ota-auto-reboot\n"
                "  --settings-partition LABEL --settings-namespace NAME --[no-]settings-auto-start --[no-]settings-require-encryption\n"
                "  --diagnostics-interval-ms N --diagnostics-watchdog-timeout-ms N --[no-]diagnostics-core-dump\n"
                "  --[no-]diagnostics-auto-start --[no-]state-auto-start --state-queue-capacity N\n"
                "  --mdns-hostname LABEL --mdns-instance NAME --[no-]mdns-auto-start\n"
                "  --[no-]http-auto-start --[no-]http-tls --http-port N\n"
                "  --http-server-certificate FILE --http-private-key-file FILE --http-token-file FILE\n"
                "  --[no-]outbox-auto-start --outbox-directory PATH --outbox-max-bytes N --outbox-max-records N --outbox-retry-ms N\n"
                "  --trace|--no-trace --trace-stream|--no-trace-stream --trace-buffer EVENTS\n"
                "  --show-trace    Open tracing controls and the desktop viewer launcher\n"
                "  --qemu-trace|--no-qemu-trace  Open live trace automatically with QEMU\n"
                "  --qemu-trace-port PORT  Local QEMU trace port (default 45678)\n"
                "  --idf-path DIR --idf-python FILE --cmake FILE\n"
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
    if ((detail::managed_sntp(options) || detail::managed_mqtt(options) || detail::services_need_wifi(options)) && target_info(options.board).wifi) options.wifi = true;
    if (detail::mqtt_sync_required(options) || detail::services_need_time(options)) { options.sntp = true; options.sntp_sync_on_startup = true; }
    if (verify_mqtt_secrets && (!smoke || !headless || !options.mqtt_password_provided || !options.mqtt_agent))
        throw std::runtime_error("MQTT secret regression requires a headless smoke project, Agent and private password-file input.");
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
        try {
            BuildRequest editor_request;
            editor_request.project_directory = result.project_directory;
            editor_request.options = options;
            editor_request.tools = host.tools;
            const auto editor = configure_vscode_project(editor_request);
            auto& output = editor.configured ? std::cout : std::cerr;
            output << (editor.configured ? "VS Code setup: " : "Warning: VS Code setup: ") << editor.message << '\n';
        } catch (const std::exception& error) {
            // The project is valid even when local SDK/editor configuration
            // cannot be completed on a machine without an installed toolchain.
            std::cerr << "Warning: VS Code setup: " << error.what() << '\n';
        }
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
    if (show_boot_screen) ui->show_boot_screen();
    if (show_sntp) ui->show_sntp();
    if (show_network_services) ui->show_network_services();
    if (show_mqtt) ui->show_mqtt();
    if (show_services) ui->show_services(service_page);
    if (show_lvgl) ui->show_lvgl();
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
    unsigned mqtt_secret_stage = 0;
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
        if (verify_mqtt_secrets && complete && passed && mqtt_secret_stage < 2) {
            lv_lock(); ui->verify_mqtt_secret_regeneration(mqtt_secret_stage); lv_unlock();
            if (mqtt_secret_stage++ == 0) { completed_at = {}; continue; }
            std::cout << "MQTT private-secret commit and external-rotation preservation checks passed.\n";
        }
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

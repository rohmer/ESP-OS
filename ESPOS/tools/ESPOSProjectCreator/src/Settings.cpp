#include "Settings.h"
#include "SerialMonitor.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace espos::creator {
Options load_settings(const std::filesystem::path& path, Options defaults) {
    std::ifstream input(path, std::ios::binary);
    std::string header;
    if (!std::getline(input, header) || header != "ESPOS_PROJECT_CREATOR_SETTINGS 1") return defaults;
    std::string key, value;
    while (input >> key >> std::quoted(value)) {
        if (key == "source") defaults.source_root = std::filesystem::u8path(value);
        else if (key == "output") defaults.output_parent = std::filesystem::u8path(value);
        else if (key == "name") defaults.project_name = value;
        else if (key == "board") {
            try { defaults.board = board_for_target(value); }
            catch (const std::invalid_argument&) { /* Keep the default for unknown saved targets. */ }
        }
        else if (key == "profile" && (value == "minimal" || value == "full"))
            defaults.profile = value == "minimal" ? Profile::Minimal : Profile::Full;
        else if (key == "wifi" && (value == "0" || value == "1")) defaults.wifi = value == "1";
        else if (key == "lvgl" && (value == "0" || value == "1")) defaults.lvgl = value == "1";
        else if (key == "platformio" && (value == "0" || value == "1")) defaults.platformio = value == "1";
        else if (key == "task_scheduler" && (value == "0" || value == "1")) defaults.task_scheduler = value == "1";
        else if (key == "grasp" && (value == "0" || value == "1")) defaults.grasp = value == "1";
        else if (key == "vault" && (value == "0" || value == "1")) defaults.vault = value == "1";
        else if (key == "amqp" && (value == "0" || value == "1")) defaults.amqp = value == "1";
        else if (key == "coap" && (value == "0" || value == "1")) defaults.coap = value == "1";
        else if (key == "dds" && (value == "0" || value == "1")) defaults.dds = value == "1";
        else if (key == "lwm2m" && (value == "0" || value == "1")) defaults.lwm2m = value == "1";
        else if (key == "websocket" && (value == "0" || value == "1")) defaults.websocket = value == "1";
        else if (key == "fat_filesystem" && (value == "0" || value == "1")) defaults.fat_filesystem = value == "1";
        else if (key == "fat_backend") {
            try { defaults.fat_backend = fat_storage_for_name(value); } catch (const std::invalid_argument&) {}
        }
        else if (key == "fat_mount_path") defaults.fat_mount_path = value;
        else if (key == "fat_partition_label") defaults.fat_partition_label = value;
        else if (key == "fat_content_directory") defaults.fat_content_directory = std::filesystem::u8path(value);
        else if (key.rfind("fat_", 0) == 0) {
            int number = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) continue;
            if (key == "fat_partition_size_kib" && number >= 64 && number <= 16384 && number % 4 == 0)
                defaults.fat_partition_size_kib = static_cast<unsigned>(number);
            else if (key == "fat_sdmmc_width" && (number == 1 || number == 4)) defaults.fat_sdmmc_width = number;
            else if (key == "fat_sdmmc_slot" && number >= -1 && number <= 1) defaults.fat_sdmmc_slot = number;
            else if (key == "fat_sdspi_host" && (number == 2 || number == 3)) defaults.fat_sdspi_host = number;
            else if (number >= -1 && number <= 63) {
                const std::pair<const char*, int Options::*> pins[] = {
                    {"fat_sdmmc_clk", &Options::fat_sdmmc_clk}, {"fat_sdmmc_cmd", &Options::fat_sdmmc_cmd},
                    {"fat_sdmmc_d0", &Options::fat_sdmmc_d0}, {"fat_sdmmc_d1", &Options::fat_sdmmc_d1},
                    {"fat_sdmmc_d2", &Options::fat_sdmmc_d2}, {"fat_sdmmc_d3", &Options::fat_sdmmc_d3},
                    {"fat_sdspi_clk", &Options::fat_sdspi_clk}, {"fat_sdspi_mosi", &Options::fat_sdspi_mosi},
                    {"fat_sdspi_miso", &Options::fat_sdspi_miso}, {"fat_sdspi_cs", &Options::fat_sdspi_cs}};
                for (const auto& pin : pins) if (key == pin.first) defaults.*pin.second = number;
            }
        }
        else if (key == "core_mqtt" && (value == "0" || value == "1")) defaults.core_mqtt = value == "1";
        else if (key == "core_mqtt_agent" && (value == "0" || value == "1")) defaults.core_mqtt_agent = value == "1";
        else if (key == "core_sntp" && (value == "0" || value == "1")) defaults.core_sntp = value == "1";
        else if (key == "core_json" && (value == "0" || value == "1")) defaults.core_json = value == "1";
        else if (key == "core_pkcs11" && (value == "0" || value == "1")) defaults.core_pkcs11 = value == "1";
        else if (key == "trace_enabled" && (value == "0" || value == "1")) defaults.trace_enabled = value == "1";
        else if (key == "trace_stream" && (value == "0" || value == "1")) defaults.trace_stream = value == "1";
        else if (key == "trace_buffer_events") {
            unsigned count = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), count);
            if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && count >= 128 && count <= 4096)
                defaults.trace_buffer_events = count;
        }
    }
    if (defaults.profile == Profile::Minimal) defaults.lvgl = false;
    if (!target_info(defaults.board).wifi) defaults.wifi = false;
    if (defaults.core_mqtt_agent) defaults.core_mqtt = true;
    if (defaults.profile == Profile::Full) defaults.task_scheduler = true;
    if (defaults.vault || defaults.amqp || defaults.coap || defaults.dds || defaults.lwm2m || defaults.websocket || defaults.lvgl) defaults.grasp = true;
    return defaults;
}

HostPreferences load_host_preferences(const std::filesystem::path& path) {
    HostPreferences result;
    std::ifstream input(path, std::ios::binary);
    std::string header, key, value;
    if (!std::getline(input, header) || header != "ESPOS_PROJECT_CREATOR_SETTINGS 1") return result;
    while (input >> key >> std::quoted(value)) {
        if (key == "serial_port") result.serial_port = value;
        else if (key == "ui_format" && (value == "c" || value == "protobuf")) result.ui_format = value;
        else if (key == "qemu_trace" && (value == "0" || value == "1")) result.qemu_trace = value == "1";
        else if (key == "qemu_trace_port") {
            unsigned port = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), port);
            if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && port && port <= 65535)
                result.qemu_trace_port = port;
        }
        else if (key == "monitor_baud") {
            unsigned rate = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), rate);
            const auto& supported = serial_baud_rates();
            if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size()
                && std::find(supported.begin(), supported.end(), rate) != supported.end())
                result.monitor_baud = rate;
        }
        else if (key == "pio_executable") result.tools.platformio_executable = std::filesystem::u8path(value);
        else if (key == "idf_path") result.tools.idf_path = std::filesystem::u8path(value);
        else if (key == "idf_python") result.tools.idf_python = std::filesystem::u8path(value);
        else if (key == "cmake_executable") result.tools.cmake_executable = std::filesystem::u8path(value);
    }
    return result;
}

void save_settings(const std::filesystem::path& path, const Options& options, const HostPreferences& host) {
    if (path.empty()) return;
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    auto temporary = path;
    temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
    try {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << "ESPOS_PROJECT_CREATOR_SETTINGS 1\n"
               << "source " << std::quoted(options.source_root.u8string()) << '\n'
               << "output " << std::quoted(options.output_parent.u8string()) << '\n'
               << "name " << std::quoted(options.project_name) << '\n'
               << "board " << std::quoted(target_info(options.board).id) << '\n'
               << "profile " << std::quoted(options.profile == Profile::Minimal ? "minimal" : "full") << '\n'
               << "wifi " << std::quoted(options.wifi ? "1" : "0") << '\n'
               << "lvgl " << std::quoted(options.lvgl ? "1" : "0") << '\n'
               << "platformio " << std::quoted(options.platformio ? "1" : "0") << '\n'
               << "task_scheduler " << std::quoted(options.task_scheduler || options.profile == Profile::Full ? "1" : "0") << '\n'
               << "grasp " << std::quoted(options.grasp || options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || (options.lvgl && options.profile == Profile::Full) ? "1" : "0") << '\n'
               << "vault " << std::quoted(options.vault ? "1" : "0") << '\n'
               << "amqp " << std::quoted(options.amqp ? "1" : "0") << '\n'
               << "coap " << std::quoted(options.coap ? "1" : "0") << '\n'
               << "dds " << std::quoted(options.dds ? "1" : "0") << '\n'
               << "lwm2m " << std::quoted(options.lwm2m ? "1" : "0") << '\n'
               << "websocket " << std::quoted(options.websocket ? "1" : "0") << '\n'
               << "fat_filesystem " << std::quoted(options.fat_filesystem ? "1" : "0") << '\n'
               << "fat_backend " << std::quoted(fat_storage_name(options.fat_backend)) << '\n'
               << "fat_mount_path " << std::quoted(options.fat_mount_path) << '\n'
               << "fat_partition_label " << std::quoted(options.fat_partition_label) << '\n'
               << "fat_content_directory " << std::quoted(options.fat_content_directory.u8string()) << '\n'
               << "fat_partition_size_kib " << std::quoted(std::to_string(options.fat_partition_size_kib)) << '\n'
               << "fat_sdmmc_width " << std::quoted(std::to_string(options.fat_sdmmc_width)) << '\n'
               << "fat_sdmmc_slot " << std::quoted(std::to_string(options.fat_sdmmc_slot)) << '\n'
               << "fat_sdmmc_clk " << std::quoted(std::to_string(options.fat_sdmmc_clk)) << '\n'
               << "fat_sdmmc_cmd " << std::quoted(std::to_string(options.fat_sdmmc_cmd)) << '\n'
               << "fat_sdmmc_d0 " << std::quoted(std::to_string(options.fat_sdmmc_d0)) << '\n'
               << "fat_sdmmc_d1 " << std::quoted(std::to_string(options.fat_sdmmc_d1)) << '\n'
               << "fat_sdmmc_d2 " << std::quoted(std::to_string(options.fat_sdmmc_d2)) << '\n'
               << "fat_sdmmc_d3 " << std::quoted(std::to_string(options.fat_sdmmc_d3)) << '\n'
               << "fat_sdspi_host " << std::quoted(std::to_string(options.fat_sdspi_host)) << '\n'
               << "fat_sdspi_clk " << std::quoted(std::to_string(options.fat_sdspi_clk)) << '\n'
               << "fat_sdspi_mosi " << std::quoted(std::to_string(options.fat_sdspi_mosi)) << '\n'
               << "fat_sdspi_miso " << std::quoted(std::to_string(options.fat_sdspi_miso)) << '\n'
               << "fat_sdspi_cs " << std::quoted(std::to_string(options.fat_sdspi_cs)) << '\n'
               << "core_mqtt " << std::quoted(options.core_mqtt || options.core_mqtt_agent ? "1" : "0") << '\n'
               << "core_mqtt_agent " << std::quoted(options.core_mqtt_agent ? "1" : "0") << '\n'
               << "core_sntp " << std::quoted(options.core_sntp ? "1" : "0") << '\n'
               << "core_json " << std::quoted(options.core_json ? "1" : "0") << '\n'
               << "core_pkcs11 " << std::quoted(options.core_pkcs11 ? "1" : "0") << '\n'
               << "trace_enabled " << std::quoted(options.trace_enabled ? "1" : "0") << '\n'
               << "trace_stream " << std::quoted(options.trace_stream ? "1" : "0") << '\n'
               << "trace_buffer_events " << std::quoted(std::to_string(options.trace_buffer_events)) << '\n'
               << "serial_port " << std::quoted(host.serial_port) << '\n'
               << "monitor_baud " << std::quoted(std::to_string(host.monitor_baud)) << '\n'
               << "ui_format " << std::quoted(host.ui_format) << '\n'
               << "qemu_trace " << std::quoted(host.qemu_trace ? "1" : "0") << '\n'
               << "qemu_trace_port " << std::quoted(std::to_string(host.qemu_trace_port)) << '\n'
               << "pio_executable " << std::quoted(host.tools.platformio_executable.u8string()) << '\n'
               << "idf_path " << std::quoted(host.tools.idf_path.u8string()) << '\n'
               << "idf_python " << std::quoted(host.tools.idf_python.u8string()) << '\n'
               << "cmake_executable " << std::quoted(host.tools.cmake_executable.u8string()) << '\n';
        output.close();
        if (!output) throw std::runtime_error("Unable to save project creator settings");
#ifdef _WIN32
        bool replaced = false;
        for (unsigned attempt = 0; attempt < 8; ++attempt) {
            if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                replaced = true;
                break;
            }
            const auto error = GetLastError();
            if (attempt == 7 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION))
                break;
            // Indexers can briefly hold either file after a settings write.
            // Retry the same atomic replacement; preserve the old file on failure.
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!replaced)
            throw std::runtime_error("Unable to replace project creator settings");
#else
        std::filesystem::rename(temporary, path);
#endif
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}
}

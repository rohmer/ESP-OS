#include "ProjectGenerator.h"
#include "FatConfiguration.h"
#include "BootScreenConfiguration.h"
#include "SntpConfiguration.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"
#include "LvglConfiguration.h"
#include "Lwm2mLegacyHashes.h"
#include "WebSocketLegacyHashes.h"
#include "StartupLegacyHashes.h"
#include "NativeIdfLegacyHashes.h"

#include <algorithm>
#include <chrono>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <cerrno>
#include <stdio.h>
#endif

namespace espos::creator {
const std::vector<TargetInfo>& supported_targets()
{
    static const std::vector<TargetInfo> targets = {
        {Board::GenericS3, "esp32s3", "ESP32-S3", "xtensa-esp32s3-elf-gcc", false, true},
        {Board::CrowPanelP4, "esp32p4", "ESP32-P4", "riscv32-esp-elf-gcc", false, true},
        {Board::GenericEsp32, "esp32", "ESP32", "xtensa-esp32-elf-gcc", false, true},
        {Board::GenericS2, "esp32s2", "ESP32-S2", "xtensa-esp32s2-elf-gcc", false, true},
        {Board::GenericC2, "esp32c2", "ESP32-C2", "riscv32-esp-elf-gcc", false, true},
        {Board::GenericC3, "esp32c3", "ESP32-C3", "riscv32-esp-elf-gcc", false, true},
        {Board::GenericC5, "esp32c5", "ESP32-C5", "riscv32-esp-elf-gcc", false, true},
        {Board::GenericC6, "esp32c6", "ESP32-C6", "riscv32-esp-elf-gcc", false, true},
        {Board::GenericC61, "esp32c61", "ESP32-C61", "riscv32-esp-elf-gcc", false, true},
        {Board::GenericH2, "esp32h2", "ESP32-H2", "riscv32-esp-elf-gcc", false, false},
        {Board::GenericH21, "esp32h21", "ESP32-H21 (preview)", "riscv32-esp-elf-gcc", true, false},
        {Board::GenericH4, "esp32h4", "ESP32-H4 (preview)", "riscv32-esp-elf-gcc", true, false},
        {Board::GenericS31, "esp32s31", "ESP32-S31 (preview)", "riscv32-esp-elf-gcc", true, true},
    };
    return targets;
}

const TargetInfo& target_info(Board board)
{
    const auto& targets = supported_targets();
    const auto found = std::find_if(targets.begin(), targets.end(), [board](const TargetInfo& item) { return item.board == board; });
    if (found == targets.end()) throw std::invalid_argument("Select a supported ESP32 processor.");
    return *found;
}

Board board_for_target(const std::string& id)
{
    const auto& targets = supported_targets();
    const auto found = std::find_if(targets.begin(), targets.end(), [&](const TargetInfo& item) { return id == item.id; });
    if (found == targets.end()) throw std::invalid_argument("Unsupported ESP32 processor: " + id);
    return found->board;
}

namespace {
constexpr const char* network_components[] = {
    "esp_wifi", "wpa_supplicant", "lwip", "esp_netif", "esp_netif_stack",
    "esp_event", "esp_http_server", "nvs_flash", "esp_phy", "esp_coex"};
struct Library { const char* name; bool Options::*enabled; const char* source; bool vendor; };
constexpr Library libraries[] = {
    {"task_scheduler", &Options::task_scheduler, "components/task_scheduler", false},
    {"grasp", &Options::grasp, "components/grasp", false},
    {"vault", &Options::vault, "components/vault", false},
    {"amqp", &Options::amqp, "components/amqp", false},
    {"coap", &Options::coap, "components/coap", false},
    {"dds", &Options::dds, "components/dds", false},
    {"lwm2m", &Options::lwm2m, "components/lwm2m", false},
    {"websocket", &Options::websocket, "components/websocket", false},
    {"esphome_api", &Options::esphome_api, "components/esphome_api", false},
    {"mqtt", &Options::mqtt, "components/mqtt", false},
    {"mqtt_agent", &Options::mqtt_agent, "components/mqtt_agent", false},
    {"ddns", &Options::ddns, "components/ddns", false},
    {"upnp", &Options::upnp, "components/upnp", false},
    {"fat_filesystem", &Options::fat_filesystem, "components/fat_filesystem", false},
    {"sntp", &Options::sntp, "components/sntp", false},
    {"ota_manager", &Options::ota_manager, "components/ota_manager", false},
    {"runtime_settings", &Options::runtime_settings, "components/runtime_settings", false},
    {"diagnostics", &Options::diagnostics, "components/diagnostics", false},
    {"app_state", &Options::app_state, "components/app_state", false},
    {"mdns_service", &Options::mdns_service, "components/mdns_service", false},
    {"http_service", &Options::http_service, "components/http_service", false},
    {"mqtt_outbox", &Options::mqtt_outbox, "components/mqtt_outbox", false},
    {"core_mqtt", &Options::core_mqtt, "third_party/freertos_libraries/components/core_mqtt", true},
    {"core_mqtt_agent", &Options::core_mqtt_agent, "third_party/freertos_libraries/components/core_mqtt_agent", true},
    {"core_sntp", &Options::core_sntp, "third_party/freertos_libraries/components/core_sntp", true},
    {"core_json", &Options::core_json, "third_party/freertos_libraries/components/core_json", true},
    {"core_pkcs11", &Options::core_pkcs11, "third_party/freertos_libraries/components/core_pkcs11", true}};
bool library_enabled(const Options& options, const Library& library)
{
    return (library.enabled == &Options::sntp && (detail::mqtt_sync_required(options) || detail::services_need_time(options))) || options.*library.enabled || (library.enabled == &Options::core_mqtt && options.core_mqtt_agent)
        || (library.enabled == &Options::mqtt && (options.mqtt_agent || options.mqtt_outbox))
        || (library.enabled == &Options::mqtt_agent && options.mqtt_outbox)
        || (library.enabled == &Options::fat_filesystem && options.mqtt_outbox)
        || (library.enabled == &Options::task_scheduler && (options.profile == Profile::Full || options.sntp || options.mqtt_agent || options.mqtt_outbox || detail::services_need_time(options)))
        || (library.enabled == &Options::grasp && (detail::any_service_library(options) || options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || options.esphome_api || options.upnp || options.lvgl || options.sntp || options.mqtt || options.mqtt_agent));
}
bool grasp_selected(const Options& options)
{
    for (const auto& library : libraries)
        if (library.enabled == &Options::grasp) return library_enabled(options, library);
    return false;
}
const detail::ServiceLibrary* service_source(const fs::path& path)
{
    for (const auto& f : detail::service_libraries) {
        const auto component = fs::path("components") / f.key;
        const auto name = path.generic_u8string();
        if (name == component.generic_u8string() || name.rfind(component.generic_u8string()+"/",0) == 0) return &f;
    }
    return nullptr;
}
bool service_companion(const fs::path& path)
{
    if(path==fs::path("docs/services.md") || path==fs::path("docs/services-setup.md")) return true;
    const auto name=path.generic_u8string();
    for(const auto& f:detail::service_libraries) {
        std::string slug=f.key; std::replace(slug.begin(),slug.end(),'_','-');
        for(const auto& stem:{std::string(f.key),slug}) {
            if(name=="docs/"+stem+".md" || name=="examples/"+stem || name.rfind("examples/"+stem+"/",0)==0) return true;
        }
    }
    return path==fs::path("docs/mdns.md") || name=="examples/mdns" || name.rfind("examples/mdns/",0)==0;
}
std::uint64_t fingerprint(const fs::path& path);
void project_path(const fs::path& root, const fs::path& relative);
std::uint64_t lf_fingerprint(const fs::path& path);

std::string text(const fs::path& path) { return path.generic_u8string(); }

std::string without_legacy_ignore_blocks(std::string contents)
{
    for (const auto* name : {"PlatformIO", "pioarduino"}) {
        for (const auto* newline : {"\n", "\r\n"}) {
            const auto block = std::string("# ") + name + " build output and per-environment configuration" + newline +
                ".pio/" + newline + "sdkconfig.espos" + newline + "sdkconfig.espos.old" + newline;
            std::size_t offset = 0;
            while ((offset = contents.find(block, offset)) != std::string::npos) {
                if (offset && contents[offset - 1] != '\n') { ++offset; continue; }
                contents.erase(offset, block.size());
            }
        }
    }
    return contents;
}

bool legacy_startup_source(const fs::path& relative, const fs::path& source, std::uint64_t hash)
{
    // Early stock exports contain mixed LF/CRLF endings. Normalize only for
    // matching known historical content; ownership/concurrent-edit checks must
    // keep their exact byte fingerprints.
    return detail::legacyStartupSource(text(relative), hash) ||
           detail::legacyStartupSource(text(relative), lf_fingerprint(source));
}

bool same_component(const fs::path& left, const fs::path& right)
{
#ifdef _WIN32
    auto a = left.native(), b = right.native();
    std::transform(a.begin(), a.end(), a.begin(), [](wchar_t c) { return std::towlower(c); });
    std::transform(b.begin(), b.end(), b.begin(), [](wchar_t c) { return std::towlower(c); });
    return a == b;
#else
    return left == right;
#endif
}

bool within(const fs::path& path, const fs::path& parent)
{
    auto child = path.begin();
    for (auto ancestor = parent.begin(); ancestor != parent.end(); ++ancestor, ++child) {
        if (child == path.end() || !same_component(*child, *ancestor)) return false;
    }
    return true;
}

bool lwm2m_component_source(const fs::path& relative)
{
    return within(relative, fs::path("components/lwm2m")) &&
        !within(relative, fs::path("components/lwm2m/vendor"));
}

bool lwm2m_companion_source(const fs::path& relative)
{
    return relative == fs::path("docs/lwm2m.md") || relative == fs::path("docs/lwm2m-security.md") ||
        within(relative, fs::path("examples/lwm2m"));
}

bool websocket_component_source(const fs::path& relative)
{
    return within(relative, fs::path("components/websocket"));
}

bool websocket_companion_source(const fs::path& relative)
{
    return relative == fs::path("docs/websocket.md") || relative == fs::path("docs/websocket-server.md") ||
        within(relative, fs::path("examples/websocket"));
}

bool esphome_api_source(const fs::path& relative)
{
    return within(relative, fs::path("components/esphome_api"));
}

bool esphome_api_companion(const fs::path& relative)
{
    return relative == fs::path("docs/esphome-api.md") || within(relative, fs::path("examples/esphome_api"));
}

const char* discovery_library(const fs::path& relative)
{
    for (const auto* name : {"ddns", "upnp", "mqtt", "mqtt_agent"})
        if (within(relative, fs::path("components") / name) ||
            relative == fs::path("docs") / (std::string(name) + ".md") ||
            (std::string(name) == "mqtt_agent" && relative == fs::path("docs/mqtt-agent.md")) ||
            (std::string(name) == "mqtt" && relative == fs::path("docs/mqtt-setup.md")) ||
            within(relative, fs::path("examples") / name)) return name;
    return nullptr;
}

bool discovery_selected(const Options& options, const char* name)
{
    const std::string family = name;
    return family == "ddns" ? options.ddns : family == "upnp" ? options.upnp :
        family == "mqtt" ? options.mqtt || options.mqtt_agent : options.mqtt_agent;
}

bool grasp_component_source(const fs::path& relative)
{
    return within(relative, fs::path("components/grasp"));
}

bool native_peripheral_source(const fs::path& relative)
{
    return relative == fs::path("components/Drivers/CMakeLists.txt") ||
        relative == fs::path("components/Drivers/Peripherals.h") ||
        within(relative, fs::path("components/Drivers/ADC")) ||
        within(relative, fs::path("components/Drivers/DAC")) ||
        within(relative, fs::path("components/Drivers/GPTimer")) ||
        within(relative, fs::path("components/Drivers/GPIO")) ||
        within(relative, fs::path("components/Drivers/LEDC")) ||
        within(relative, fs::path("components/Drivers/RMT")) ||
        within(relative, fs::path("components/Drivers/PCNT")) ||
        within(relative, fs::path("components/Drivers/TWAI/TwaiController"));
}

bool native_peripheral_companion(const fs::path& relative)
{
    return relative == fs::path("docs/peripheral-drivers.md") ||
        within(relative, fs::path("examples/adc_dac")) ||
        within(relative, fs::path("examples/gptimer")) ||
        within(relative, fs::path("examples/gpio_ledc")) ||
        within(relative, fs::path("examples/rmt")) ||
        within(relative, fs::path("examples/pcnt")) ||
        within(relative, fs::path("examples/twai"));
}

bool keyboard_dependency_source(const fs::path& relative)
{
    return relative == fs::path("advanced-keyboard.lock.json") ||
        relative == fs::path("tools/advanced_keyboard_dependency.cmake") ||
        relative == fs::path("tools/setup_advanced_keyboard.py");
}

bool graphical_wifi_selected(const Options& options)
{
    return options.lvgl && options.wifi;
}

bool generic_full_flash(const Options& options)
{
    return options.profile == Profile::Full && options.board != Board::CrowPanelP4 &&
        !detail::advance7_display(options);
}

bool generic_flash_source(const fs::path& relative)
{
    return relative == fs::path("partitions.ngram.csv") || relative == fs::path("sdkconfig.ngram.defaults");
}

bool p4_framebuffer_selected(const Options& options)
{
    return options.lvgl && detail::effective_lvgl_board(options) == "crowpanel_p4";
}

bool p4_framebuffer_source(const fs::path& relative)
{
    return within(relative, fs::path("components/p4_framebuffer")) ||
        relative == fs::path("Keyboard/include/espos_keyboard/detail/DpiFramebuffer.h") ||
        relative == fs::path("Keyboard/include/espos_keyboard/detail/Rgb565WireFormat.h");
}

bool graphical_wifi_source_file(const fs::path& relative)
{
    return relative == fs::path("Keyboard/WifiSetupEsp.cpp") ||
        relative == fs::path("Keyboard/include/espos_keyboard/WifiSetup.h");
}

bool lvgl_configuration_source(const fs::path& relative)
{
    return p4_framebuffer_source(relative) || relative == fs::path("Keyboard/CustomDisplayEsp.cpp") || relative == fs::path("Keyboard/CrowPanelAdvance7DisplayEsp.cpp") ||
        relative == fs::path("Keyboard/include/espos_keyboard/CrowPanelAdvance7Display.h") ||
        relative == fs::path("Keyboard/include/espos_keyboard/detail/CrowPanelAdvance7.h") ||
        relative == fs::path("sdkconfig.crowpanel-advance7.defaults") || relative == fs::path("partitions.crowpanel-advance7.csv") ||
        (within(relative, fs::path("components/lovyangfx")) && !within(relative, fs::path("components/lovyangfx/upstream")));
}

bool startup_source(const fs::path& relative)
{
    for (const auto* path : {"CMakeLists.txt", "main/CMakeLists.txt", "main/main.cpp", "main/minimal.cpp",
            "main/Startup.h", "main/Startup.cpp", "main/StartupPlan.h", "main/StartupPlan.cpp",
            "main/StartupProgress.h", "main/StartupProgress.cpp", "main/NetworkServices.h", "main/NetworkServices.cpp", "main/MqttStartup.h", "main/MqttStartup.cpp", "main/OptionalServices.h", "main/OptionalServices.cpp", "tools/python/boot_screen_assets.py",
            "main/WifiStartup.h", "main/OOBE_AP.cpp", "Keyboard/CMakeLists.txt",
            "Keyboard/AdvancedKeyboard/CMakeLists.txt",
            "Keyboard/StartupEsp.cpp", "Keyboard/QemuStartupEsp.cpp", "Keyboard/GeneratedUIStartup.cpp",
            "Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h",
            "Keyboard/CrowPanelDisplayEsp.cpp", "Keyboard/include/espos_keyboard/Startup.h",
            "Keyboard/QemuDisplayEsp.cpp", "Keyboard/include/espos_keyboard/DisplayPort.h",
            "Keyboard/include/espos_keyboard/detail/StartupController.h",
            "Keyboard/include/espos_keyboard/detail/BootScreen.h", "Keyboard/include/espos_keyboard/detail/UiRuntime.h",
            "Keyboard/include/espos_keyboard/detail/LvglMemory.h",
            "Keyboard/include/espos_keyboard/detail/LvglDrawMemory.h",
            "Keyboard/include/espos_keyboard/detail/DisplayDrawBuffer.h",
            "Keyboard/include/espos_keyboard/detail/RgbFramebuffer.h",
            "components/Configuration/ConfiguredDrivers.h", "components/Configuration/ConfiguredDrivers.cpp",
            "components/Configuration/ConfigurationRuntime.h", "components/espos_trace/CMakeLists.txt",
            "components/espos_trace/include/espos/Trace.h", "components/espos_trace/src/trace_capture.c",
            "components/espos_trace/src/trace_startup.c", "components/GeneratedUI/_espos/GeneratedUIStartup.cpp",
            "components/cron_scheduler/CMakeLists.txt", "components/cron_scheduler/src/CronScheduler.cpp",
            "components/cron_scheduler/src/CronStartup.cpp", "components/ngram_trie/CMakeLists.txt",
            "components/ngram_trie/benchmark.cpp", "components/ngram_trie/include/ngram_trie/benchmark_startup.h"})
        if (relative == fs::path(path)) return true;
    return p4_framebuffer_source(relative) || keyboard_dependency_source(relative) ||
        within(relative, fs::path("components/aspect")) || within(relative, fs::path("components/sntp"));
}

bool startup_companion(const fs::path& relative)
{
    if (relative == fs::path("docs/p4-framebuffer.md")) return true;
    return relative == fs::path("docs/startup.md") || relative == fs::path("docs/sntp.md") || relative == fs::path("docs/network-services.md") ||
        relative == fs::path("docs/wifi-setup.md") || within(relative, fs::path("examples/sntp"));
}

bool startup_entry_point(const fs::path& relative)
{
    return relative == fs::path("main/main.cpp") || relative == fs::path("main/minimal.cpp");
}

bool startup_source_active(const fs::path& relative, const Options& options)
{
    if (relative == fs::path("main/OptionalServices.h") || relative == fs::path("main/OptionalServices.cpp")) return detail::managed_services(options);
    if (relative == fs::path("main/MqttStartup.h") || relative == fs::path("main/MqttStartup.cpp"))
        return detail::managed_mqtt(options);
    if (relative == fs::path("main/NetworkServices.h") || relative == fs::path("main/NetworkServices.cpp"))
        return detail::managed_network_services(options);
    if (p4_framebuffer_source(relative)) return p4_framebuffer_selected(options);
    if (within(relative, fs::path("Keyboard"))) return options.lvgl;
    if (within(relative, fs::path("components/GeneratedUI"))) return options.lvgl;
    if (within(relative, fs::path("components/sntp"))) return options.sntp;
    if (within(relative, fs::path("components/espos_trace"))) return options.trace_enabled;
    if (within(relative, fs::path("components/Configuration"))) return options.profile == Profile::Full;
    if (within(relative, fs::path("components/ngram_trie"))) return options.profile == Profile::Full;
    if (relative == fs::path("main/OOBE_AP.cpp") || relative == fs::path("main/WifiStartup.h")) return options.wifi;
    return true;
}

bool grasp_companion_source(const fs::path& relative)
{
    return relative == fs::path("docs/memory-management.md") || within(relative, fs::path("examples/grasp"));
}

bool legacy_grasp_json_source(const fs::path& relative, std::uint64_t hash)
{
    struct Legacy { const char* path; std::uint64_t lf, crlf; };
    constexpr Legacy originals[] = {
        {"components/grasp/CMakeLists.txt", 0x762a28eff4f03641ull, 0x4dbd24510b971e4dull},
        {"components/grasp/include/Grasp.h", 0x030e3517fc6f2df2ull, 0x418e3ba68e7818e5ull},
        {"components/grasp/include/grasp/arduinojson/Allocator.h", 0xa0e964a7887ac06aull, 0x6499414bf8f77059ull},
        {"components/grasp/README.md", 0xc0f969cb4e788d58ull, 0x5a7bc9fadd4f552dull},
        {"docs/memory-management.md", 0xd5452c90e049b835ull, 0x10b1003a24da0163ull},
    };
    return std::any_of(std::begin(originals), std::end(originals), [&](const Legacy& item) {
        return relative == fs::path(item.path) && (hash == item.lf || hash == item.crlf);
    });
}

bool grasp_json_integration_source(const fs::path& relative)
{
    return relative == fs::path("components/grasp/CMakeLists.txt") ||
        relative == fs::path("components/grasp/include/Grasp.h") ||
        relative == fs::path("components/grasp/include/grasp/json/Json.h") ||
        relative == fs::path("components/grasp/NLOHMANN_UPSTREAM.json") ||
        within(relative, fs::path("components/grasp/third_party/nlohmann"));
}

bool same_path(const fs::path& left, const fs::path& right)
{
    return within(left, right) && within(right, left);
}

std::string read_file(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read " + text(path));
    std::string value{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (file.bad()) throw std::runtime_error("Read failed: " + text(path));
    return value;
}

bool aspect_startup_source(const fs::path& root)
{
    const auto source = root / "main/Startup.cpp";
    return fs::is_regular_file(source) && read_file(source).find("ESPOS_ASPECT_STARTUP v1") != std::string::npos;
}

bool graphical_boot_source(const fs::path& root)
{
    const auto source = root / "main/Startup.cpp";
    return fs::is_regular_file(source) && read_file(source).find("ESPOS_LVGL_BOOT_SCREEN v1") != std::string::npos;
}

bool graphical_wifi_source(const fs::path& root)
{
    const auto source = root / "main/Startup.cpp";
    return fs::is_regular_file(source) && read_file(source).find("ESPOS_LVGL_WIFI_SETUP v1") != std::string::npos;
}

bool boot_branding_source(const fs::path& root)
{
    const auto source = root / "tools/python/espos_config.py";
    return fs::is_regular_file(source) && read_file(source).find("ESPOS_BOOT_SCREEN_CONFIGURATION v1") != std::string::npos;
}
bool sntp_source(const fs::path& root)
{
    const auto source = root / "tools/python/espos_config.py";
    return fs::is_regular_file(source) && read_file(source).find("ESPOS_SNTP_CONFIGURATION v1") != std::string::npos;
}
bool live_wifi_readiness_api(const std::string& contents)
{
    static const std::regex api(R"(\bwifi_station_has_ip\s*\(\s*\)\s*noexcept\b)");
    return std::regex_search(contents, api);
}

bool ui_startup_ready_api(const std::string& contents, bool boot_screen = false)
{
    const bool ready = contents.find("begin_startup(") != std::string::npos &&
        contents.find("startup_status(") != std::string::npos && contents.find("stop_startup(") != std::string::npos;
    return ready && (!boot_screen ||
        (contents.find("begin_boot_screen(") != std::string::npos &&
         contents.find("boot_screen_status(") != std::string::npos &&
         contents.find("update_boot_progress(") != std::string::npos &&
         contents.find("finish_boot_screen(") != std::string::npos &&
         contents.find("stop_application_startup(") != std::string::npos));
}

void write_file(const fs::path& path, const std::string& value)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.write(value.data(), static_cast<std::streamsize>(value.size()));
    file.close();
}

std::string quoted(const std::string& value)
{
    std::ostringstream out;
    out << '"';
    for (unsigned char character : value) {
        switch (character) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (character < 32) out << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << int(character);
            else out << character;
        }
    }
    out << '"';
    return out.str();
}

const char* target(const Options& options)
{
    return target_info(options.board).id;
}

bool valid_name(const std::string& name)
{
    if (name.empty() || name.size() > 63) return false;
    const auto alphanumeric = [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (!alphanumeric(static_cast<unsigned char>(name.front()))) return false;
    if (!std::all_of(name.begin(), name.end(), [&](unsigned char c) { return alphanumeric(c) || c == '-' || c == '_'; })) return false;
    if (name == "con" || name == "prn" || name == "aux" || name == "nul") return false;
    if (name.size() == 4 && (name.substr(0, 3) == "com" || name.substr(0, 3) == "lpt")
        && name[3] >= '1' && name[3] <= '9') return false;
    return true;
}

void cancelled(const std::atomic_bool* cancel)
{
    if (cancel && cancel->load()) throw std::runtime_error("Project generation cancelled.");
}

#if defined(_WIN32)
std::wstring move_path(const fs::path& path)
{
    // Fallback backups can name individual files below a much longer backup
    // prefix. Normalize before adding the extended Win32 namespace prefix.
    auto native = fs::absolute(path).lexically_normal().make_preferred().wstring();
    if (native.rfind(L"\\\\?\\", 0) == 0) return native;
    if (native.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + native.substr(2);
    return L"\\\\?\\" + native;
}
#endif

void publish(const fs::path& stage, const fs::path& destination, const std::atomic_bool* cancel)
{
    // A check followed by std::filesystem::rename can replace a directory
    // created concurrently on POSIX. Use each platform's exclusive rename.
#if defined(_WIN32)
    const auto source_path = move_path(stage);
    const auto target_path = move_path(destination);
    DWORD error = ERROR_SUCCESS;
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        cancelled(cancel);
        if (MoveFileW(source_path.c_str(), target_path.c_str())) return;
        error = GetLastError();
        if (attempt == 9 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION)) break;
        std::error_code status_error;
        if (fs::exists(fs::symlink_status(destination, status_error))) break;
        // File indexers and cloud-sync clients can briefly hold freshly written
        // staging files open. Retry only the same exclusive rename; an existing
        // destination is never replaced and persistent failures remain errors.
        std::this_thread::sleep_for(std::chrono::milliseconds(25 * (attempt + 1)));
    }
    throw std::system_error(static_cast<int>(error), std::system_category(),
        "Cannot move " + text(stage) + " to " + text(destination) + "; existing output was preserved");
#elif defined(__linux__) && defined(SYS_renameat2)
    if (::syscall(SYS_renameat2, AT_FDCWD, stage.c_str(), AT_FDCWD, destination.c_str(), RENAME_NOREPLACE) != 0)
        throw std::system_error(errno, std::generic_category(), "Cannot exclusively publish project; existing output was preserved");
#elif defined(__APPLE__)
    if (::renamex_np(stage.c_str(), destination.c_str(), RENAME_EXCL) != 0)
        throw std::system_error(errno, std::generic_category(), "Cannot exclusively publish project; existing output was preserved");
#else
    throw std::runtime_error("This platform does not provide the exclusive directory rename required for project generation.");
#endif
}

bool git_metadata(const fs::path& relative)
{
    for (const auto& part : relative) {
        auto name = part.u8string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name == ".git") return true;
    }
    return false;
}

bool excluded(const fs::path& relative)
{
    if (git_metadata(relative)) return true;
    // Component tests have independent SDK configurations and build trees.
    // Export production components without their local test workspaces.
    for (const auto* tests : {"components/Drivers/tests", "components/espos_trace/tests", "components/cron_scheduler/tests", "components/grasp/tests", "components/vault/tests", "components/aspect/tests", "components/amqp/tests", "components/coap/tests", "components/dds/tests", "components/lwm2m/tests", "components/websocket/tests", "components/esphome_api/tests", "components/ddns/tests", "components/upnp/tests", "components/mqtt/tests", "components/mqtt_agent/tests", "components/fat_filesystem/tests"})
        if (relative == fs::path(tests) || relative.generic_u8string().rfind(std::string(tests) + "/", 0) == 0) return true;
    for (const auto& part : relative) {
        auto name = part.u8string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name == ".svn" || name == "build" || name == "bin"
            || name == "obj" || name == "cmakefiles" || name == "__pycache__"
            || name == "managed_components" || name == ".vs" || name == ".vscode"
            || name == ".idea" || name == ".venv" || name == "venv" || name == ".espressif") return true;
    }
    auto name = relative.filename().u8string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name == "sdkconfig" || name == "sdkconfig.old" || name == "dependencies.lock"
        || name == "cmakeuserpresets.json" || name == "cmakecache.txt" || name == "compile_commands.json"
        || name == ".env" || name.rfind(".env.", 0) == 0 || name.rfind("credentials", 0) == 0
        || name.rfind("secrets", 0) == 0 || name == "settings.json") return true;
    auto extension = relative.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".pyc" || extension == ".pyo" || extension == ".log" || extension == ".user"
        || extension == ".suo" || extension == ".o" || extension == ".obj" || extension == ".elf"
        || extension == ".exe" || extension == ".pem" || extension == ".key" || extension == ".pfx"
        || extension == ".p12" || extension == ".bak" || extension == ".tmp";
}

void regular_source(const fs::path& path, const fs::path& root)
{
    const auto status = fs::symlink_status(path);
    if (fs::is_symlink(status)) throw std::runtime_error("Source links cannot be exported: " + text(path));
    // Windows directory junctions are not always reported as symlinks. Cloud
    // placeholders remain allowed because they do not redirect the path.
    if (!same_path(fs::canonical(path), path.lexically_normal()) || !within(path, root))
        throw std::runtime_error("Source path redirects outside its expected location: " + text(path));
    if (!fs::is_directory(status) && !fs::is_regular_file(status))
        throw std::runtime_error("Unsupported source file type: " + text(path));
}

struct Item {
    fs::path source, relative;
    std::uintmax_t bytes = 0;
    std::optional<std::string> generated;
};

void add_tree(std::vector<Item>& items, const fs::path& root, const fs::path& relative, bool required);

std::string file_inventory(const std::string& contents)
{
    const std::regex field(R"JSON("files"\s*:\s*\[)JSON");
    std::smatch match;
    if (!std::regex_search(contents, match, field)) throw std::runtime_error("Vendored source manifest has no files array.");
    const auto start = static_cast<std::size_t>(match.position() + match.length());
    unsigned depth = 1;
    bool in_string = false, escaped = false;
    for (std::size_t position = start; position < contents.size(); ++position) {
        const auto character = contents[position];
        if (in_string) {
            if (escaped) escaped = false;
            else if (character == '\\') escaped = true;
            else if (character == '"') in_string = false;
        } else if (character == '"') in_string = true;
        else if (character == '[') ++depth;
        else if (character == ']' && --depth == 0) return contents.substr(start, position - start);
    }
    throw std::runtime_error("Vendored source manifest has an unterminated files array.");
}

void add_file(std::vector<Item>& items, const fs::path& root, const fs::path& relative, bool required = true, bool pinned = false)
{
    // A submodule's .git is a pointer file; a nested clone uses a directory.
    // Neither may bypass this rule through a pinned upstream inventory.
    if (git_metadata(relative)) {
        if (pinned) throw std::runtime_error("Pinned source inventory contains Git metadata: " + text(relative));
        return;
    }
    const auto source = root / relative;
    if (!fs::exists(source)) {
        if (required) throw std::runtime_error("Required ESPOS source is missing: " + text(relative));
        return;
    }
    regular_source(source, root);
    if (!fs::is_regular_file(source)) throw std::runtime_error("Expected a source file: " + text(relative));
    if (pinned || !excluded(relative)) items.push_back({source, relative, fs::file_size(source), {}});
}

void add_vendor(std::vector<Item>& items, const fs::path& root, const fs::path& relative,
                const fs::path& inventory = {})
{
    // Vendored manifests intentionally include upstream editor configuration,
    // binary fixtures and radio archives. Copy their explicit inventory rather
    // than filtering those files or including unlisted local settings.
    const auto manifest = inventory.empty() ? relative / "UPSTREAM.json" : inventory;
    regular_source(root / manifest, root);
    const auto contents = file_inventory(read_file(root / manifest));
    const std::regex field(R"JSON("path"\s*:\s*")JSON");
    std::set<fs::path> seen;
    for (std::sregex_iterator it(contents.begin(), contents.end(), field), end; it != end; ++it) {
        const auto start = static_cast<std::size_t>(it->position() + it->length());
        const auto finish = contents.find('"', start);
        if (finish == std::string::npos) throw std::runtime_error("Invalid pinned file inventory: " + text(manifest));
        const auto name = contents.substr(start, finish - start);
        // The pinned inventories use plain relative POSIX paths. Refuse any
        // changed format rather than guessing at JSON escapes or path traversal.
        if (name.empty() || name.find_first_of("\\:\n\r\t") != std::string::npos)
            throw std::runtime_error("Unsupported pinned source path: " + name);
        const auto path = fs::u8path(name);
        if (path.is_absolute() || path.has_root_name()) throw std::runtime_error("Absolute pinned source path refused.");
        for (const auto& part : path) if (part == ".." || part == ".") throw std::runtime_error("Pinned source traversal refused.");
        if (!seen.insert(path).second || path == "UPSTREAM.json") throw std::runtime_error("Duplicate pinned source path refused.");
        add_file(items, root, relative / path, true, true);
    }
    if (seen.empty()) throw std::runtime_error("No pinned source files were found in " + text(manifest));
    add_file(items, root, manifest);
    add_file(items, root, relative / "README.ESPOS.md", false);
    add_file(items, root, relative / "vendor.py", false);

    // Preserve deliberate local source additions while the inventory above
    // protects pinned metadata from generic settings/build exclusions.
    std::vector<Item> additions;
    add_tree(additions, root, relative, true);
    std::set<fs::path> included;
    for (const auto& item : items) included.insert(item.relative);
    for (auto& item : additions) if (included.insert(item.relative).second) items.push_back(std::move(item));
}

void add_tree(std::vector<Item>& items, const fs::path& root, const fs::path& relative, bool required = true)
{
    const auto directory = root / relative;
    if (!fs::exists(directory)) {
        if (required) throw std::runtime_error("Required ESPOS directory is missing: " + text(relative));
        return;
    }
    regular_source(directory, root);
    for (fs::recursive_directory_iterator it(directory), end; it != end; ++it) {
        const auto child = it->path().lexically_relative(root);
        if (excluded(child)) {
            if (it->is_directory()) it.disable_recursion_pending();
            continue;
        }
        regular_source(it->path(), root);
        if (it->is_regular_file()) items.push_back({it->path(), child, it->file_size(), {}});
    }
}

void add_generated(std::vector<Item>& items, const fs::path& relative, std::string contents)
{
    const auto bytes = contents.size();
    items.push_back({{}, relative, bytes, std::move(contents)});
}

std::string preset_defaults(const Options& options)
{
    if (detail::any_service_library(options)) return "sdkconfig.project.defaults";
    if (detail::flash_storage(options)) return "sdkconfig.project.defaults";
    if (options.lvgl && options.lvgl_draw_buffers_in_psram) return "sdkconfig.project.defaults";
    if (detail::advance7_display(options)) return "sdkconfig.crowpanel-advance7.defaults";
    if (options.board == Board::CrowPanelP4) {
        if (options.profile == Profile::Minimal) return "examples/freertos-crowpanel.defaults";
        if (options.lvgl) return "sdkconfig.crowpanel.defaults";
    }
    return "sdkconfig.project.defaults";
}

std::string presets(const Options& options)
{
    return "{\n  \"version\": 3,\n  \"cmakeMinimumRequired\": {\"major\": 3, \"minor\": 22, \"patch\": 0},\n"
        "  \"configurePresets\": [{\n    \"name\": \"espos\",\n    \"displayName\": " + quoted(options.project_name) + ",\n"
        "    \"generator\": \"Ninja\",\n    \"binaryDir\": \"${sourceDir}/build\",\n"
        "    \"cacheVariables\": {\n      \"IDF_TARGET\": " + quoted(target(options)) + ",\n"
        "      \"SDKCONFIG\": \"${sourceDir}/sdkconfig\",\n"
        "      \"ESPOS_CONFIG\": \"${sourceDir}/espos.yaml\",\n"
        "      \"SDKCONFIG_DEFAULTS\": " + quoted("${sourceDir}/" + preset_defaults(options)) + "\n    }\n  }],\n"
        "  \"buildPresets\": [{\"name\": \"espos\", \"configurePreset\": \"espos\"}]\n}\n";
}

std::string project_defaults(const Options& options)
{
    std::string value = "# Defaults for this generated ESPOS project.\n";
    if (generic_full_flash(options))
        value += "# Full generic firmware requires at least 4 MiB of flash.\nCONFIG_ESPTOOLPY_FLASHSIZE_4MB=y\n";
    if (detail::advance7_display(options)) {
        std::istringstream input(read_file(options.source_root / "sdkconfig.crowpanel-advance7.defaults"));
        for (std::string line; std::getline(input, line);)
            if (line.find("CONFIG_PARTITION_TABLE_") == std::string::npos) value += line + "\n";
    }
    if ((detail::any_service_library(options) || detail::flash_storage(options) || (options.lvgl && options.lvgl_draw_buffers_in_psram)) && options.board == Board::CrowPanelP4) {
        // Keep the board's PSRAM/display defaults while replacing only its
        // partition selection in the native ESP-IDF defaults file.
        const auto board_defaults = options.profile == Profile::Minimal ? "examples/freertos-crowpanel.defaults" :
            (options.lvgl ? "sdkconfig.crowpanel.defaults" : "");
        if (*board_defaults) {
            std::istringstream input(read_file(options.source_root / board_defaults));
            for (std::string line; std::getline(input, line);)
                if (line.find("CONFIG_PARTITION_TABLE_") == std::string::npos &&
                    (options.fat_content_directory.empty() || line.find("CONFIG_FATFS_LFN_") == std::string::npos)) value += line + "\n";
        }
    }
    if (options.websocket)
        value += "CONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT=y\nCONFIG_MBEDTLS_SSL_PROTO_TLS1_2=y\n";
    if (options.board == Board::CrowPanelP4) {
        value += "CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y\nCONFIG_ESP32P4_SELECTS_REV_LESS_V3=y\nCONFIG_ESP32P4_REV_MIN_100=y\n";
        if (options.profile == Profile::Full && !detail::flash_storage(options))
            value += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.crowpanel.csv\"\n";
    } else if (options.profile == Profile::Full && !detail::flash_storage(options)) {
        value += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"" +
            std::string(detail::advance7_display(options) ? "partitions.crowpanel-advance7.csv" : "partitions.ngram.csv") + "\"\n";
    }
    if (detail::flash_storage(options))
        value += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.fat.csv\"\n";
    if (detail::flash_storage(options) && !options.fat_content_directory.empty())
        value += "CONFIG_FATFS_LFN_HEAP=y\n";
    if (options.lvgl && options.lvgl_draw_buffers_in_psram) {
        value += "# LVGL draw buffers require initialized external RAM.\nCONFIG_SPIRAM=y\nCONFIG_SPIRAM_BOOT_INIT=y\n";
        if (detail::lvgl_psram_mode_selectable(options) && options.lvgl_psram_mode != "automatic")
            value += std::string("# PSRAM bus mode is independent of the display resolution.\nCONFIG_SPIRAM_MODE_") +
                (options.lvgl_psram_mode == "octal" ? "OCT" : "QUAD") + "=y\n";
    }
    if (options.ota_manager || (options.diagnostics && options.diagnostics_core_dump)) {
        std::istringstream input(value); std::string filtered;
        for(std::string line;std::getline(input,line);) if(line.rfind("CONFIG_PARTITION_TABLE_",0)!=0 && line.rfind("CONFIG_ESPTOOLPY_FLASHSIZE_",0)!=0) filtered+=line+"\n";
        value=std::move(filtered);
    }
    return value + detail::service_sdkconfig(options);
}

std::string instructions(const Options& options)
{
    const bool aspect_boot = aspect_startup_source(options.source_root);
    std::string value = "# " + options.project_name + "\n\nGenerated ESPOS firmware for ";
    value += std::string(target_info(options.board).label) + ".\n";
    if (detail::any_service_library(options)) value += "\nDevice service startup and limits are configured under `services` in `espos.yaml`; inclusion stays under `libraries`. See [service setup](docs/services-setup.md) for OTA partitions, HTTPS trust, project-local credentials, runtime settings, diagnostics, application state, mDNS and the persistent MQTT outbox. OTA waits for an explicit request; HTTP and outbox automatic startup require their prerequisites and explicit configuration.\n";
    value += "\nInstall ESP-IDF 6.1.x and activate its development environment (ESP-IDF terminal on Windows; source export.sh on Linux/macOS). "
        "CMake 3.22 or newer, Ninja, the matching Espressif target toolchain, and the IDF Python environment are required.\n\n"
        "From this project directory:\n\n```sh\npython -m pip install -r tools/python/requirements.txt\n";
    const bool pinned_keyboard = fs::is_regular_file(options.source_root / "tools/advanced_keyboard_dependency.cmake");
    if (pinned_keyboard && (options.profile == Profile::Full || options.lvgl))
        value += "python tools/setup_advanced_keyboard.py --project-root . --kind espos --init\n";
    value += "cmake --preset espos\ncmake --build --preset espos\n```\n\n"
        "The selected target and board defaults are recorded in CMakePresets.json. "
        "Use the activated ESP-IDF environment for every command. After building, idf.py -B build flash monitor can program a connected board. "
        "Generating and building this project does not flash hardware.\n\n"
        "Edit espos.yaml to configure the application. The minimal profile runs one statically allocated ESP-OS task. "
        "Every profile also starts the built-in core-0 cron scheduler and its callback worker; see docs/cron-scheduler.md. "
        "The Libraries selections add Task Scheduler, Grasp, Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket, ESPHome API, DDNS, UPnP and FAT filesystem dependencies to the application; see docs/core-libraries.md. "
        "Grasp is selected by default for application dynamic memory, internal RAM and PSRAM; see docs/memory-management.md. "
        "Vault provides password hashing; see docs/vault.md. ";
    if (generic_full_flash(options))
        value += "The generic Full profile requires at least 4 MiB of flash. Its factory application partition is 3 MiB "
            "at 0x10000 and its read-only n-gram partition is 128 KiB at 0x310000. "
            "This differs from older 1 MiB application layouts; rebuild and upload the matching partition table and n-gram image together. ";
    if (pinned_keyboard)
        value += "AdvancedKeyboard is an external Git checkout pinned by advanced-keyboard.lock.json. "
            "Full profiles require it even without LVGL. Project Creator's native Build preparation initializes it when needed; "
            "install Git and allow the first dependency fetch. Existing edited or mismatched checkouts are preserved and rejected. ";
    value += aspect_boot ?
        "Aspect manages startup dependencies and readiness in both profiles; its Grasp dependency is built in even when the application Grasp selection is off. See docs/startup.md and docs/aspect.md. " :
        "Aspect is available for application lifecycle/dependency orchestration; see docs/aspect.md. ";
    if (graphical_boot_source(options.source_root))
        value += "When LVGL and a supported display port are enabled, an ESP-OS boot screen shows service startup text and readiness progress before handing over to the application UI. Startup errors remain visible; no additional setting is required. ";
    value += "AMQP 0-9-1 publishing and consuming with verified TLS is available through an amqp dependency; see docs/amqp.md. "
        "The native sntp library synchronizes system time on startup and daily when configured; both automatic flags may be cleared for application-owned Ethernet/manual use. Its Task Scheduler and Grasp dependencies are retained automatically. core_sntp remains a separate protocol-only library. See docs/sntp.md. "
        "CoAP datagram requests and responses are available through a coap dependency; see docs/coap.md. "
        "DDS-XRCE agent-based publishing and subscribing are available through a dds dependency; see docs/dds.md. "
        "LwM2M device management is available through a lwm2m dependency; see docs/lwm2m.md. "
        "WebSocket messaging is available through a websocket dependency; see docs/websocket.md. "
        "Home Assistant communication using the ESPHome native API is available through esphome_api; see docs/esphome-api.md. The application supplies networking and explicitly starts the API server. ";
    if (options.ddns) value += detail::managed_ddns(options) ? "DDNS publishes and refreshes the configured hostname after Wi-Fi IP readiness. See docs/ddns.md. " : "DDNS is included for caller-started networking. See docs/ddns.md. ";
    if (options.upnp) value += detail::managed_upnp(options) ? "UPnP advertises the configured device after Wi-Fi IP readiness. See docs/upnp.md. " : "UPnP is included for caller-started networking. See docs/upnp.md. ";
    if (options.mqtt || options.mqtt_agent) value += "MQTT provides the Grasp-managed ESP-OS client; configure automatic MQTTAgent in Network > MQTT, or clear automatic startup for application-managed connections. See docs/mqtt.md and docs/mqtt-agent.md. ";
    value += aspect_boot ?
        "Configured FAT storage mounts before application startup through Aspect, with formatting disabled. A failed required mount blocks dependent services; see docs/startup.md and docs/fat-filesystem.md. " :
        "Configured FAT storage mounts before application startup using the SDK fat_filesystem adapter, with formatting disabled. Mount failures are logged and the application still starts; see docs/fat-filesystem.md. ";
    value += "Full enables the existing driver, scheduler, and trie services. LVGL and keyboard components are available on every processor; automatic display and keyboard startup currently uses the CrowPanel P4 drivers. "
        "Use ESPOS Project Creator's Regenerate project action after changing settings; it preserves application sources, backs up generated settings, "
        "and moves old build directories and SDK configuration aside so the new defaults apply. "
        "Owned and known pristine boot integration files are upgraded with backups; customized application entry points are preserved. Incompatible custom boot wiring must be merged before regeneration. "
        "For custom wiring, add the selected libraries to your calling component's REQUIRES or PRIV_REQUIRES.\n\n"
        "Bundled ESP-OS kernel source and its licenses are in third_party/freertos. Generic platform support comes from ESP-IDF.\n";
    if (options.wifi) value += "\nWi-Fi source, matching radio libraries and licenses are included in third_party/wifi. "
        "Espressif supplies the low-level radio implementation as precompiled libraries. "
        "No SSID or password is stored in the generated YAML; ESPOS uses its existing setup service.\n";
    else value += "\nWi-Fi is disabled and its source package was omitted. Regenerate with Wi-Fi selected to include its local components.\n";
    bool first_core_library = true;
    for (const auto& library : libraries) if (library.vendor && library_enabled(options, library)) {
        value += first_core_library ? "\nSelected optional libraries: " : ", ";
        value += library.name;
        first_core_library = false;
    }
    if (!first_core_library)
        value += ". Their source, ports and licenses are in third_party/freertos_libraries/components. "
            "These options provide libraries only; the application supplies transports and starts MQTT/SNTP operations. "
            "The MQTT Agent includes coreMQTT automatically.\n";
    bool first_application_library = true;
    for (const auto& library : libraries) if (!library.vendor && library_enabled(options, library)) {
        value += first_application_library ? "\nSelected ESP-OS libraries: " : ", ";
        value += library.name;
        first_application_library = false;
    }
    if (!first_application_library)
        value += ". Their production source and licenses are included under components. "
            "Task Scheduler is required by the full application. Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket and LVGL include Grasp automatically. "
            "The Task Scheduler checkbox controls independent FreeRTOS tasks; the boot cron scheduler remains built in.\n";
    if (options.trace_enabled)
        value += "\nApplication tracing is enabled. Capture settings are under trace in espos.yaml; "
                 "components/espos_trace contains the bounded recorder. See docs/tracing.md for markers and snapshots. "
                 "Open the separate ESP-OS Trace desktop tool from the original Project Creator Trace tab to view recordings.\n";
    if (detail::advance7_display(options))
        value += "\nThe Elecrow CrowPanel Advance 7-inch V1.3-V1.5 preset initializes its 800 x 480 RGB panel and touch using the bundled native ESP-IDF LovyanGFX port. "
            "Its N16R8 memory defaults select 16 MiB flash and OPI PSRAM, with an 8 MiB application slot.\n";
    else if (options.board == Board::CrowPanelP4) value += "\nESP32-P4 requires an external radio and a configured transport/backend. Selecting Wi-Fi includes the software but does not configure the companion-radio transport.\n";
    else value += "\nDisplay wiring and panel support are board-specific. This project does not initialize a display; connect an LVGL display and input driver for your board. Configure flash size and other hardware details using idf.py -B build menuconfig.\n";
    if (options.lvgl) {
        value += "\nThe pinned LVGL archive is downloaded on first configure. Keyboard layouts and an English 16 KiB prediction model are included; "
            "ADVANCED_KEYBOARD_MODELS can select other bundled language:size profiles subject to available flash.\n";
        if (options.board == Board::CrowPanelP4)
            value += "\nThe CrowPanel display profile uses its PSRAM/flash defaults and downloads the EK79007 LCD and GT911 touch dependencies through the ESP-IDF component manager.\n";
    }
    if (target_info(options.board).preview)
        value += "\nThis processor has preview support in ESP-IDF 6.1. Install its matching SDK/toolchain and use the native ESP-IDF workflow.\n";
    value += "\nThis export contains firmware sources and selected libraries. Desktop tools, corpora, existing builds, saved credentials and the source checkout's sdkconfig were excluded. "
        "project.json records the generation settings without machine-specific source paths.\n";
    return value;
}

struct Stage {
    fs::path path, parent;
    bool committed = false;
    ~Stage()
    {
        if (committed || path.empty()) return;
        try {
            // Only clean up our own newly created sibling stage. Resolve again
            // so a replaced junction cannot redirect recursive cleanup.
            if (same_path(fs::weakly_canonical(path).parent_path(), parent)
                && path.filename().u8string().rfind(".espos-create-", 0) == 0)
                fs::remove_all(path);
        } catch (...) { /* Preserve a stage if ownership/location cannot be proven. */ }
    }
};
}  // namespace

namespace {
std::string validate_options(const Options& options, bool regeneration)
{
    try {
        if (!valid_name(options.project_name))
            return "Use 1-63 lowercase letters, digits, hyphens or underscores, beginning with a letter or digit. Avoid reserved names such as con or nul.";
        if (options.profile != Profile::Minimal && options.profile != Profile::Full) return "Select a supported profile.";
        if (options.trace_buffer_events < 128 || options.trace_buffer_events > 4096)
            return "Trace buffer must contain between 128 and 4096 events.";
        if (const auto problem = validate_fat_configuration(options); !problem.empty()) return problem;
        if (const auto problem = validate_boot_configuration(options); !problem.empty()) return problem;
        if (const auto problem = validate_sntp_configuration(options); !problem.empty()) return problem;
        if (const auto problem = validate_network_services_configuration(options); !problem.empty()) return problem;
        if (detail::managed_mqtt(options) && !options.output_parent.empty() && !options.project_name.empty() &&
            fs::is_directory(options.output_parent / options.project_name))
            project_path(options.output_parent / options.project_name, detail::mqtt_secret_path);
        if (const auto problem = validate_mqtt_configuration(options); !problem.empty()) return problem;
        if (!options.output_parent.empty() && !options.project_name.empty() && fs::is_directory(options.output_parent/options.project_name)) {
            project_path(options.output_parent/options.project_name,detail::http_key_path);
            project_path(options.output_parent/options.project_name,detail::http_token_path);
        }
        if (const auto problem = validate_service_configuration(options); !problem.empty()) return problem;
        if (const auto problem = validate_lvgl_configuration(options); !problem.empty()) return problem;
        const auto& processor = target_info(options.board);
        if (options.lvgl && options.profile != Profile::Full) return "LVGL requires the full profile.";
        if (options.wifi && !processor.wifi) return std::string(processor.label) + " has no Wi-Fi radio; disable Wi-Fi for this processor.";
        if (options.source_root.empty() || !fs::is_directory(options.source_root)) return "Select the ESPOS firmware source directory.";
        const auto root = fs::canonical(options.source_root);
        const Options legacy_display;
        const bool custom_display = options.lvgl_board != legacy_display.lvgl_board ||
            options.lvgl_width != legacy_display.lvgl_width || options.lvgl_height != legacy_display.lvgl_height ||
            options.lvgl_rotation != legacy_display.lvgl_rotation || options.lvgl_buffer_lines != legacy_display.lvgl_buffer_lines ||
            options.lvgl_double_buffer != legacy_display.lvgl_double_buffer ||
            options.lvgl_draw_buffers_in_psram != legacy_display.lvgl_draw_buffers_in_psram ||
            options.lvgl_psram_mode != legacy_display.lvgl_psram_mode;
        if (options.lvgl && custom_display &&
            (!fs::is_regular_file(root / "tools/python/espos_config.py") ||
             read_file(root / "tools/python/espos_config.py").find("ESPOS_LVGL_CONFIGURATION v1") == std::string::npos))
            return "The selected ESPOS source must support LVGL display configuration before using these display settings.";
        if (options.lvgl && options.lvgl_draw_buffers_in_psram &&
            read_file(root / "tools/python/espos_config.py").find("ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM") == std::string::npos)
            return "The selected ESPOS source must support LVGL PSRAM draw buffers before enabling this option.";
        if (options.lvgl && options.lvgl_draw_buffers_in_psram && options.lvgl_psram_mode != "automatic" &&
            read_file(root / "tools/python/espos_config.py").find("ESPOS_LVGL_PSRAM_MODE") == std::string::npos)
            return "The selected ESPOS source must support explicit LVGL PSRAM modes before selecting Quad or Octal.";
        if (p4_framebuffer_selected(options))
            for (const auto* path : {"components/p4_framebuffer/CMakeLists.txt", "components/p4_framebuffer/linker.lf", "components/p4_framebuffer/include/espos_lcd_dpi.h",
                    "components/p4_framebuffer/src/espos_lcd_panel_dpi.c", "components/p4_framebuffer/src/BorrowedBuffers.c",
                    "components/p4_framebuffer/priv_include/mipi_dsi_priv.h", "components/p4_framebuffer/LICENSE",
                    "components/p4_framebuffer/UPSTREAM.json", "Keyboard/include/espos_keyboard/detail/DpiFramebuffer.h",
                    "Keyboard/include/espos_keyboard/detail/Rgb565WireFormat.h",
                    "Keyboard/CrowPanelDisplayEsp.cpp"})
                if (!fs::is_regular_file(root / path)) return std::string("The P4 caller-framebuffer source is missing ") + path + ".";
        if (detail::advance7_display(options))
            for (const auto* path : {"Keyboard/CrowPanelAdvance7DisplayEsp.cpp", "Keyboard/include/espos_keyboard/CrowPanelAdvance7Display.h",
                    "Keyboard/include/espos_keyboard/detail/CrowPanelAdvance7.h", "Keyboard/include/espos_keyboard/detail/RgbFramebuffer.h", "components/lovyangfx/CMakeLists.txt",
                    "components/lovyangfx/NativeCore.cpp", "components/lovyangfx/UPSTREAM.json",
                    "components/lovyangfx/upstream/src/LovyanGFX.hpp", "components/lovyangfx/upstream/license.txt",
                    "sdkconfig.crowpanel-advance7.defaults", "partitions.crowpanel-advance7.csv"})
                if (!fs::is_regular_file(root / path)) return std::string("The CrowPanel Advance 7 source is missing ") + path + ".";
        if (detail::advance7_display(options) && aspect_startup_source(root) &&
            read_file(root / "main/CMakeLists.txt").find("ESPOS_LVGL_DISPLAY_SETUP v1") == std::string::npos)
            return "The selected ESPOS source must start all LVGL display ports before using the CrowPanel Advance 7 preset.";
        if (fs::is_regular_file(root / "tools/advanced_keyboard_dependency.cmake"))
            for (const auto* path : {"advanced-keyboard.lock.json", "tools/setup_advanced_keyboard.py"})
                if (!fs::is_regular_file(root / path))
                    return std::string("The AdvancedKeyboard dependency bootstrap is missing ") + path + ".";
        if ((options.sntp || detail::mqtt_sync_required(options)) && !sntp_source(root)) return "The selected ESPOS source does not support native SNTP configuration.";
        if (detail::managed_sntp(options)) {
            for (const auto* path : {"main/WifiStartup.h", "main/OOBE_AP.cpp"})
                if (!fs::is_regular_file(root / path) || !live_wifi_readiness_api(read_file(root / path)))
                    return std::string("Managed SNTP requires wifi_station_has_ip() noexcept in ") + path + " so synchronization follows live station readiness.";
        }
        if (boot_branding_source(root) && !fs::is_regular_file(root / "tools/python/boot_screen_assets.py"))
            return "The boot screen configuration source is missing tools/python/boot_screen_assets.py.";
        const Options boot_defaults;
        bool custom_boot = options.boot_title != boot_defaults.boot_title || !options.boot_logo.empty();
        for (const auto& field : detail::boot_colors) custom_boot = custom_boot || options.*field.member != boot_defaults.*field.member;
        if (custom_boot && !boot_branding_source(root))
            return "The selected ESPOS source must support boot screen configuration before using custom branding.";
        for (const auto* path : {"CMakeLists.txt", "main/CMakeLists.txt", "main/minimal.cpp", "third_party/freertos/CMakeLists.txt", "components/cron_scheduler/CMakeLists.txt"})
            if (!fs::is_regular_file(root / path)) return std::string("The ESPOS source is missing ") + path + ".";
        if (aspect_startup_source(root)) {
            for (const auto* path : {"main/Startup.h", "main/StartupPlan.h", "main/StartupPlan.cpp",
                    "components/aspect/CMakeLists.txt", "components/grasp/CMakeLists.txt"})
                if (!fs::is_regular_file(root / path)) return std::string("The Aspect startup source is missing ") + path + ".";
            if (options.profile == Profile::Full &&
                read_file(root / "tools/python/espos_config.py").find("initialize_configured_drivers_checked") == std::string::npos)
                return "The Full-profile Aspect configuration generator must support checked driver initialization.";
        }
        if (graphical_boot_source(root)) {
            for (const auto* path : {"main/StartupProgress.h", "main/StartupProgress.cpp"})
                if (!fs::is_regular_file(root / path)) return std::string("The boot progress source is missing ") + path + ".";
            if (options.lvgl) {
                for (const auto* path : {"Keyboard/include/espos_keyboard/detail/BootScreen.h",
                        "Keyboard/include/espos_keyboard/detail/UiRuntime.h", "Keyboard/include/espos_keyboard/DisplayPort.h"})
                    if (!fs::is_regular_file(root / path)) return std::string("The graphical boot source is missing ") + path + ".";
                for (const auto* header : {"LvglMemory.h", "LvglDrawMemory.h"})
                    if (read_file(root / "Keyboard/include/espos_keyboard/detail/UiRuntime.h").find(header) != std::string::npos &&
                        !fs::is_regular_file(root / "Keyboard/include/espos_keyboard/detail" / fs::path(header)))
                        return std::string("The graphical boot source is missing Keyboard/include/espos_keyboard/detail/") + header + " required by UiRuntime.h.";
                const auto port = read_file(root / "Keyboard/include/espos_keyboard/DisplayPort.h");
                if (port.find("configure_boot_display(") == std::string::npos ||
                    port.find("configure_display_input(") == std::string::npos)
                    return "The graphical boot display port must support early output and deferred input startup.";
                if (!ui_startup_ready_api(read_file(root / "Keyboard/GeneratedUIStartup.cpp"), true))
                    return "The generated UI startup template must support the early boot display and application handoff.";
            }
        }
        if (graphical_wifi_selected(options) && graphical_wifi_source(root)) {
            for (const auto* path : {"Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h"})
                if (!fs::is_regular_file(root / path))
                    return std::string("The on-device Wi-Fi setup source is missing ") + path + ".";
            if (read_file(root / "main/WifiStartup.h").find("set_wifi_graphical_provisioning(") == std::string::npos)
                return "The on-device Wi-Fi setup source must support graphical provisioning in main/WifiStartup.h.";
        }
        if (options.wifi) for (const auto* component : network_components)
            if (!fs::is_regular_file(root / "third_party/wifi/components" / component / "CMakeLists.txt"))
                return std::string("The selected source is missing the bundled Wi-Fi component ") + component + ".";
        for (const auto& library : libraries) if (library_enabled(options, library))
            if (!fs::is_regular_file(root / library.source / "CMakeLists.txt"))
                return std::string("The selected source is missing the bundled library ") + library.name + ".";
        if (detail::managed_network_services(options)) {
            for (const auto* path : {"main/NetworkServices.h", "main/NetworkServices.cpp"})
                if (!fs::is_regular_file(root / path)) return std::string("Automatic network startup source is missing ") + path + ".";
            if (read_file(root / "main/Startup.cpp").find("ESPOS_NETWORK_SERVICES_STARTUP v1") == std::string::npos ||
                read_file(root / "tools/python/espos_config.py").find("ESPOS_NETWORK_SERVICES_CONFIGURATION v1") == std::string::npos)
                return "The selected source must support configured network service startup.";
        }
        if (detail::managed_mqtt(options) &&
            read_file(root / "tools/python/espos_config.py").find("ESPOS_MQTT_CONFIGURATION v1") == std::string::npos)
            return "The selected source must support automatic MQTT configuration.";
        if (detail::managed_mqtt(options)) {
            for (const auto* path : {"main/MqttStartup.h", "main/MqttStartup.cpp"})
                if (!fs::is_regular_file(root / path)) return std::string("Automatic MQTT source is missing ") + path + ".";
            if (read_file(root / "main/Startup.cpp").find("ESPOS_MQTT_STARTUP v1") == std::string::npos)
                return "The selected source must support automatic MQTT startup.";
        }
        if (options.mqtt || options.mqtt_agent) {
            for (const auto* path : {"components/mqtt/include/mqtt/Mqtt.h", "components/mqtt/include/mqtt/NativeTransport.h",
                    "components/mqtt/include/mqtt/Resolver.h", "components/mqtt/src/Resolver.cpp",
                    "components/mqtt/src/Mqtt.cpp", "components/mqtt/src/NativeTransport.cpp", "components/mqtt/private/BackendSymbols.cmake",
                    "components/mqtt/vendor/coreMQTT/LICENSE", "components/mqtt/vendor/coreMQTT/source/core_mqtt.c",
                    "components/mqtt/vendor/coreMQTT/source/core_mqtt_serializer.c", "components/mqtt/vendor/coreMQTT/source/core_mqtt_state.c", "docs/mqtt.md"})
                if (!fs::is_regular_file(root / path)) return std::string("The selected MQTT source is missing ") + path + ".";
            if (read_file(root / "tools/python/espos_config.py").find("ESPOS_MQTT_LIBRARY v1") == std::string::npos)
                return "The selected source must support ESP-OS MQTT library configuration.";
        }
        if (options.mqtt_agent) {
            for (const auto* path : {"components/mqtt_agent/include/mqtt_agent/Agent.h", "components/mqtt_agent/src/Agent.cpp", "docs/mqtt-agent.md"})
                if (!fs::is_regular_file(root / path)) return std::string("The selected MQTTAgent source is missing ") + path + ".";
        }
        if (options.esphome_api) {
            for (const auto* path : {"components/esphome_api/include/ESPHomeAPI.h", "components/esphome_api/src/Server.cpp",
                    "components/esphome_api/src/Proto.h", "components/esphome_api/src/NoiseChannel.h",
                    "components/esphome_api/src/NoiseChannel.cpp", "components/esphome_api/src/Noise.cmake",
                    "components/esphome_api/src/NoiseRandom.cpp", "components/esphome_api/third_party/noise-c/LICENSE",
                    "components/esphome_api/third_party/noise-c/include/noise/protocol.h",
                    "components/esphome_api/third_party/noise-c/src/protocol/handshakestate.c",
                    "components/esphome_api/protocol/api.proto", "components/esphome_api/protocol/api_options.proto",
                    "components/esphome_api/protocol/LICENSE.esphome", "components/esphome_api/UPSTREAM.json",
                    "components/esphome_api/LICENSE.md", "docs/esphome-api.md"})
                if (!fs::is_regular_file(root / path)) return std::string("The ESPHome API source is missing ") + path + ".";
            if (read_file(root / "tools/python/espos_config.py").find("ESPOS_ESPHOME_API_LIBRARY v1") == std::string::npos)
                return "The selected source must support ESPHome API library configuration before enabling it.";
        }
        for (const auto* name : {"ddns", "upnp"}) if (discovery_selected(options, name)) {
            const auto component = fs::path("components") / name;
            const std::vector<fs::path> required = std::string(name) == "ddns" ?
                std::vector<fs::path>{"include/ddns/Ddns.h", "src/Codec.cpp", "src/Client.cpp", "src/SocketTransport.cpp", "src/Runtime.cpp"} :
                std::vector<fs::path>{"include/Upnp.h", "include/upnp/Upnp.h", "include/upnp/UdpSocket.h", "include/upnp/DescriptionServer.h",
                    "src/Upnp.cpp", "src/UdpSocket.cpp", "src/DescriptionServer.cpp"};
            for (const auto& path : required)
                if (!fs::is_regular_file(root / component / path)) return "The selected " + std::string(name) + " source is missing " + text(component / path) + ".";
            const auto guide = fs::path("docs") / (std::string(name) + ".md");
            if (!fs::is_regular_file(root / guide)) return "The selected " + std::string(name) + " source is missing " + text(guide) + ".";
            const auto marker = std::string("ESPOS_") + (std::string(name) == "ddns" ? "DDNS" : "UPNP") + "_LIBRARY v1";
            if (read_file(root / "tools/python/espos_config.py").find(marker) == std::string::npos)
                return "The selected source must support " + std::string(name) + " library configuration before enabling it.";
        }
        if (detail::flash_storage(options)) detail::fat_partition_table(options);
        if (options.trace_enabled && !fs::is_regular_file(root / "components/espos_trace/CMakeLists.txt"))
            return "The selected source is missing the ESPOS trace recorder.";
        if (options.output_parent.empty() || !fs::is_directory(options.output_parent)) return "Select an existing output parent directory.";
        const auto parent = fs::canonical(options.output_parent);
        const auto destination = (parent / options.project_name).lexically_normal();
        if (within(destination, root) || within(root, destination)) return "The generated project and ESPOS source must be separate directories.";
        if (!regeneration && fs::exists(fs::symlink_status(destination))) return "The output project already exists. Choose another name or parent directory.";
        if (regeneration && !fs::is_directory(destination)) return "Select an existing generated project to regenerate.";
        return {};
    } catch (const std::exception& error) { return std::string("Cannot use these directories: ") + error.what(); }
}
}

std::string validate(const Options& options) { return validate_options(options, false); }

std::string yaml(const Options& options)
{
    if (!valid_name(options.project_name)) throw std::invalid_argument("Invalid project name.");
    std::string value = "espos:\n  name: " + quoted(options.project_name) + "\n  profile: "
        + (options.profile == Profile::Minimal ? "minimal" : "full")
        + "\n\nwifi:\n  enabled: " + (options.wifi ? "true" : "false")
        + "\n" + detail::lvgl_yaml(options)
        + "\n\nlibraries:\n";
    for (const auto& library : libraries)
        value += std::string("  ") + library.name + ": " + (library_enabled(options, library) ? "true" : "false") + "\n";
    value += std::string("\ntrace:\n  enabled: ") + (options.trace_enabled ? "true" : "false")
        + "\n  buffer_events: " + std::to_string(options.trace_buffer_events)
        + "\n  stream: " + (options.trace_enabled && options.trace_stream ? "true" : "false") + "\n";
    return value + detail::fat_yaml(options) + detail::boot_yaml(options) + detail::sntp_yaml(options) + detail::network_services_yaml(options) + detail::mqtt_yaml(options) + detail::service_yaml(options) + "\ni2c: []\ndrivers: []\n";
}

static Result generate_impl(const Options& options, std::function<void(const Progress&)> progress,
                            const std::atomic_bool* cancel, fs::path* prepared_path)
{
    if (const auto error = validate_options(options, prepared_path != nullptr); !error.empty()) throw std::invalid_argument(error);
    cancelled(cancel);
    const auto root = fs::canonical(options.source_root);
    const auto parent = fs::canonical(options.output_parent);
    const auto destination = parent / options.project_name;
    std::vector<Item> items;
    add_file(items, root, "CMakeLists.txt");
    add_file(items, root, ".gitignore", false);
    add_file(items, root, "AGENTS.md", false);
    for (const auto* path : {"partitions.crowpanel.csv", "partitions.ngram.csv", "sdkconfig.crowpanel.defaults",
             "sdkconfig.freertos-minimal.defaults", "sdkconfig.keyboard-languages.defaults", "sdkconfig.ngram.defaults",
             "sdkconfig.ngram-psram.defaults"}) add_file(items, root, path);
    if (detail::advance7_display(options)) {
        add_file(items, root, "sdkconfig.crowpanel-advance7.defaults");
        add_file(items, root, "partitions.crowpanel-advance7.csv");
    }
    for (const auto* path : {"main", "components", "Keyboard", "Keyboards"}) {
        cancelled(cancel);
        add_tree(items, root, path);
    }
    if (!graphical_wifi_selected(options))
        items.erase(std::remove_if(items.begin(), items.end(), [](const Item& item) {
            return graphical_wifi_source_file(item.relative);
        }), items.end());
    if (!p4_framebuffer_selected(options))
        items.erase(std::remove_if(items.begin(), items.end(), [](const Item& item) {
            return p4_framebuffer_source(item.relative);
        }), items.end());
    if (!detail::advance7_display(options))
        items.erase(std::remove_if(items.begin(), items.end(), [](const Item& item) {
            return within(item.relative, fs::path("components/lovyangfx"));
        }), items.end());
    if (aspect_startup_source(root)) {
        const fs::path adapter = "components/GeneratedUI/_espos/GeneratedUIStartup.cpp";
        const fs::path ui_template = "Keyboard/GeneratedUIStartup.cpp";
        for (auto& item : items) if (item.relative == adapter) {
            if (legacy_startup_source(ui_template, item.source, fingerprint(item.source))) {
                item.generated = read_file(root / ui_template);
                item.bytes = item.generated->size();
            } else if (options.lvgl && !ui_startup_ready_api(read_file(item.source), graphical_boot_source(root))) {
                throw std::runtime_error("The source generated UI startup adapter must support the current startup readiness and boot-display APIs before exporting an LVGL project.");
            }
        }
    }
    // TLS upstream fixtures include public test keys and files called settings
    // or bin. Export exactly the pinned inventory, without treating arbitrary
    // local credential files as provider sources. Unselected projects omit it.
    const fs::path lwm2m_tls = "components/lwm2m/vendor/mbedtls";
    const fs::path tls_inventory = "components/lwm2m/TLS_UPSTREAM.json";
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& item) {
        return within(item.relative, lwm2m_tls);
    }), items.end());
    if (options.lwm2m && fs::is_regular_file(root / tls_inventory)) {
        // add_vendor also includes its manifest; remove the normal tree entry.
        items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& item) {
            return item.relative == tls_inventory;
        }), items.end());
        add_vendor(items, root, lwm2m_tls, tls_inventory);
    }
    add_vendor(items, root, "third_party/freertos");
    if (options.wifi) add_vendor(items, root, "third_party/wifi");
    bool any_core_library = false;
    for (const auto& library : libraries) if (library.vendor && library_enabled(options, library)) {
        any_core_library = true;
        add_tree(items, root, library.source);
    }
    if (any_core_library) {
        // This records the source package's pins. Only the selected component
        // subtrees and the MQTT Agent dependency are exported into this project.
        add_file(items, root, "third_party/freertos_libraries/README.ESPOS.md");
        add_file(items, root, "third_party/freertos_libraries/UPSTREAM.json");
        add_file(items, root, "third_party/freertos_libraries/verify.py", false);
    }
    add_tree(items, root, "docs", false);
    add_tree(items, root, "examples");
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& item) {
        const auto* family = discovery_library(item.relative);
        const auto* service = service_source(item.relative);
        return (family && !discovery_selected(options, family)) || (service && !(options.*service->member));
    }), items.end());
    add_file(items, root, "tools/advanced_keyboard_dependency.cmake", false);
    if (fs::is_regular_file(root / "tools/advanced_keyboard_dependency.cmake")) {
        add_file(items, root, "advanced-keyboard.lock.json");
        add_file(items, root, "tools/setup_advanced_keyboard.py");
    }
    for (const auto* path : {"tools/python/espos_config.py", "tools/python/requirements.txt",
             "tools/python/pack_ngram_partition.py", "tools/python/build_ngtr_index.py", "tools/python/fat_storage_targets.json"}) add_file(items, root, path);
    add_file(items, root, "tools/python/boot_screen_assets.py", boot_branding_source(root));
    add_file(items, root, "tools/python/service_config.py", false);
    if (!options.boot_logo.empty()) add_generated(items, detail::boot_logo_asset, read_file(options.boot_logo));

    auto cmake = read_file(root / "CMakeLists.txt");
    const std::string marker = "project(ESPOS)";
    const auto position = cmake.find(marker);
    if (position == std::string::npos || cmake.find(marker, position + marker.size()) != std::string::npos)
        throw std::runtime_error("The ESPOS CMake project declaration changed; this source version cannot be renamed safely.");
    cmake.replace(position, marker.size(), "project(" + options.project_name + ")");
    for (auto& item : items) if (item.relative == "CMakeLists.txt") {
        item.generated = cmake;
        item.bytes = cmake.size();
    }
    if (detail::managed_mqtt(options)) {
        if (options.mqtt_tls) add_generated(items, detail::mqtt_ca_path, detail::read_mqtt_ca_certificate(options.mqtt_ca_certificate));
        if (!options.mqtt_password_provided && detail::has_project_mqtt_password(options)) {
            const auto secret = options.mqtt_password_provided ? options.mqtt_password :
                detail::read_mqtt_password_file(options.output_parent / options.project_name / detail::mqtt_secret_path);
            add_generated(items, detail::mqtt_secret_path, secret);
        }
    }
    if (options.mqtt_password_provided)
        add_generated(items, detail::mqtt_secret_path, options.mqtt_password);
    if (options.ota_manager && !options.ota_ca_certificate.empty()) add_generated(items, detail::ota_ca_path, detail::read_service_asset(options.ota_ca_certificate));
    if (options.http_service && !options.http_server_certificate.empty()) add_generated(items, detail::http_certificate_path, detail::read_service_asset(options.http_server_certificate));
    if (options.http_private_key_provided && !options.http_private_key_file.empty()) add_generated(items, detail::http_key_path, detail::read_service_asset(options.http_private_key_file,true));
    if (options.http_token_provided && !options.http_token_file.empty()) add_generated(items, detail::http_token_path, detail::read_service_asset(options.http_token_file,false,true));
    if (options.mqtt || options.mqtt_agent || options.mqtt_password_provided) {
        const auto ignore = std::find_if(items.begin(), items.end(), [](const Item& item) { return item.relative == fs::path(".gitignore"); });
        const auto value = detail::mqtt_ignore_rules(ignore == items.end() ? std::string{} : read_file(ignore->source));
        if (ignore != items.end()) { ignore->generated = value; ignore->bytes = value.size(); }
        else add_generated(items, ".gitignore", value);
    }
    if (options.http_service || options.http_private_key_provided || options.http_token_provided) {
        const auto ignore = std::find_if(items.begin(), items.end(), [](const Item& item) { return item.relative == fs::path(".gitignore"); });
        const auto original = ignore == items.end() ? std::string{} : ignore->generated ? *ignore->generated : read_file(ignore->source);
        const auto value = detail::service_ignore_rules(original);
        if (ignore != items.end()) { ignore->generated = value; ignore->bytes = value.size(); }
        else add_generated(items,".gitignore",value);
    }
    add_generated(items, "espos.yaml", yaml(options));
    add_generated(items, "CMakePresets.json", presets(options));
    add_generated(items, "sdkconfig.project.defaults", project_defaults(options));
    const auto fat_partitions = detail::fat_partition_table(options);
    if (!fat_partitions.empty()) add_generated(items, "partitions.fat.csv", fat_partitions);
    const auto ota_partitions = detail::ota_partition_table(options);
    if (!ota_partitions.empty()) add_generated(items, options.ota_manager ? "partitions.ota.csv" : "partitions.services.csv", ota_partitions);
    const auto build_instructions = instructions(options);
    add_generated(items, "README.md", build_instructions);
    // A real JSON integration must be self-contained. Small test/legacy source
    // packages without this optional header retain their existing behavior.
    const auto json_header = root / "components/grasp/include/grasp/json/Json.h";
    if (grasp_selected(options) && fs::is_regular_file(json_header)) {
        for (const auto* dependency : {"components/grasp/third_party/nlohmann/include/nlohmann/json.hpp",
                                      "components/grasp/third_party/nlohmann/LICENSE.MIT",
                                      "components/grasp/NLOHMANN_UPSTREAM.json"})
            if (!fs::is_regular_file(root / dependency))
                throw std::runtime_error(std::string("The Grasp JSON integration dependency is missing: ") + dependency);
        const auto cmake = read_file(root / "components/grasp/CMakeLists.txt");
        if (cmake.find("GRASP_NLOHMANN_JSON v1") == std::string::npos ||
            cmake.find("third_party/nlohmann/include") == std::string::npos)
            throw std::runtime_error("The source Grasp CMake integration must expose its bundled nlohmann/json headers.");
    }
    std::string project_metadata = "{\n  \"format\": 1,\n  \"generator\": \"ESPOS Project Creator\",\n"
        "  \"name\": " + quoted(options.project_name) + ",\n  \"target\": " + quoted(target(options))
        + ",\n  \"profile\": " + quoted(options.profile == Profile::Minimal ? "minimal" : "full")
        + ",\n  \"wifi\": " + (options.wifi ? "true" : "false") + ",\n  \"lvgl\": " + (options.lvgl ? "true" : "false")
        + ",\n  \"build_system\": \"esp-idf\""
        + ",\n  \"config_tool_hash\": " + quoted(std::to_string(fingerprint(root / "tools/python/espos_config.py")))
        + ",\n  \"main_cmake_hash\": " + quoted(std::to_string(fingerprint(root / "main/CMakeLists.txt")))
        + ",\n  \"fat_targets_hash\": " + quoted(std::to_string(fingerprint(root / "tools/python/fat_storage_targets.json")))
        + detail::fat_metadata(options) + detail::boot_metadata(options) + detail::sntp_metadata(options) + detail::network_services_metadata(options) + detail::mqtt_metadata(options) + detail::lvgl_metadata(options) + detail::service_metadata(options);
    project_metadata += std::string(",\n  \"mqtt_requested\": ") + (options.mqtt ? "true" : "false") + ",\n  \"mqtt_agent_requested\": " + (options.mqtt_agent ? "true" : "false");
    if (!ota_partitions.empty()) project_metadata += ",\n  \"ota_partition_table_hash\": " + quoted(std::to_string(detail::content_fingerprint(ota_partitions)));
    for (const auto& item : items) if (item.relative == fs::path(detail::mqtt_ca_path))
        project_metadata += ",\n  \"mqtt_ca_hash\": " + quoted(std::to_string(detail::content_fingerprint(*item.generated)));
    for (const auto& item : items) if (item.relative == fs::path(detail::ota_ca_path) || item.relative == fs::path(detail::http_certificate_path))
        project_metadata += ",\n  " + quoted("service_asset_hash." + text(item.relative)) + ": " + quoted(std::to_string(detail::content_fingerprint(*item.generated)));
    for (const auto& item : items) if (item.relative == fs::path(detail::boot_logo_asset))
        project_metadata += ",\n  \"boot_logo_hash\": " + quoted(std::to_string(detail::content_fingerprint(*item.generated)));
    if (!fat_partitions.empty())
        project_metadata += ",\n  \"fat_partition_table_hash\": " + quoted(std::to_string(detail::content_fingerprint(fat_partitions)));
    for (const auto& library : libraries)
        project_metadata += std::string(",\n  \"") + library.name + "\": " + (library_enabled(options, library) ? "true" : "false");
    project_metadata += std::string(",\n  \"trace_enabled\": ") + (options.trace_enabled ? "true" : "false")
        + ",\n  \"trace_stream\": " + (options.trace_enabled && options.trace_stream ? "true" : "false")
        + ",\n  \"trace_buffer_events\": " + std::to_string(options.trace_buffer_events);
    // Track integration source ownership so later library upgrades do not mix
    // new security headers with an old implementation or stale example/guide.
    // Keep vendor provenance in separate immutable inventories.
    for (const auto& item : items) {
        const auto relative = text(item.relative);
        if (generic_flash_source(item.relative))
            project_metadata += ",\n  " + quoted("flash_layout_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (service_source(item.relative) || service_companion(item.relative) || item.relative == fs::path("tools/python/service_config.py"))
            project_metadata += ",\n  " + quoted("service_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (item.relative == fs::path("components/espos_trace/src/trace_capture.c"))
            project_metadata += ",\n  \"trace_capture_hash\": " + quoted(std::to_string(fingerprint(item.source)));
        if (startup_source(item.relative) || startup_companion(item.relative)) {
            const auto hash = item.generated ? detail::content_fingerprint(*item.generated) : fingerprint(item.source);
            project_metadata += ",\n  " + quoted("startup_hash." + relative) + ": " + quoted(std::to_string(hash));
        }
        if (lvgl_configuration_source(item.relative))
            project_metadata += ",\n  " + quoted("lvgl_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (lwm2m_component_source(item.relative) || lwm2m_companion_source(item.relative))
            project_metadata += ",\n  " + quoted("lwm2m_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (grasp_component_source(item.relative) || grasp_companion_source(item.relative))
            project_metadata += ",\n  " + quoted("grasp_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (native_peripheral_source(item.relative) || native_peripheral_companion(item.relative))
            project_metadata += ",\n  " + quoted("peripheral_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (websocket_component_source(item.relative) || websocket_companion_source(item.relative))
            project_metadata += ",\n  " + quoted("websocket_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (esphome_api_source(item.relative) || esphome_api_companion(item.relative))
            project_metadata += ",\n  " + quoted("esphome_api_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (const auto* family = discovery_library(item.relative))
            project_metadata += ",\n  " + quoted(std::string(family) + "_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
    }
    add_generated(items, "project.json", project_metadata + "\n}\n");
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.relative < b.relative; });
    Progress current;
    current.total_files = items.size();
    for (const auto& item : items) current.total_bytes += item.bytes;
    current.status = "Preparing project";
    if (progress) progress(current);
    cancelled(cancel);

    Stage stage{{}, parent};
    static std::atomic_uint64_t sequence{0};
    for (unsigned attempt = 0; attempt != 100; ++attempt) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto candidate = parent / (".espos-create-" + std::to_string(stamp) + "-" + std::to_string(sequence++));
        if (fs::create_directory(candidate)) { stage.path = candidate; break; }
    }
    if (stage.path.empty()) throw std::runtime_error("Could not create a unique project staging directory.");
    for (const auto& item : items) {
        cancelled(cancel);
        const auto output = stage.path / item.relative;
        fs::create_directories(output.parent_path());
        if (!within(fs::canonical(output.parent_path()), stage.path))
            throw std::runtime_error("The staging directory was redirected during export.");
        if (item.generated) write_file(output, *item.generated);
        else {
            regular_source(item.source, root);
            fs::copy_file(item.source, output, fs::copy_options::none);
            if (fs::file_size(output) != item.bytes) throw std::runtime_error("Source changed while copying: " + text(item.relative));
        }
        ++current.files_done;
        current.bytes_done += item.bytes;
        current.status = "Writing " + text(item.relative);
        if (progress) progress(current);
    }
    cancelled(cancel);
    if (prepared_path) *prepared_path = stage.path;
    else {
        if (fs::exists(fs::symlink_status(destination))) throw std::runtime_error("The output project was created by another process; its files were preserved.");
        publish(stage.path, destination, cancel);
    }
    stage.committed = true;
    current.status = "Project created";
    if (progress) { try { progress(current); } catch (...) { /* Publication already succeeded. */ } }
    const std::string commands = "In an activated ESP-IDF 6.1 terminal, open the generated project directory and run:\n\n"
        "python -m pip install -r tools/python/requirements.txt\ncmake --preset espos\ncmake --build --preset espos";
    return {prepared_path ? *prepared_path : destination, items.size(), current.total_bytes, commands, {}};
}

Result generate(const Options& options, std::function<void(const Progress&)> progress,
                const std::atomic_bool* cancel)
{
    return generate_impl(options, std::move(progress), cancel, nullptr);
}
namespace {
// Project metadata is deliberately a flat JSON object. Validate the complete
// document instead of recognizing a generator name embedded in arbitrary text.
std::map<std::string, std::string> project_metadata(const fs::path& path)
{
    const auto source = read_file(path);
    if (source.size() > 1048576) throw std::runtime_error("Project metadata is too large.");
    const std::regex token(R"JSON(\s*("(?:[^"\\\x00-\x1f]|\\(?:["\\/bfnrt]|u[0-9a-fA-F]{4}))*"|true|false|null|-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?))JSON");
    size_t offset = 0;
    const auto skip = [&] { while (offset < source.size() && std::isspace(static_cast<unsigned char>(source[offset]))) ++offset; };
    const auto expect = [&](char c) {
        skip();
        if (offset == source.size() || source[offset++] != c) throw std::runtime_error("Invalid generated project metadata.");
    };
    const auto next = [&]() -> std::string {
        std::match_results<std::string::const_iterator> match;
        if (!std::regex_search(source.cbegin() + static_cast<std::ptrdiff_t>(offset), source.cend(), match, token,
                               std::regex_constants::match_continuous))
            throw std::runtime_error("Unsupported generated project metadata.");
        offset += match.length();
        return match[1];
    };
    std::map<std::string, std::string> fields;
    expect('{');
    skip();
    if (offset < source.size() && source[offset] != '}') for (;;) {
        const auto key = next();
        if (key.empty() || key.front() != '"') throw std::runtime_error("Invalid metadata field name.");
        expect(':');
        if (!fields.emplace(key, next()).second) throw std::runtime_error("Duplicate project metadata field.");
        skip();
        if (offset == source.size() || source[offset] != ',') break;
        ++offset;
    }
    expect('}');
    skip();
    if (offset != source.size()) throw std::runtime_error("Unexpected data after project metadata.");
    return fields;
}

void project_path(const fs::path& root, const fs::path& relative)
{
    auto path = root;
    regular_source(root, root);
    if (relative.is_absolute() || relative.has_root_name()) throw std::runtime_error("Absolute project path refused.");
    for (const auto& part : relative) {
        if (part == ".." || part == ".") throw std::runtime_error("Project path traversal refused.");
        path /= part;
        const auto status = fs::symlink_status(path);
        if (status.type() == fs::file_type::not_found) continue;
        regular_source(path, root);
    }
}

bool can_split_build_backup(const std::system_error& error,
                            const fs::path& source, const fs::path& target)
{
#if defined(_WIN32)
    const auto code = error.code().value();
    return error.code().category() == std::system_category() &&
        (code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) &&
        fs::symlink_status(source).type() == fs::file_type::directory &&
        !fs::exists(fs::symlink_status(target));
#else
    (void)error;
    (void)source;
    (void)target;
    return false;
#endif
}

void check_build_scaffold(const fs::path& project, const fs::path& relative,
                          const std::atomic_bool* cancel)
{
    cancelled(cancel);
    project_path(project, relative);
    const auto path = project / relative;
    if (!fs::exists(fs::symlink_status(path))) return;
    if (fs::symlink_status(path).type() != fs::file_type::directory)
        throw std::runtime_error("Build state changed during regeneration: " + text(relative));
    for (fs::recursive_directory_iterator it(path), end; it != end; ++it) {
        cancelled(cancel);
        const auto entry = it->path().lexically_relative(project);
        project_path(project, entry); // Never traverse a redirected cache entry.
        if (it->symlink_status().type() != fs::file_type::directory)
            throw std::runtime_error("A build cache file appeared during regeneration: " + text(entry));
    }
}

std::string regenerated_yaml(const std::string& contents, const Options& options)
{
    std::map<std::string, std::map<std::string, std::string>> changes = {
        {"espos", {{"name", quoted(options.project_name)}, {"profile", options.profile == Profile::Minimal ? "minimal" : "full"}}},
        {"wifi", {{"enabled", options.wifi ? "true" : "false"}}},
        {"lvgl", {{"enabled", options.lvgl ? "true" : "false"}, {"board", options.lvgl_board},
                  {"width", std::to_string(options.lvgl_width)}, {"height", std::to_string(options.lvgl_height)},
                  {"rotation", std::to_string(options.lvgl_rotation)}, {"buffer_lines", std::to_string(options.lvgl_buffer_lines)},
                  {"double_buffer", options.lvgl_double_buffer ? "true" : "false"},
                  {"draw_buffers_in_psram", options.lvgl_draw_buffers_in_psram ? "true" : "false"},
                  {"psram_mode", options.lvgl_psram_mode}}}};
    for (const auto& library : libraries)
        changes["libraries"][library.name] = library_enabled(options, library) ? "true" : "false";
    changes["trace"]["enabled"] = options.trace_enabled ? "true" : "false";
    changes["trace"]["stream"] = options.trace_enabled && options.trace_stream ? "true" : "false";
    changes["trace"]["buffer_events"] = std::to_string(options.trace_buffer_events);
    changes["mqtt"] = {{"enabled", detail::managed_mqtt(options) ? "true" : "false"},
        {"broker", quoted(options.mqtt_broker)}, {"port", std::to_string(options.mqtt_port)},
        {"client_id", quoted(options.mqtt_client_id)}, {"username", quoted(options.mqtt_username)},
        {"password_file", quoted(detail::has_project_mqtt_password(options) ? detail::mqtt_secret_path : "")},
        {"tls", options.mqtt_tls ? "true" : "false"}, {"sync_time", options.mqtt_sync_time ? "true" : "false"},
        {"ca_certificate", quoted(detail::mqtt_ca_reference(options))}, {"tls_server_name", quoted(options.mqtt_tls_server_name)},
        {"allow_plaintext_credentials", options.mqtt_allow_plaintext_credentials ? "true" : "false"},
        {"keepalive_seconds", std::to_string(options.mqtt_keepalive_seconds)}, {"connect_timeout_ms", std::to_string(options.mqtt_connect_timeout_ms)},
        {"retry_seconds", std::to_string(options.mqtt_retry_seconds)}, {"poll_interval_ms", std::to_string(options.mqtt_poll_interval_ms)}};
    changes["ddns"] = {{"enabled", detail::managed_ddns(options) ? "true" : "false"},
        {"server", quoted(options.ddns_server)}, {"port", std::to_string(options.ddns_port)},
        {"zone", quoted(options.ddns_zone)}, {"hostname", quoted(options.ddns_hostname)},
        {"ttl_seconds", std::to_string(options.ddns_ttl_seconds)}, {"refresh_seconds", std::to_string(options.ddns_refresh_seconds)},
        {"timeout_ms", std::to_string(options.ddns_timeout_ms)}, {"protocol", options.ddns_protocol},
        {"allow_unsigned_updates", options.ddns_allow_unsigned_updates ? "true" : "false"}};
    changes["upnp"] = {{"enabled", detail::managed_upnp(options) ? "true" : "false"},
        {"device_name", quoted(options.upnp_device_name)}, {"http_port", std::to_string(options.upnp_http_port)},
        {"max_age_seconds", std::to_string(options.upnp_max_age_seconds)}};
    changes["sntp"] = {{"enabled", detail::managed_sntp(options) ? "true" : "false"},
        {"server", quoted(options.sntp_server)}, {"sync_on_startup", (options.sntp_sync_on_startup || detail::mqtt_sync_required(options) || detail::services_need_time(options)) ? "true" : "false"},
        {"daily_sync", options.sntp_daily_sync ? "true" : "false"}, {"timeout_ms", std::to_string(options.sntp_timeout_ms)}};
    const std::regex header(R"(^([a-zA-Z_][a-zA-Z0-9_-]*):[ \t]*(.*)$)");
    const std::regex child(R"(^( +)([a-zA-Z_][a-zA-Z0-9_-]*):[ \t]*(.*)$)");
    std::set<std::string> sections;
    std::string section, output;
    std::set<std::string> changed;
    size_t indent = 0;
    bool document_started = false;
    bool skipping_fat = false, saw_fat = false, skipping_boot = false, saw_boot = false, skipping_services = false, saw_services = false;
    const auto newline = contents.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    const auto finish_section = [&] {
        if (section.empty()) return;
        for (const auto& entry : changes.at(section)) if (!changed.count(entry.first))
            output += std::string(indent ? indent : 2, ' ') + entry.first + ": " + entry.second + newline;
    };
    std::istringstream input(contents);
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (skipping_services) {
            if (line.empty() || line.front() == ' ' || line.front() == '\t' || line.front() == '#') continue;
            skipping_services = false;
        }
        if (line.rfind("services:",0) == 0) {
            if (saw_services) throw std::runtime_error("Duplicate managed YAML section: services");
            const auto tail = line.substr(9); const auto content = tail.find_first_not_of(" \t");
            if (content != std::string::npos && tail[content] != '#') throw std::runtime_error("Regeneration requires a block mapping for YAML section services.");
            saw_services = true; finish_section(); section.clear(); changed.clear(); indent = 0; skipping_services = true; continue;
        }
        if (skipping_fat) {
            if (line.empty() || line.front() == ' ' || line.front() == '\t' || line.front() == '#') continue;
            skipping_fat = false;
        }
        if (skipping_boot) {
            if (line.empty() || line.front() == ' ' || line.front() == '\t' || line.front() == '#') continue;
            skipping_boot = false;
        }
        if (line.rfind("boot_screen:", 0) == 0) {
            if (saw_boot) throw std::runtime_error("Duplicate managed YAML section: boot_screen");
            saw_boot = true;
            const auto tail = line.substr(std::string("boot_screen:").size());
            const auto content = tail.find_first_not_of(" \t");
            if (content != std::string::npos && tail[content] != '#')
                throw std::runtime_error("Regeneration requires a block mapping for YAML section boot_screen.");
            finish_section(); section.clear(); changed.clear(); indent = 0;
            skipping_boot = true;
            continue;
        }
        if (line.rfind("fat_filesystem:", 0) == 0) {
            if (saw_fat) throw std::runtime_error("Duplicate managed YAML section: fat_filesystem");
            saw_fat = true;
            finish_section();
            section.clear(); changed.clear(); indent = 0;
            skipping_fat = true;
            continue;
        }
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line[first] != '#') {
            if (!document_started && first != 0)
                throw std::runtime_error("Regeneration requires unindented block mapping keys at the YAML document root.");
            document_started = true;
            if (!section.empty() && first > 0 && std::string("\"'{[?-\t").find(line[first]) != std::string::npos)
                throw std::runtime_error("Regeneration requires plain block mapping keys in managed YAML sections.");
        }
        std::smatch match;
        if (std::regex_match(line, match, header)) {
            finish_section();
            section.clear(); changed.clear(); indent = 0;
            const auto name = match[1].str();
            if (changes.count(name)) {
                if (!sections.insert(name).second) throw std::runtime_error("Duplicate managed YAML section: " + name);
                const auto tail = match[2].str();
                if (!tail.empty() && tail.front() != '#')
                    throw std::runtime_error("Regeneration requires a block mapping for YAML section " + name + ".");
                section = name;
            }
        } else if (!line.empty() && line.front() != ' ' && line.front() != '#' && line.front() != '\t') {
            throw std::runtime_error("Regeneration requires plain block mapping keys at the YAML document root.");
        } else if (!section.empty() && line.find('\t') == 0) {
            throw std::runtime_error("Use space indentation in managed YAML sections before regenerating.");
        } else if (!section.empty() && std::regex_match(line, match, child)) {
            const auto spaces = static_cast<size_t>(match[1].length());
            if (!indent) indent = spaces;
            const auto key = match[2].str();
            const auto desired = changes.at(section).find(key);
            if (desired != changes.at(section).end()) {
                if (spaces != indent || !changed.insert(key).second)
                    throw std::runtime_error("Ambiguous managed YAML field " + section + "." + key + ".");
                const auto value = match[3].str();
                if (!value.empty() && std::string("&*!{[|>").find(value.front()) != std::string::npos)
                    throw std::runtime_error("Unsupported YAML value for " + section + "." + key + ".");
                const auto comment = value.find(" #");
                line = std::string(indent, ' ') + key + ": " + desired->second;
                if (comment != std::string::npos) line += value.substr(comment);
            }
        }
        output += line + newline;
    }
    finish_section();
    for (const auto& block : changes) if (!sections.count(block.first)) {
        output += std::string(newline) + block.first + ":" + newline;
        for (const auto& entry : block.second) output += "  " + entry.first + ": " + entry.second + newline;
    }
    const auto fat = detail::fat_yaml(options);
    for (const char c : fat) output += c == '\n' ? std::string(newline) : std::string(1, c);
    const auto boot = detail::boot_yaml(options);
    for (const char c : boot) output += c == '\n' ? std::string(newline) : std::string(1, c);
    const auto services = detail::service_yaml(options);
    for (const char c : services) output += c == '\n' ? std::string(newline) : std::string(1,c);
    return output;
}

std::uint64_t fingerprint(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot inspect " + text(path));
    std::uint64_t result = 14695981039346656037ull;
    char buffer[8192];
    while (input.read(buffer, sizeof buffer) || input.gcount()) {
        for (std::streamsize i = 0; i < input.gcount(); ++i) {
            result ^= static_cast<unsigned char>(buffer[i]);
            result *= 1099511628211ull;
        }
    }
    if (input.bad()) throw std::runtime_error("Cannot inspect " + text(path));
    return result;
}

std::uint64_t lf_fingerprint(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot inspect " + text(path));
    std::uint64_t result = 14695981039346656037ull;
    char byte;
    while (input.get(byte)) {
        if (byte == '\r' && input.peek() == '\n') continue;
        result ^= static_cast<unsigned char>(byte);
        result *= 1099511628211ull;
    }
    if (input.bad()) throw std::runtime_error("Cannot inspect " + text(path));
    return result;
}

bool owned_generic_flash_source(const fs::path& destination, const fs::path& relative,
                                const std::map<std::string, std::string>& metadata)
{
    const auto recorded = metadata.find(quoted("flash_layout_hash." + text(relative)));
    if (recorded != metadata.end() && recorded->second == quoted(std::to_string(fingerprint(destination / relative))))
        return true;
    // Exact stock exports before per-file flash-layout ownership was recorded.
    // Normalize CRLF only; a comment or changed partition remains user-owned.
    const char* legacy = relative == fs::path("partitions.ngram.csv") ?
        "# Name, Type, SubType, Offset, Size, Flags\n"
        "nvs, data, nvs, 0x9000, 0x6000,\nphy_init, data, phy, 0xf000, 0x1000,\n"
        "factory, app, factory, 0x10000, 0x100000,\nngram, data, 0x40, 0x110000, 0x20000, readonly\n" :
        relative == fs::path("sdkconfig.ngram.defaults") ?
        "CONFIG_IDF_TARGET=\"esp32s3\"\nCONFIG_ESPTOOLPY_FLASHSIZE_2MB=y\nCONFIG_PARTITION_TABLE_CUSTOM=y\n"
        "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.ngram.csv\"\nCONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_160=y\n"
        "CONFIG_COMPILER_OPTIMIZATION_PERF=y\n" : nullptr;
    return legacy && lf_fingerprint(destination / relative) == detail::content_fingerprint(legacy);
}

void validate_generic_flash_regeneration(const Options& options, const fs::path& destination,
                                         const std::map<std::string, std::string>& metadata)
{
    // FAT layouts retain their existing dedicated safety checks. Do not move
    // their partitions as a side effect of the generic application-size fix.
    if (!generic_full_flash(options) || detail::flash_storage(options) ||
        metadata.count(quoted("fat_partition_table_hash"))) return;
    const fs::path table = "partitions.ngram.csv";
    project_path(destination, table);
    if (!fs::is_regular_file(destination / table) ||
        fingerprint(destination / table) == fingerprint(options.source_root / table)) return;
    if (!owned_generic_flash_source(destination, table, metadata))
        throw std::runtime_error("The customized partitions.ngram.csv must be merged with the Full profile flash layout before regeneration; no project files were changed.");
    for (const auto* config : {"sdkconfig", "sdkconfig.espos", "sdkconfig.project.defaults"}) {
        project_path(destination, config);
        if (!fs::is_regular_file(destination / config)) continue;
        const auto contents = read_file(destination / config);
        std::smatch match;
        if (std::regex_search(contents, std::regex(R"((?:^|\n)CONFIG_PARTITION_TABLE_CUSTOM=y(?:\r?\n|$))")) &&
            std::regex_search(contents, match, std::regex(R"FLASH((?:^|\n)CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="([^"\r\n]+)")FLASH")) &&
            match[1] != "partitions.ngram.csv")
            throw std::runtime_error(std::string("The project selects a custom partition layout in ") + config +
                "; merge that layout before upgrading the generic Full profile flash layout. No project files were changed.");
    }
}

void validate_fat_regeneration(const Options& options, const fs::path& destination,
                             const std::map<std::string, std::string>& metadata)
{
    const auto recorded = metadata.find(quoted("fat_partition_table_hash"));
    const bool new_flash = detail::flash_storage(options);
    if (!new_flash && recorded == metadata.end()) return;
    project_path(destination, "partitions.fat.csv");
    if (fs::is_regular_file(destination / "partitions.fat.csv") &&
        (recorded == metadata.end() || recorded->second != quoted(std::to_string(fingerprint(destination / "partitions.fat.csv")))))
        throw std::runtime_error("The customized partitions.fat.csv cannot be replaced or removed automatically. Merge or restore the generated partition layout before regenerating; no project files were changed.");
    // Regeneration preserves app sources, so switching away from a customized
    // partition map would silently discard app data even if we kept that CSV.
    const auto base = options.board == Board::CrowPanelP4 ? "partitions.crowpanel.csv" : "partitions.ngram.csv";
    if (options.profile == Profile::Full && fs::is_regular_file(destination / base) &&
        fingerprint(destination / base) != fingerprint(options.source_root / base))
        throw std::runtime_error(std::string("The project has a customized ") + base + ". Restore or merge that layout into the source template before selecting internal FAT storage; no project files were changed.");
    const auto old_backend = metadata.find(quoted("fat_backend"));
    const bool prior_flash = old_backend != metadata.end() && old_backend->second == quoted("internal_flash");
    for (const auto* config : {"sdkconfig", "sdkconfig.espos", "sdkconfig.project.defaults", "sdkconfig.crowpanel.defaults", "examples/freertos-crowpanel.defaults"}) {
        if (std::string(config) == "sdkconfig.crowpanel.defaults" &&
            !(options.board == Board::CrowPanelP4 && options.profile == Profile::Full && options.lvgl)) continue;
        if (std::string(config) == "examples/freertos-crowpanel.defaults" &&
            !(options.board == Board::CrowPanelP4 && options.profile == Profile::Minimal)) continue;
        project_path(destination, config);
        if (!fs::is_regular_file(destination / config)) continue;
        const auto contents = read_file(destination / config);
        std::smatch match;
        if (std::regex_search(contents, std::regex(R"((?:^|\n)CONFIG_PARTITION_TABLE_CUSTOM=y(?:\r?\n|$))")) &&
            std::regex_search(contents, match, std::regex(R"FAT((?:^|\n)CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="([^"\r\n]+)")FAT"))) {
            const auto selected = match[1].str();
            bool canonical = false;
            for (const auto* known : {"partitions.crowpanel.csv", "partitions.ngram.csv"})
                if (selected == known && fs::is_regular_file(destination / known) &&
                    fingerprint(destination / known) == fingerprint(options.source_root / known)) canonical = true;
            project_path(destination, "partitions_singleapp.csv");
            bool owned_service_layout=false;
            if(selected=="partitions.ota.csv" || selected=="partitions.services.csv") {
                project_path(destination,selected); const auto service_hash=metadata.find(quoted("ota_partition_table_hash"));
                owned_service_layout=service_hash!=metadata.end() && fs::is_regular_file(destination/selected) && service_hash->second==quoted(std::to_string(fingerprint(destination/selected)));
            }
            const auto selected_path=fs::u8path(selected);
            if(selected_path.filename()=="partitions.services.generated.csv" && selected_path.parent_path().filename()=="generated") {
                const auto relative=selected_path.is_absolute()?selected_path.lexically_relative(destination):selected_path;
                project_path(destination,relative);
                const auto canonical_rows=[](std::string contents) {
                    std::vector<std::string> rows; std::istringstream input(contents);
                    for(std::string row;std::getline(input,row);) {
                        row=row.substr(0,row.find('#')); row.erase(std::remove_if(row.begin(),row.end(),[](unsigned char c) { return c==' ' || c=='\t' || c=='\r'; }),row.end());
                        if(row.empty()) continue; if(std::count(row.begin(),row.end(),',')==4) row+=','; rows.push_back(row);
                    }
                    std::sort(rows.begin(),rows.end()); return rows;
                };
                const auto service_hash=metadata.find(quoted("ota_partition_table_hash"));
                for(const auto* candidate:{"partitions.ota.csv","partitions.services.csv"}) if(service_hash!=metadata.end() && fs::is_regular_file(destination/candidate) &&
                    service_hash->second==quoted(std::to_string(fingerprint(destination/candidate))) && fs::is_regular_file(destination/relative) &&
                    canonical_rows(read_file(destination/candidate))==canonical_rows(read_file(destination/relative))) owned_service_layout=true;
            }
            const bool allowed = canonical || (selected == "partitions_singleapp.csv" && !fs::exists(destination / "partitions_singleapp.csv")) ||
                (prior_flash && selected == "partitions.fat.csv") || owned_service_layout;
            if (!allowed) throw std::runtime_error(std::string("The project selects a custom partition layout in ") + config +
                " (" + selected + "). Merge that layout into the source template before selecting internal FAT storage; no project files were changed.");
        }
        if (std::regex_search(contents, match, std::regex(R"((?:^|\n)CONFIG_PARTITION_TABLE_OFFSET=([^\r\n]+))")) &&
            match[1] != "0x8000" && match[1] != "32768")
            throw std::runtime_error("Internal FAT generation requires the standard partition-table offset 0x8000; merge the custom flash layout first.");
        if (std::regex_search(contents, match, std::regex(R"((?:^|\n)CONFIG_ESPTOOLPY_FLASHSIZE_([0-9]+)MB=y)"))) {
            const unsigned expected = options.board == Board::CrowPanelP4 || detail::advance7_display(options) ? 16 :
                options.profile == Profile::Full ? 4 : 2;
            const auto old_target = metadata.find(quoted("target"));
            if (old_target != metadata.end() && old_target->second == quoted(target(options)) && std::stoul(match[1]) < expected &&
                !options.ota_manager && !(options.diagnostics && options.diagnostics_core_dump))
                throw std::runtime_error(std::string("The project flash size in ") + config + " is smaller than the generated layout. Resolve the board flash configuration before regenerating.");
        }
    }
}

void validate_boot_regeneration(const Options& options, const fs::path& destination,
                               const std::map<std::string, std::string>& metadata)
{
    project_path(destination, detail::boot_logo_asset);
    const auto logo = destination / detail::boot_logo_asset;
    if (!fs::exists(logo)) return;
    if (!fs::is_regular_file(logo)) throw std::runtime_error("Expected a file at assets/boot/logo.png.");
    const auto found = metadata.find(quoted("boot_logo_hash"));
    const bool owned = found != metadata.end() && found->second == quoted(std::to_string(fingerprint(logo)));
    if (!options.boot_logo.empty() && !owned)
        throw std::runtime_error("The customized assets/boot/logo.png cannot be replaced automatically. Move that file or remove the logo selection before regenerating; no project files were changed.");
}

std::string decoded_json_string(const std::string& raw)
{
    if (raw.size() < 2 || raw.front() != '"' || raw.back() != '"') throw std::runtime_error("Invalid FAT metadata string.");
    std::string result;
    const auto append_utf8 = [&](unsigned cp) {
        if (cp < 0x80) result += static_cast<char>(cp);
        else if (cp < 0x800) { result += static_cast<char>(0xc0 | (cp >> 6)); result += static_cast<char>(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { result += static_cast<char>(0xe0 | (cp >> 12)); result += static_cast<char>(0x80 | ((cp >> 6) & 63)); result += static_cast<char>(0x80 | (cp & 63)); }
        else { result += static_cast<char>(0xf0 | (cp >> 18)); result += static_cast<char>(0x80 | ((cp >> 12) & 63)); result += static_cast<char>(0x80 | ((cp >> 6) & 63)); result += static_cast<char>(0x80 | (cp & 63)); }
    };
    for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
        if (raw[i] != '\\') { result += raw[i]; continue; }
        if (++i + 1 >= raw.size()) throw std::runtime_error("Invalid FAT metadata escape.");
        switch (raw[i]) {
        case '"': case '\\': case '/': result += raw[i]; break;
        case 'b': result += '\b'; break; case 'f': result += '\f'; break;
        case 'n': result += '\n'; break; case 'r': result += '\r'; break; case 't': result += '\t'; break;
        case 'u': {
            const auto hex = [&](std::size_t start) {
                unsigned cp = 0;
                if (start + 4 >= raw.size()) throw std::runtime_error("Invalid FAT metadata unicode escape.");
                const auto parsed = std::from_chars(raw.data() + start, raw.data() + start + 4, cp, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + start + 4) throw std::runtime_error("Invalid FAT metadata unicode escape.");
                return cp;
            };
            unsigned cp = hex(i + 1); i += 4;
            if (cp >= 0xd800 && cp <= 0xdbff) {
                if (i + 6 >= raw.size() || raw[i + 1] != '\\' || raw[i + 2] != 'u') throw std::runtime_error("Invalid FAT metadata surrogate.");
                const auto low = hex(i + 3);
                if (low < 0xdc00 || low > 0xdfff) throw std::runtime_error("Invalid FAT metadata surrogate.");
                cp = 0x10000 + ((cp - 0xd800) << 10) + low - 0xdc00; i += 6;
            } else if (cp >= 0xdc00 && cp <= 0xdfff) throw std::runtime_error("Invalid FAT metadata surrogate.");
            append_utf8(cp);
            break;
        }
        default: throw std::runtime_error("Invalid FAT metadata escape.");
        }
    }
    return result;
}

} // namespace

bool load_fat_configuration(const fs::path& project_directory, Options& options)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options;
        const auto enabled = field("fat_filesystem");
        if (!enabled.empty() && enabled != "true" && enabled != "false") return false;
        loaded.fat_filesystem = enabled == "true";
        const auto read_string = [&](const char* key, std::string& value) {
            const auto raw = field(key);
            if (raw.empty()) return;
            value = decoded_json_string(raw);
        };
        std::string backend = "library_only";
        read_string("fat_backend", backend);
        loaded.fat_backend = fat_storage_for_name(backend);
        read_string("fat_mount_path", loaded.fat_mount_path);
        read_string("fat_partition_label", loaded.fat_partition_label);
        std::string content_directory;
        read_string("fat_content_directory", content_directory);
        loaded.fat_content_directory = fs::u8path(content_directory);
        const auto read_integer = [&](const char* key, int& value) {
            const auto raw = field(key);
            if (raw.empty()) return;
            const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size()) throw std::runtime_error("Invalid FAT metadata integer.");
        };
        int size = static_cast<int>(loaded.fat_partition_size_kib);
        read_integer("fat_partition_size_kib", size);
        if (size < 0) return false;
        loaded.fat_partition_size_kib = static_cast<unsigned>(size);
        const std::pair<const char*, int Options::*> fields[] = {
            {"fat_sdmmc_width", &Options::fat_sdmmc_width}, {"fat_sdmmc_slot", &Options::fat_sdmmc_slot},
            {"fat_sdmmc_clk", &Options::fat_sdmmc_clk}, {"fat_sdmmc_cmd", &Options::fat_sdmmc_cmd},
            {"fat_sdmmc_d0", &Options::fat_sdmmc_d0}, {"fat_sdmmc_d1", &Options::fat_sdmmc_d1},
            {"fat_sdmmc_d2", &Options::fat_sdmmc_d2}, {"fat_sdmmc_d3", &Options::fat_sdmmc_d3},
            {"fat_sdspi_host", &Options::fat_sdspi_host}, {"fat_sdspi_clk", &Options::fat_sdspi_clk},
            {"fat_sdspi_mosi", &Options::fat_sdspi_mosi}, {"fat_sdspi_miso", &Options::fat_sdspi_miso},
            {"fat_sdspi_cs", &Options::fat_sdspi_cs}};
        for (const auto& entry : fields) read_integer(entry.first, loaded.*entry.second);
        options = std::move(loaded);
        return true;
    } catch (const std::exception&) { return false; }
}

bool load_boot_configuration(const fs::path& project_directory, Options& options)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options;
        const Options defaults;
        loaded.boot_title = defaults.boot_title; loaded.boot_logo.clear();
        for (const auto& color : detail::boot_colors) loaded.*color.member = defaults.*color.member;
        if (!field("boot_screen_version").empty()) {
            if (field("boot_screen_version") != "1") return false;
            loaded.boot_title = decoded_json_string(field("boot_title"));
            if (!detail::valid_boot_title(loaded.boot_title)) return false;
            const auto logo = decoded_json_string(field("boot_logo"));
            if (!logo.empty()) {
                if (logo != detail::boot_logo_asset) return false;
                const auto root = fs::canonical(project_directory);
                project_path(root, detail::boot_logo_asset);
                loaded.boot_logo = root / detail::boot_logo_asset;
            }
            for (const auto& color : detail::boot_colors) {
                loaded.*color.member = decoded_json_string(field(color.key));
                if (!detail::valid_boot_color(loaded.*color.member)) return false;
            }
        }
        options = std::move(loaded);
        return true;
    } catch (const std::exception&) { return false; }
}

bool load_sntp_configuration(const fs::path& project_directory, Options& options)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options; const Options defaults;
        loaded.sntp = false; loaded.sntp_server = defaults.sntp_server; loaded.sntp_timeout_ms = defaults.sntp_timeout_ms;
        loaded.sntp_sync_on_startup = true; loaded.sntp_daily_sync = true;
        if (!field("sntp_settings_version").empty()) {
            if (field("sntp_settings_version") != "1") return false;
            const auto read_bool = [&](const char* key, bool& value) {
                const auto raw = field(key); if (raw != "true" && raw != "false") throw std::runtime_error("Invalid SNTP metadata boolean.");
                value = raw == "true";
            };
            read_bool("sntp", loaded.sntp); read_bool("sntp_sync_on_startup", loaded.sntp_sync_on_startup); read_bool("sntp_daily_sync", loaded.sntp_daily_sync);
            loaded.sntp_server = decoded_json_string(field("sntp_server"));
            if (!detail::valid_sntp_server(loaded.sntp_server)) return false;
            const auto timeout = field("sntp_timeout_ms");
            const auto parsed = std::from_chars(timeout.data(), timeout.data()+timeout.size(), loaded.sntp_timeout_ms);
            if (parsed.ec != std::errc{} || parsed.ptr != timeout.data()+timeout.size() || loaded.sntp_timeout_ms < 1000 || loaded.sntp_timeout_ms > 120000) return false;
        } else if (field("sntp") == "true") return false;
        if (detail::managed_sntp(loaded) && target_info(loaded.board).wifi) loaded.wifi = true;
        if (loaded.sntp) { loaded.task_scheduler = true; loaded.grasp = true; }
        options = std::move(loaded); return true;
    } catch (const std::exception&) { return false; }
}

bool load_network_services_configuration(const fs::path& project_directory, Options& options)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options;
        const auto read_bool = [&](const char* key, bool& value, bool optional = false) {
            const auto raw = field(key); if (raw.empty() && optional) { value = false; return; }
            if (raw != "true" && raw != "false") throw std::runtime_error("Invalid network metadata boolean."); value = raw == "true";
        };
        read_bool("ddns", loaded.ddns, true); read_bool("upnp", loaded.upnp, true);
        read_bool("mqtt", loaded.mqtt, true); read_bool("mqtt_agent", loaded.mqtt_agent, true);
        if (field("mqtt").empty() && field("core_mqtt") == "true") loaded.mqtt = true;
        if (field("mqtt_agent").empty() && field("core_mqtt_agent") == "true") loaded.mqtt_agent = true;
        loaded.core_mqtt = loaded.core_mqtt_agent = false;
        if (field("network_services_settings_version").empty()) {
            // Preserve previously enabled, caller-started services. An unchecked
            // old option keeps the fresh automatic default for its first use.
            loaded.ddns_auto_start = !loaded.ddns;
            loaded.upnp_auto_start = !loaded.upnp;
        } else {
            if (field("network_services_settings_version") != "1") return false;
            for (const auto& f : detail::network_booleans) read_bool(f.key, loaded.*f.member);
            for (const auto& f : detail::network_texts) loaded.*f.member = decoded_json_string(field(f.key));
            for (const auto& f : detail::network_numbers) {
                const auto raw = field(f.key); unsigned number = 0;
                const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), number);
                if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size() || number < f.minimum || number > f.maximum) return false;
                loaded.*f.member = number;
            }
        }
        if (loaded.mqtt_agent) { loaded.mqtt = true; loaded.task_scheduler = true; }
        if (loaded.mqtt || loaded.upnp) loaded.grasp = true;
        // Validate persisted fields independently of the currently selected target.
        auto check = loaded; check.board = Board::GenericS3; check.wifi = true;
        if (!validate_network_services_configuration(check).empty()) return false;
        options = std::move(loaded); return true;
    } catch (const std::exception&) { return false; }
}

bool load_mqtt_configuration(const fs::path& project_directory, Options& options, bool load_secret)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options; const Options defaults;
        loaded.mqtt_agent = field("mqtt_agent") == "true" || (field("mqtt_agent").empty() && field("core_mqtt_agent") == "true");
        loaded.mqtt = loaded.mqtt_agent || field("mqtt") == "true" || (field("mqtt").empty() && field("core_mqtt") == "true");
        if (!field("mqtt_agent_requested").empty()) { if (field("mqtt_agent_requested") != "true" && field("mqtt_agent_requested") != "false") return false; loaded.mqtt_agent = field("mqtt_agent_requested") == "true"; }
        if (!field("mqtt_requested").empty()) { if (field("mqtt_requested") != "true" && field("mqtt_requested") != "false") return false; loaded.mqtt = loaded.mqtt_agent || field("mqtt_requested") == "true"; }
        loaded.mqtt_password.clear(); loaded.mqtt_password_provided = false;
        for (const auto& f : detail::mqtt_booleans) loaded.*f.member = defaults.*f.member;
        for (const auto& f : detail::mqtt_texts) loaded.*f.member = defaults.*f.member;
        for (const auto& f : detail::mqtt_numbers) loaded.*f.member = defaults.*f.member;
        loaded.mqtt_ca_certificate.clear();
        if (field("mqtt_settings_version").empty()) loaded.mqtt_auto_start = !loaded.mqtt_agent;
        else {
            if (field("mqtt_settings_version") != "1") return false;
            for (const auto& f : detail::mqtt_booleans) {
                const auto raw = field(f.key); if (raw != "true" && raw != "false") return false; loaded.*f.member = raw == "true";
            }
            for (const auto& f : detail::mqtt_texts) loaded.*f.member = decoded_json_string(field(f.key));
            for (const auto& f : detail::mqtt_numbers) {
                const auto raw = field(f.key); unsigned value = 0; const auto parsed = std::from_chars(raw.data(), raw.data()+raw.size(), value);
                if (parsed.ec != std::errc{} || parsed.ptr != raw.data()+raw.size() || value < f.minimum || value > f.maximum) return false;
                loaded.*f.member = value;
            }
            auto certificate = fs::u8path(decoded_json_string(field("mqtt_ca_certificate")));
            if (!certificate.empty()) loaded.mqtt_ca_certificate = certificate.is_absolute() ? certificate : project_directory / certificate;
            const auto secret = decoded_json_string(field("mqtt_password_file"));
            if (!secret.empty()) {
                if (secret != detail::mqtt_secret_path) return false;
                project_path(project_directory, detail::mqtt_secret_path);
                if (load_secret) loaded.mqtt_password = detail::read_mqtt_password_file(project_directory / detail::mqtt_secret_path);
            }
        }
        // Persisted data is validated without starting networking or requiring the original CA host path.
        auto check = loaded; check.mqtt_agent = false;
        if (!validate_mqtt_configuration(check).empty()) return false;
        options = std::move(loaded); return true;
    } catch (...) { return false; }
}

bool load_service_configuration(const fs::path& project_directory, Options& options)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options;
        for (const auto& f : detail::service_libraries) { const auto raw = field(f.key); if (!raw.empty() && raw != "true" && raw != "false") return false; loaded.*f.member = raw == "true"; }
        loaded.http_private_key_file.clear(); loaded.http_token_file.clear(); loaded.http_private_key_provided = loaded.http_token_provided = false;
        if (field("service_settings_version").empty()) { if(detail::any_service_library(loaded)) return false; options = std::move(loaded); return true; }
        if (field("service_settings_version") != "1") return false;
        for (const auto& f : detail::service_booleans) { const auto raw = field(f.key); if (raw != "true" && raw != "false") return false; loaded.*f.member = raw == "true"; }
        for (const auto& f : detail::service_texts) loaded.*f.member = decoded_json_string(field(f.key));
        for (const auto& f : detail::service_numbers) {
            const auto raw = field(f.key); unsigned value = 0; const auto parsed = std::from_chars(raw.data(),raw.data()+raw.size(),value);
            if (parsed.ec != std::errc{} || parsed.ptr != raw.data()+raw.size() || value < f.minimum || value > f.maximum) return false;
            loaded.*f.member = value;
        }
        const auto ca = decoded_json_string(field("ota_ca_certificate"));
        const auto cert = decoded_json_string(field("http_server_certificate"));
        if ((!ca.empty() && ca != detail::ota_ca_path) || (!cert.empty() && cert != detail::http_certificate_path)) return false;
        loaded.ota_ca_certificate = ca.empty() ? fs::path{} : project_directory / ca;
        loaded.http_server_certificate = cert.empty() ? fs::path{} : project_directory / cert;
        auto syntax=loaded; for(const auto& f:detail::service_libraries) syntax.*f.member=false;
        if(!validate_service_configuration(syntax).empty()) return false;
        options = std::move(loaded); return true;
    } catch (const std::exception&) { return false; }
}

bool load_lvgl_configuration(const fs::path& project_directory, Options& options)
{
    try {
        const auto metadata = project_metadata(project_directory / "project.json");
        const auto field = [&](const char* key) { const auto it = metadata.find(quoted(key)); return it == metadata.end() ? std::string{} : it->second; };
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator")) return false;
        Options loaded = options;
        const Options defaults;
        const auto enabled = field("lvgl");
        if (enabled != "true" && enabled != "false") return false;
        loaded.lvgl = enabled == "true";
        loaded.lvgl_board = defaults.lvgl_board;
        loaded.lvgl_width = defaults.lvgl_width; loaded.lvgl_height = defaults.lvgl_height;
        loaded.lvgl_rotation = defaults.lvgl_rotation; loaded.lvgl_buffer_lines = defaults.lvgl_buffer_lines;
        loaded.lvgl_double_buffer = defaults.lvgl_double_buffer;
        loaded.lvgl_draw_buffers_in_psram = defaults.lvgl_draw_buffers_in_psram;
        loaded.lvgl_psram_mode = defaults.lvgl_psram_mode;
        if (!field("lvgl_settings_version").empty()) {
            if (field("lvgl_settings_version") != "1") return false;
            loaded.lvgl_board = decoded_json_string(field("lvgl_board"));
            for (const auto& number : {std::pair<const char*, unsigned Options::*>{"lvgl_width", &Options::lvgl_width},
                    {"lvgl_height", &Options::lvgl_height}, {"lvgl_rotation", &Options::lvgl_rotation},
                    {"lvgl_buffer_lines", &Options::lvgl_buffer_lines}}) {
                const auto raw = field(number.first);
                auto& value = loaded.*number.second;
                const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
                if (raw.empty() || parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size()) return false;
            }
            const auto double_buffer = field("lvgl_double_buffer");
            if (double_buffer != "true" && double_buffer != "false") return false;
            loaded.lvgl_double_buffer = double_buffer == "true";
            const auto psram = field("lvgl_draw_buffers_in_psram");
            if (!psram.empty() && psram != "true" && psram != "false") return false;
            loaded.lvgl_draw_buffers_in_psram = psram == "true";
            const auto mode = field("lvgl_psram_mode");
            if (!mode.empty()) loaded.lvgl_psram_mode = decoded_json_string(mode);
        } else {
            for (const auto* key : {"lvgl_board", "lvgl_width", "lvgl_height", "lvgl_rotation", "lvgl_buffer_lines", "lvgl_double_buffer", "lvgl_draw_buffers_in_psram", "lvgl_psram_mode"})
                if (!field(key).empty()) return false;
        }
        Options checked = loaded;
        const auto stored_target = field("target");
        if (!stored_target.empty()) checked.board = board_for_target(decoded_json_string(stored_target));
        else if (loaded.lvgl_board == "crowpanel_p4") checked.board = Board::CrowPanelP4;
        else if (loaded.lvgl_board == "crowpanel_advance_7_s3") checked.board = Board::GenericS3;
        if (!validate_lvgl_configuration(checked).empty()) return false;
        options = std::move(loaded);
        return true;
    } catch (const std::exception&) { return false; }
}

Options load_project_options(const fs::path& project_directory, const Options& defaults)
{
    const auto directory = fs::canonical(project_directory);
    if (!fs::is_directory(directory)) throw std::invalid_argument("Select an existing ESPOS Project Creator project directory.");
    for (const auto* name : {"project.json", "CMakeLists.txt", "CMakePresets.json", "espos.yaml"}) {
        project_path(directory, name);
        if (!fs::is_regular_file(directory / name))
            throw std::invalid_argument(std::string("Cannot load project: missing ") + name + ".");
    }
    const auto metadata = project_metadata(directory / "project.json");
    const auto field = [&](const char* key) {
        const auto found = metadata.find(quoted(key));
        return found == metadata.end() ? std::string{} : found->second;
    };
    if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator") ||
        (!field("build_system").empty() && field("build_system") != quoted("esp-idf")))
        throw std::invalid_argument("Only native ESPOS Project Creator projects can be loaded.");

    Options loaded;
    loaded.source_root = defaults.source_root;
    loaded.project_name = decoded_json_string(field("name"));
    if (!valid_name(loaded.project_name) || directory.filename() != fs::u8path(loaded.project_name))
        throw std::invalid_argument("The project directory must match the name recorded in project.json.");
    loaded.output_parent = directory.parent_path();
    loaded.board = board_for_target(decoded_json_string(field("target")));
    const auto profile = decoded_json_string(field("profile"));
    if (profile != "minimal" && profile != "full") throw std::invalid_argument("Invalid saved project profile.");
    loaded.profile = profile == "minimal" ? Profile::Minimal : Profile::Full;
    const auto boolean = [&](const char* name, bool& value, bool required = false) {
        const auto raw = field(name);
        if (raw.empty() && !required) return;
        if (raw != "true" && raw != "false") throw std::invalid_argument(std::string("Invalid saved project setting: ") + name + ".");
        value = raw == "true";
    };
    boolean("wifi", loaded.wifi, true);
    boolean("lvgl", loaded.lvgl, true);
    for (const auto& library : libraries) boolean(library.name, loaded.*library.enabled);
    boolean("trace_enabled", loaded.trace_enabled);
    boolean("trace_stream", loaded.trace_stream);
    const auto buffer = field("trace_buffer_events");
    if (!buffer.empty()) {
        const auto parsed = std::from_chars(buffer.data(), buffer.data() + buffer.size(), loaded.trace_buffer_events);
        if (parsed.ec != std::errc{} || parsed.ptr != buffer.data() + buffer.size() ||
            loaded.trace_buffer_events < 128 || loaded.trace_buffer_events > 4096)
            throw std::invalid_argument("Invalid saved project trace buffer size.");
    }
    const std::pair<const char*, bool (*)(const fs::path&, Options&)> sections[] = {
        {"FAT filesystem", load_fat_configuration}, {"boot screen", load_boot_configuration},
        {"SNTP", load_sntp_configuration}, {"network services", load_network_services_configuration},
        {"services", load_service_configuration}, {"LVGL", load_lvgl_configuration}
    };
    for (const auto& section : sections)
        if (!section.second(directory, loaded))
            throw std::invalid_argument(std::string("Invalid saved project ") + section.first + " settings.");
    if (!load_mqtt_configuration(directory, loaded)) throw std::invalid_argument("Invalid saved project MQTT settings or private credential file.");
    if (loaded.lvgl && loaded.profile != Profile::Full) throw std::invalid_argument("Saved LVGL configuration requires the full profile.");
    if (loaded.wifi && !target_info(loaded.board).wifi) throw std::invalid_argument("Saved Wi-Fi configuration requires a Wi-Fi capable target.");
    return loaded;
}

std::string validate_regeneration(const Options& options)
{
    if (const auto problem = validate_options(options, true); !problem.empty()) return problem;
    try {
        const auto destination = fs::canonical(options.output_parent) / options.project_name;
        project_path(destination, {});
        for (const auto* path : {"project.json", "CMakeLists.txt", "CMakePresets.json", "espos.yaml"}) {
            project_path(destination, path);
            if (!fs::is_regular_file(destination / path)) return std::string("The generated project is missing ") + path + ".";
        }
        const auto metadata = project_metadata(destination / "project.json");
        const auto field = [&](const char* name) {
            const auto found = metadata.find(quoted(name));
            return found == metadata.end() ? std::string{} : found->second;
        };
        const auto& targets = supported_targets();
        const bool known_target = std::any_of(targets.begin(), targets.end(), [&](const TargetInfo& item) {
            return field("target") == quoted(item.id);
        });
        if (field("format") != "1" || field("generator") != quoted("ESPOS Project Creator") ||
            field("name") != quoted(options.project_name) ||
            !known_target ||
            (field("profile") != quoted("minimal") && field("profile") != quoted("full")) ||
            (field("wifi") != "true" && field("wifi") != "false") ||
            (field("lvgl") != "true" && field("lvgl") != "false") ||
            (!field("platformio").empty() && field("platformio") != "true" && field("platformio") != "false") ||
            (!field("build_system").empty() && field("build_system") != quoted("esp-idf")))
            return "Only a matching ESPOS Project Creator project can be regenerated.";
        for (const auto& library : libraries) {
            const auto selected = field(library.name);
            if (!selected.empty() && selected != "true" && selected != "false")
                return std::string("Invalid generated library setting: ") + library.name + ".";
        }
        for (const auto* key : {"trace_enabled", "trace_stream"})
            if (!field(key).empty() && field(key) != "true" && field(key) != "false")
                return "Invalid generated trace setting.";
        const auto buffer = field("trace_buffer_events");
        if (!buffer.empty() && (!std::all_of(buffer.begin(), buffer.end(), [](unsigned char c) { return std::isdigit(c); }) ||
                               buffer.size() > 4 || std::stoul(buffer) < 128 || std::stoul(buffer) > 4096))
            return "Invalid generated trace buffer size.";
        regenerated_yaml(read_file(destination / "espos.yaml"), options);
        validate_generic_flash_regeneration(options, destination, metadata);
        validate_fat_regeneration(options, destination, metadata);
        Options boot_metadata_check = options;
        if (!load_boot_configuration(destination, boot_metadata_check)) return "Invalid generated boot screen settings.";
        if (!load_sntp_configuration(destination, boot_metadata_check)) return "Invalid generated SNTP settings.";
        if (!load_network_services_configuration(destination, boot_metadata_check)) return "Invalid generated network service settings.";
        if (!load_mqtt_configuration(destination, boot_metadata_check, false)) return "Invalid generated MQTT settings.";
        if (!load_service_configuration(destination, boot_metadata_check)) return "Invalid generated service settings.";
        validate_boot_regeneration(options, destination, metadata);
        return {};
    } catch (const std::exception& error) { return std::string("Cannot regenerate this project: ") + error.what(); }
}

Result regenerate(const Options& options, std::function<void(const Progress&)> progress,
                  const std::atomic_bool* cancel)
{
    if (const auto problem = validate_regeneration(options); !problem.empty()) throw std::invalid_argument(problem);
    cancelled(cancel);
    const auto parent = fs::canonical(options.output_parent);
    const auto destination = parent / options.project_name;
    // Serialize cooperating generators before staging. This is a sibling, not
    // a user-project entry; a failed preparation leaves the project untouched.
    const auto lock_path = parent / (".espos-create-regeneration-lock-" + options.project_name);
    if (!fs::create_directory(lock_path)) throw std::runtime_error("This project is already being regenerated. If no generator is running, remove " + text(lock_path) + ".");
    Stage lock{lock_path, parent};
    Stage stage{{}, parent};
    Progress current;
    const auto staged = generate_impl(options, [&](const Progress& update) {
        current = update;
        current.total_files *= 2;
        current.total_bytes *= 2;
        current.status = "Preparing regeneration: " + update.status;
        if (progress) progress(current);
    }, cancel, &stage.path);
    const auto prepared = staged.project_directory;
    project_path(destination, {});
    // Re-read after potentially lengthy source staging, catching settings
    // edits made by another application while the new export was prepared.
    if (const auto problem = validate_regeneration(options); !problem.empty()) throw std::runtime_error(problem);
    const auto yaml_before = read_file(destination / "espos.yaml");
    write_file(prepared / "espos.yaml", regenerated_yaml(yaml_before, options));

    std::set<fs::path> managed = {
        "CMakeLists.txt", "CMakePresets.json", "espos.yaml", "sdkconfig.project.defaults",
        "project.json", "README.md"};
    // Upgrade untouched LwM2M integration sources, including the first release
    // before file ownership was recorded. Refuse customized code before any
    // project mutation rather than producing incompatible security APIs.
    const auto prior_metadata = project_metadata(destination / "project.json");
    if (generic_full_flash(options) && !detail::flash_storage(options) &&
        !prior_metadata.count(quoted("fat_partition_table_hash"))) {
        for (const auto* name : {"partitions.ngram.csv", "sdkconfig.ngram.defaults"}) {
            const fs::path relative = name;
            project_path(destination, relative);
            if (fs::is_regular_file(destination / relative) &&
                owned_generic_flash_source(destination, relative, prior_metadata))
                managed.insert(relative);
        }
    }
    if (!graphical_wifi_selected(options)) {
        // A deselected feature retires only unchanged generated files. Private
        // replacements remain application-owned and are no longer referenced
        // by the gated Keyboard build or recorded as generated source.
        for (const auto* name : {"Keyboard/WifiSetupEsp.cpp", "Keyboard/include/espos_keyboard/WifiSetup.h"}) {
            const fs::path relative = name;
            project_path(destination, relative);
            if (!fs::is_regular_file(destination / relative)) continue;
            const auto recorded = prior_metadata.find(quoted("startup_hash." + text(relative)));
            if (recorded != prior_metadata.end() &&
                recorded->second == quoted(std::to_string(fingerprint(destination / relative))))
                managed.insert(relative);
        }
    }
    const auto previous_build = read_file(destination / "CMakeLists.txt");
    if (previous_build.find("ESPOS_PLATFORMIO") != std::string::npos || previous_build.find("__pio_env") != std::string::npos ||
        previous_build.find("tools/platformio/") != std::string::npos) {
        const auto recorded = prior_metadata.find(quoted("startup_hash.CMakeLists.txt"));
        const auto hash = fingerprint(destination / "CMakeLists.txt");
        const bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(hash));
        if (!owned && !legacy_startup_source("CMakeLists.txt", destination / "CMakeLists.txt", hash))
            throw std::runtime_error("The customized obsolete CMakeLists.txt build integration must be reviewed before native ESP-IDF migration; no project files were changed.");
    }
    // Earlier exports generated a second build backend without recording all
    // its files' ownership. Retire only byte-identical owned or exact known
    // stock integration files. Unknown custom scripts/settings require review
    // before any generated settings or build state are changed.
    struct ObsoleteIntegration { const char* path; const char* hash_key; };
    const ObsoleteIntegration obsolete_integration[] = {
        {"platformio.ini", nullptr}, {"boards/espos-crowpanel-p4.json", nullptr},
        {"tools/platformio/ensure_yaml.py", nullptr}, {"tools/platformio/espos_prepare.py", nullptr},
        {"tools/platformio/fat_image.py", "fat_image_tool_hash"},
        {"tools/setup_pioarduino.py", "pioarduino_hash.tools/setup_pioarduino.py"},
        {"pioarduino.lock.json", "pioarduino_hash.pioarduino.lock.json"}};
    for (const auto& artifact : obsolete_integration) {
        const fs::path relative = artifact.path;
        project_path(destination, relative);
        if (!fs::exists(fs::symlink_status(destination / relative))) continue;
        if (!fs::is_regular_file(destination / relative))
            throw std::runtime_error("Expected an obsolete generated integration file at " + text(relative) + ".");
        const auto hash = fingerprint(destination / relative);
        const auto recorded = artifact.hash_key ? prior_metadata.find(quoted(artifact.hash_key)) : prior_metadata.end();
        const bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(hash));
        if (!owned && !detail::legacyBuildIntegration(text(relative), lf_fingerprint(destination / relative)))
            throw std::runtime_error("The customized obsolete build integration " + text(relative) +
                " must be reviewed before native ESP-IDF migration; no project files were changed.");
        managed.insert(relative);
    }
    const fs::path obsolete_tools = "tools/platformio";
    project_path(destination, obsolete_tools);
    if (fs::is_directory(destination / obsolete_tools)) {
        for (fs::recursive_directory_iterator it(destination / obsolete_tools), end; it != end; ++it) {
            const auto relative = it->path().lexically_relative(destination);
            project_path(destination, relative);
            if (it->is_directory()) continue;
            if (!it->is_regular_file() || !managed.count(relative))
                throw std::runtime_error("The custom obsolete build integration " + text(relative) +
                    " must be reviewed before native ESP-IDF migration; no project files were changed.");
        }
    }
    const fs::path display_main = "main/CMakeLists.txt";
    if (options.lvgl && (detail::advance7_display(options) || options.lvgl_board == "custom") &&
        fs::is_regular_file(prepared / display_main) && fs::is_regular_file(destination / display_main) &&
        read_file(prepared / display_main).find("ESPOS_LVGL_DISPLAY_SETUP v1") != std::string::npos &&
        read_file(destination / display_main).find("ESPOS_LVGL_DISPLAY_SETUP v1") == std::string::npos) {
        project_path(destination, display_main);
        const auto old_hash = fingerprint(destination / display_main);
        bool owned = false;
        for (const auto* key : {"main_cmake_hash", "startup_hash.main/CMakeLists.txt"}) {
            const auto recorded = prior_metadata.find(quoted(key));
            owned = owned || (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash)));
        }
        if (!owned && !legacy_startup_source(display_main, destination / display_main, old_hash))
            throw std::runtime_error("The customized main/CMakeLists.txt must enable the selected LVGL display startup before regeneration; no project files were changed.");
    }
    for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
        if (!it->is_regular_file()) continue;
        const auto relative = it->path().lexically_relative(prepared);
        if (!lvgl_configuration_source(relative)) continue;
        project_path(destination, relative);
        if (!fs::is_regular_file(destination / relative)) continue;
        const auto old_hash = fingerprint(destination / relative);
        if (old_hash == fingerprint(it->path())) continue;
        bool owned = false;
        for (const auto* prefix : {"lvgl_hash.", "startup_hash."}) {
            const auto recorded = prior_metadata.find(quoted(std::string(prefix) + text(relative)));
            owned = owned || (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash)));
        }
        if (owned) managed.insert(relative);
        else if ((detail::advance7_display(options) && relative != fs::path("Keyboard/CustomDisplayEsp.cpp")) ||
                 (p4_framebuffer_selected(options) && p4_framebuffer_source(relative)))
            throw std::runtime_error("The customized " + text(relative) +
                " must be merged with the selected LVGL display support before regeneration; no project files were changed.");
    }
    if (options.lvgl) {
        // Authored UI documents/assets remain application-owned. These two
        // exact historical framework headers need only their obsolete JSON
        // include redirected to the already installed native Grasp provider.
        const std::string old_include = "#include \"../../3rdParty/JSON/json.hpp\"";
        const fs::path serializer = "components/GeneratedUI/runtime/LVSerial/Serialization";
        for (const auto* name : {"ObjectSerializer.h", "LVCheckBox.h"}) {
            const auto relative = serializer / name;
            project_path(destination, relative);
            if (!fs::is_regular_file(destination / relative)) continue;
            auto content = read_file(destination / relative);
            const auto include_at = content.find(old_include);
            if (include_at == std::string::npos) continue;
            if (!legacy_startup_source(relative, destination / relative, fingerprint(destination / relative)))
                throw std::runtime_error("The customized " + text(relative) +
                    " must use the shared Json.h provider before regeneration; no project files were changed.");
            const auto provider = serializer / "Json.h";
            project_path(destination, provider);
            if (!fs::is_regular_file(destination / provider) ||
                read_file(destination / provider).find("#include <grasp/json/Json.h>") == std::string::npos ||
                read_file(destination / provider).find("grasp::json::") == std::string::npos)
                throw std::runtime_error("The generated UI runtime requires the native Grasp JSON provider in " + text(provider) +
                    ". Send the UI using the current UI Designer before regeneration; no project files were changed.");
            content.replace(include_at, old_include.size(), "#include \"Json.h\"");
            fs::create_directories((prepared / relative).parent_path());
            write_file(prepared / relative, content);
            managed.insert(relative);
        }
    }
    const fs::path boot_logo_asset = detail::boot_logo_asset;
    project_path(destination, boot_logo_asset);
    if (fs::is_regular_file(destination / boot_logo_asset)) {
        const auto recorded = prior_metadata.find(quoted("boot_logo_hash"));
        if (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(fingerprint(destination / boot_logo_asset))))
            managed.insert(boot_logo_asset);
    }
    const bool aspect_boot = aspect_startup_source(prepared);
    if (aspect_boot) {
        // An authored UI owns its documents/assets. Only its separately shipped
        // boot adapter can be replaced from the canonical keyboard template.
        const fs::path adapter = "components/GeneratedUI/_espos/GeneratedUIStartup.cpp";
        const fs::path ui_template = "Keyboard/GeneratedUIStartup.cpp";
        project_path(destination, adapter);
        if (fs::is_regular_file(destination / adapter) && !fs::exists(prepared / adapter) &&
            fs::is_regular_file(prepared / ui_template)) {
            const auto old_hash = fingerprint(destination / adapter);
            const auto key = quoted("startup_hash." + text(adapter));
            const auto recorded = prior_metadata.find(key);
            const bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash));
            const bool pristine = legacy_startup_source(ui_template, destination / adapter, old_hash);
            const auto replacement_hash = fingerprint(prepared / ui_template);
            if (owned || pristine || old_hash == replacement_hash) {
                fs::create_directories((prepared / adapter).parent_path());
                write_file(prepared / adapter, read_file(prepared / ui_template));
                auto metadata = read_file(prepared / "project.json");
                metadata.insert(metadata.rfind('}'), ",\n  " + key + ": " + quoted(std::to_string(replacement_hash)) + "\n");
                write_file(prepared / "project.json", metadata);
            } else if (options.lvgl) {
                const auto custom = read_file(destination / adapter);
                if (!ui_startup_ready_api(custom, graphical_boot_source(prepared)))
                    throw std::runtime_error("The customized generated UI startup adapter must be merged with the current startup readiness and boot-display APIs before regeneration; no project files were changed.");
            }
        }
        for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
            if (!it->is_regular_file()) continue;
            const auto relative = it->path().lexically_relative(prepared);
            if (!startup_source(relative) && !startup_companion(relative)) continue;
            if (relative == fs::path("CMakeLists.txt")) continue; // Existing generated build settings.
            project_path(destination, relative);
            if (!fs::is_regular_file(destination / relative)) continue;
            const auto old_hash = fingerprint(destination / relative);
            if (old_hash == fingerprint(it->path())) continue;
            auto recorded = prior_metadata.find(quoted("startup_hash." + text(relative)));
            bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash));
            const char* previous_key = relative == fs::path("main/CMakeLists.txt") ? "main_cmake_hash" :
                relative == fs::path("components/espos_trace/src/trace_capture.c") ? "trace_capture_hash" : nullptr;
            if (!owned && previous_key) {
                recorded = prior_metadata.find(quoted(previous_key));
                owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash));
            }
            const auto signature_path = relative == adapter ? ui_template : relative;
            if (owned || legacy_startup_source(signature_path, destination / relative, old_hash)) {
                managed.insert(relative);
                continue;
            }
            // Application entry points and notes remain application-owned. A
            // custom main without the Aspect opt-in marker retains the legacy
            // wrapper behavior and may explicitly adopt start_boot() itself.
            if (startup_entry_point(relative) || startup_companion(relative) || !startup_source_active(relative, options)) continue;
            if (keyboard_dependency_source(relative))
                throw std::runtime_error("The customized " + text(relative) +
                    " must be merged with the pinned AdvancedKeyboard dependency before regeneration; no project files were changed.");
            if (relative.extension() != ".cpp" && relative.extension() != ".c" && relative.extension() != ".h" &&
                relative.extension() != ".hpp" && relative.filename() != "CMakeLists.txt") continue;
            if (p4_framebuffer_source(relative))
                throw std::runtime_error("The customized " + text(relative) +
                    " must be merged with P4 caller-framebuffer support before regeneration; no project files were changed.");
            if ((detail::managed_sntp(options) || detail::managed_network_services(options) || detail::managed_mqtt(options)) && (relative == fs::path("main/WifiStartup.h") || relative == fs::path("main/OOBE_AP.cpp")) &&
                !live_wifi_readiness_api(read_file(destination / relative)))
                throw std::runtime_error("The customized " + text(relative) + " must implement wifi_station_has_ip() noexcept for managed networking. Merge the current live Wi-Fi readiness API before regeneration; no project files were changed.");
            if (relative == fs::path("main/CMakeLists.txt")) {
                const auto custom = read_file(destination / relative);
                if (custom.find("ESPOS_ASPECT_STARTUP v1") != std::string::npos &&
                    custom.find("Startup.cpp") != std::string::npos && custom.find("StartupPlan.cpp") != std::string::npos &&
                    (!graphical_boot_source(prepared) || custom.find("StartupProgress.cpp") != std::string::npos) &&
                    (!detail::managed_sntp(options) || (custom.find("ESPOS_CONFIGURED_SNTP") != std::string::npos && custom.find("generated") != std::string::npos)) &&
                    (!detail::managed_network_services(options) || (custom.find("ESPOS_CONFIGURED_NETWORK_SERVICES") != std::string::npos &&
                        custom.find("NetworkServices.cpp") != std::string::npos && custom.find("generated") != std::string::npos)) &&
                    (!detail::managed_mqtt(options) || (custom.find("ESPOS_CONFIGURED_MQTT") != std::string::npos &&
                        custom.find("MqttStartup.cpp") != std::string::npos && custom.find("generated") != std::string::npos)) &&
                    custom.find("aspect") != std::string::npos) continue;
            } else if (relative == fs::path("components/espos_trace/CMakeLists.txt")) {
                if (read_file(destination / relative).find("src/trace_startup.c") != std::string::npos) continue;
            } else if (relative == fs::path("components/cron_scheduler/CMakeLists.txt")) {
                if (read_file(destination / relative).find("src/CronStartup.cpp") != std::string::npos) continue;
            }
            throw std::runtime_error("The customized " + text(relative) +
                " must be merged with Aspect startup/readiness support before regeneration; no project files were changed.");
        }
    }
    const fs::path peripheral_cmake = "components/Drivers/CMakeLists.txt";
    if (fs::is_regular_file(prepared / peripheral_cmake) &&
        read_file(prepared / peripheral_cmake).find("ESPOS_NATIVE_PERIPHERALS v1") != std::string::npos) {
        for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
            if (!it->is_regular_file()) continue;
            const auto relative = it->path().lexically_relative(prepared);
            if (!native_peripheral_source(relative) && !native_peripheral_companion(relative)) continue;
            project_path(destination, relative);
            if (!fs::is_regular_file(destination / relative)) continue;
            const auto old_hash = fingerprint(destination / relative);
            if (old_hash == fingerprint(it->path())) continue;
            const auto recorded = prior_metadata.find(quoted("peripheral_hash." + text(relative)));
            const bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash));
            const auto legacy_build = [](std::uint64_t hash) {
                return hash == 0xbb58051edb654e4bull || hash == 0x5f6d9ad5998c0cb0ull ||
                       hash == 0xf4f1ba7d0d866098ull || hash == 0xa893cf6cc9b3bc52ull;
            };
            const bool legacy = relative == peripheral_cmake &&
                (legacy_build(old_hash) || legacy_build(lf_fingerprint(destination / relative)));
            if (owned || legacy) {
                managed.insert(relative);
                continue;
            }
            if (!native_peripheral_source(relative)) continue;
            if (relative != peripheral_cmake && relative != fs::path("components/Drivers/Peripherals.h") &&
                relative.extension() != ".cpp" && relative.extension() != ".h" && relative.extension() != ".hpp")
                continue; // Local documentation/data remain application-owned.
            if (relative == peripheral_cmake) {
                const auto custom = read_file(destination / relative);
                // Preserve an explicitly integrated application build, including
                // its extra sources and flags. Unknown legacy wiring needs a merge.
                bool compatible = custom.find("ESPOS_NATIVE_PERIPHERALS v1") != std::string::npos;
                for (const auto* required : {"esp_adc", "esp_driver_dac", "esp_driver_gptimer", "esp_driver_twai",
                     "esp_driver_gpio", "esp_driver_ledc", "esp_driver_rmt", "esp_driver_pcnt",
                     "GPIO/GpioDriver/GpioDriver.cpp", "LEDC/LedcDriver/LedcDriver.cpp",
                     "RMT/RmtDriver/RmtDriver.cpp", "PCNT/PcntDriver/PcntDriver.cpp",
                     "ADC/AdcDriver/AdcDriver.cpp", "DAC/DacDriver/DacDriver.cpp",
                     "GPTimer/GpTimerDriver/GpTimerDriver.cpp", "TWAI/TwaiController/TwaiController.cpp"})
                    compatible = compatible && custom.find(required) != std::string::npos;
                if (compatible) continue;
            }
            throw std::runtime_error("The customized " + text(relative) +
                " must be merged with the native peripheral drivers before regeneration; no project files were changed.");
        }
    }
    // Upgrade the optional JSON integration without replacing custom memory
    // backends or application code. Legacy exports predate per-file ownership.
    const fs::path grasp_json_header = "components/grasp/include/grasp/json/Json.h";
    const fs::path grasp_json_vendor = "components/grasp/third_party/nlohmann/include/nlohmann/json.hpp";
    const bool modern_grasp = fs::is_regular_file(prepared / grasp_json_header) && fs::is_regular_file(prepared / grasp_json_vendor);
    if (modern_grasp) {
        const bool active_grasp = grasp_selected(options);
        for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
            if (!it->is_regular_file()) continue;
            const auto relative = it->path().lexically_relative(prepared);
            if (!grasp_component_source(relative) && !grasp_companion_source(relative)) continue;
            project_path(destination, relative);
            if (!fs::is_regular_file(destination / relative)) continue;
            const auto old_hash = fingerprint(destination / relative);
            if (old_hash == fingerprint(it->path())) continue;
            const auto recorded = prior_metadata.find(quoted("grasp_hash." + text(relative)));
            const bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash));
            if (owned || legacy_grasp_json_source(relative, old_hash)) {
                managed.insert(relative);
                continue;
            }
            if (!active_grasp || !grasp_json_integration_source(relative)) continue;
            const auto original = read_file(destination / relative);
            if (relative == fs::path("components/grasp/CMakeLists.txt")) {
                if (original.find("GRASP_NLOHMANN_JSON v1") != std::string::npos &&
                    original.find("third_party/nlohmann/include") != std::string::npos) continue;
            } else if (relative == fs::path("components/grasp/include/Grasp.h")) {
                // A custom core umbrella is compatible unless it still imports
                // the removed ArduinoJson dependency. Preserve local includes.
                if (!std::regex_search(original, std::regex(R"JSON((?:^|\n)\s*#\s*include\s*[<"][^>"\r\n]*arduinojson)JSON", std::regex::icase))) continue;
            }
            throw std::runtime_error("The customized " + text(relative) +
                " must be merged with Grasp's nlohmann/json integration before regeneration; no project files were changed.");
        }
        const fs::path obsolete = "components/grasp/include/grasp/arduinojson/Allocator.h";
        project_path(destination, obsolete);
        if (!fs::exists(prepared / obsolete) && fs::is_regular_file(destination / obsolete)) {
            const auto old_hash = fingerprint(destination / obsolete);
            const auto recorded = prior_metadata.find(quoted("grasp_hash." + text(obsolete)));
            if ((recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash))) ||
                legacy_grasp_json_source(obsolete, old_hash)) managed.insert(obsolete);
            // Customized obsolete adapters remain user-owned source; no API
            // reference is added and no ArduinoJson dependency is selected.
        }
    }
    const fs::path trace_capture = "components/espos_trace/src/trace_capture.c";
    project_path(destination, trace_capture);
    if (!aspect_boot && fs::is_regular_file(prepared / trace_capture) && fs::is_regular_file(destination / trace_capture)) {
        const bool needs_fat_startup = options.trace_enabled && options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly;
        const auto old_hash = fingerprint(destination / trace_capture);
        const auto recorded = prior_metadata.find(quoted("trace_capture_hash"));
        const bool owned = recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash));
        // Exact LF/CRLF capture sources exported before FAT startup. Existing
        // projects predate per-file ownership metadata for this integration.
        const bool legacy = old_hash == 0x05efa45a83ca3391ull || old_hash == 0xa0c177a18b5619b6ull;
        const auto marker = "ESPOS_FAT_STORAGE_AUTOSTART v1";
        if (needs_fat_startup && read_file(prepared / trace_capture).find(marker) == std::string::npos)
            throw std::runtime_error("The source trace wrapper must support configured FAT startup before enabling both features; no project files were changed.");
        if (old_hash != fingerprint(prepared / trace_capture) && (owned || legacy)) managed.insert(trace_capture);
        else if (needs_fat_startup && read_file(destination / trace_capture).find(marker) == std::string::npos)
            throw std::runtime_error("The customized components/espos_trace/src/trace_capture.c must call the configured FAT startup hook before enabling FAT storage with tracing. Merge the updated trace wrapper; no project files were changed.");
    }
    if (prior_metadata.count(quoted("fat_partition_table_hash")) || detail::flash_storage(options)) managed.insert("partitions.fat.csv");
    const fs::path fat_targets = "tools/python/fat_storage_targets.json";
    project_path(destination, fat_targets);
    if (fs::is_regular_file(destination / fat_targets)) {
        const auto hash = fingerprint(destination / fat_targets);
        const auto recorded = prior_metadata.find(quoted("fat_targets_hash"));
        if (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(hash))) managed.insert(fat_targets);
        else if (hash != fingerprint(prepared / fat_targets) && options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly)
            throw std::runtime_error("The customized FAT GPIO capability table must be merged before regeneration; no project files were changed.");
    }
    for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
        if (!it->is_regular_file()) continue;
        const auto relative = it->path().lexically_relative(prepared);
        const bool websocket_source = websocket_component_source(relative) || websocket_companion_source(relative);
        const bool component_source = websocket_source ? websocket_component_source(relative) : lwm2m_component_source(relative);
        if (!component_source && !lwm2m_companion_source(relative) && !websocket_source) continue;
        project_path(destination, relative);
        if (!fs::is_regular_file(destination / relative)) continue;
        const auto old_hash = fingerprint(destination / relative);
        if (old_hash == fingerprint(it->path())) continue;
        const auto recorded = prior_metadata.find(quoted(std::string(websocket_source ? "websocket_hash." : "lwm2m_hash.") + text(relative)));
        if ((recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(old_hash))) ||
                (websocket_source ? detail::legacyWebSocketSource(text(relative), old_hash) : detail::legacyLwm2mSource(text(relative), old_hash))) managed.insert(relative);
        else if (component_source) throw std::runtime_error(std::string("The customized ") +
            (websocket_source ? "WebSocket" : "LwM2M") + " source " + text(relative) +
            " must be merged before upgrading protocol support; no project files were changed.");
        // Guides/examples can contain local notes or application experiments;
        // preserve those edits while still upgrading compatible library code.
    }
    for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
        if (!it->is_regular_file()) continue;
        const auto relative = it->path().lexically_relative(prepared);
        if (!esphome_api_source(relative) && !esphome_api_companion(relative)) continue;
        project_path(destination, relative);
        if (!fs::is_regular_file(destination / relative)) continue;
        const auto original_hash = fingerprint(destination / relative);
        if (original_hash == fingerprint(it->path())) continue;
        const auto recorded = prior_metadata.find(quoted("esphome_api_hash." + text(relative)));
        if (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(original_hash)))
            managed.insert(relative);
        else if (esphome_api_source(relative))
            throw std::runtime_error("The customized ESPHome API source " + text(relative) +
                " must be merged before upgrading protocol support; no project files were changed.");
        // Guides/examples remain application-owned when locally edited.
    }
    for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
        if (!it->is_regular_file()) continue;
        const auto relative = it->path().lexically_relative(prepared);
        const auto* family = discovery_library(relative);
        if (!family) continue;
        project_path(destination, relative);
        if (!fs::is_regular_file(destination / relative)) continue;
        const auto original_hash = fingerprint(destination / relative);
        if (original_hash == fingerprint(it->path())) continue;
        const auto recorded = prior_metadata.find(quoted(std::string(family) + "_hash." + text(relative)));
        if (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(original_hash))) managed.insert(relative);
        else if (within(relative, fs::path("components") / family))
            throw std::runtime_error("The customized " + std::string(family) + " source " + text(relative) +
                " must be merged before upgrading protocol support; no project files were changed.");
    }
    // Deselecting a library retires only unchanged owned files, in the same
    // transaction/backup as settings. Private extensions and notes stay local.
    for (const auto* family : {"ddns", "upnp", "mqtt", "mqtt_agent"}) if (!discovery_selected(options, family)) {
        const auto prefix = std::string(family) + "_hash.";
        for (const auto& entry : prior_metadata) {
            const auto key = decoded_json_string(entry.first);
            if (key.rfind(prefix, 0) != 0) continue;
            const fs::path relative = fs::u8path(key.substr(prefix.size()));
            const auto* recorded_family = discovery_library(relative);
            if (!recorded_family || std::string(recorded_family) != family) continue;
            project_path(destination, relative);
            if (fs::is_regular_file(destination / relative) &&
                entry.second == quoted(std::to_string(fingerprint(destination / relative)))) managed.insert(relative);
        }
    }
    // Legacy sources retain the earlier dependency-list upgrade behavior. New
    // Aspect sources have already checked ownership and boot compatibility.
    const fs::path main_cmake = "main/CMakeLists.txt";
    project_path(destination, main_cmake);
    if (fs::is_regular_file(destination / main_cmake)) {
        const auto original_hash = fingerprint(destination / main_cmake);
        const auto metadata = project_metadata(destination / "project.json");
        const auto recorded = metadata.find(quoted("main_cmake_hash"));
        const bool unchanged_owned = recorded != metadata.end() && recorded->second == quoted(std::to_string(original_hash));
        // Exact canonical exports before selectable application libraries,
        // including the earlier pre-core-library baseline; LF and CRLF forms.
        constexpr std::uint64_t legacy_main[] = {
            0x83a5118fb0ea3e4dull, 0x4e30a4c5112248ebull,
            0x29c3bec65463adbbull, 0x1f921aec4e8a920full};
        if (unchanged_owned || std::find(std::begin(legacy_main), std::end(legacy_main), original_hash) != std::end(legacy_main))
            managed.insert(main_cmake);
    }
    const fs::path config_tool = "tools/python/espos_config.py";
    project_path(destination, config_tool);
    if (fs::is_regular_file(destination / config_tool)) {
        const auto original_hash = fingerprint(destination / config_tool);
        const auto metadata = project_metadata(destination / "project.json");
        const auto recorded = metadata.find(quoted("config_tool_hash"));
        const bool unchanged_owned = recorded != metadata.end() && recorded->second == quoted(std::to_string(original_hash));
        // Exact pre-feature ESPOS parser shipped with generated projects. This
        // upgrade never replaces a customized generated-project script.
        constexpr std::uint64_t pristine_legacy_config_tool = 0x476542eaefd5ab14ull;
        if (unchanged_owned || original_hash == pristine_legacy_config_tool ||
            (aspect_boot && legacy_startup_source(config_tool, destination / config_tool, original_hash))) {
            managed.insert(config_tool);
        } else if (original_hash != fingerprint(prepared / config_tool)
                   && (read_file(destination / config_tool).find("ESPOS_OPTIONAL_CORE_LIBRARIES v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_TRACE_CONFIGURATION v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_APPLICATION_LIBRARIES v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_COAP_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_DDS_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_LWM2M_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_WEBSOCKET_LIBRARY v1") == std::string::npos ||
                       (read_file(prepared / config_tool).find("ESPOS_ESPHOME_API_LIBRARY v1") != std::string::npos &&
                        read_file(destination / config_tool).find("ESPOS_ESPHOME_API_LIBRARY v1") == std::string::npos) ||
                       (read_file(prepared / config_tool).find("ESPOS_DDNS_LIBRARY v1") != std::string::npos &&
                        read_file(destination / config_tool).find("ESPOS_DDNS_LIBRARY v1") == std::string::npos) ||
                       (read_file(prepared / config_tool).find("ESPOS_UPNP_LIBRARY v1") != std::string::npos &&
                        read_file(destination / config_tool).find("ESPOS_UPNP_LIBRARY v1") == std::string::npos) ||
                       ((options.mqtt || options.mqtt_agent) && read_file(destination / config_tool).find("ESPOS_MQTT_LIBRARY v1") == std::string::npos) ||
                       ((detail::managed_network_services(options) || detail::managed_mqtt(options)) && read_file(destination / config_tool).find("ESPOS_NETWORK_SERVICES_CONFIGURATION v1") == std::string::npos) ||
                       (detail::managed_mqtt(options) && read_file(destination / config_tool).find("ESPOS_MQTT_CONFIGURATION v1") == std::string::npos) ||
                       read_file(destination / config_tool).find("ESPOS_FAT_FILESYSTEM_LIBRARY v1") == std::string::npos ||
                       (boot_branding_source(prepared) && read_file(destination / config_tool).find("ESPOS_BOOT_SCREEN_CONFIGURATION v1") == std::string::npos) ||
                       (sntp_source(prepared) && read_file(destination / config_tool).find("ESPOS_SNTP_CONFIGURATION v1") == std::string::npos) ||
                       (read_file(prepared / config_tool).find("ESPOS_LVGL_CONFIGURATION v1") != std::string::npos &&
                        read_file(destination / config_tool).find("ESPOS_LVGL_CONFIGURATION v1") == std::string::npos) ||
                       (aspect_boot && options.profile == Profile::Full &&
                        read_file(destination / config_tool).find("initialize_configured_drivers_checked") == std::string::npos) ||
                       (options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly &&
                        read_file(destination / config_tool).find("ESPOS_FAT_STORAGE_CONFIGURATION v1") == std::string::npos) ||
                       (options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly &&
                        read_file(destination / config_tool).find("ESPOS_FAT_STORAGE_AUTOSTART v1") == std::string::npos) ||
                       (aspect_boot && options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly &&
                        (read_file(destination / config_tool).find("espos_fat_storage_start()") == std::string::npos ||
                         read_file(destination / config_tool).find("espos_startup_uses_aspect") == std::string::npos)) ||
                       (detail::flash_storage(options) && !options.fat_content_directory.empty() &&
                        read_file(destination / config_tool).find("ESPOS_FAT_CONTENT_IMAGE v1") == std::string::npos))) {
            throw std::runtime_error("The customized tools/python/espos_config.py must support the selected libraries, trace, FAT storage and boot screen settings before regeneration. Merge the updated configuration tool into your custom script; no project files were changed.");
        }
    }
    if (options.mqtt_password_provided) {
        project_path(destination, detail::mqtt_secret_path);
        managed.insert(detail::mqtt_secret_path); // Explicit update; never record a password-derived metadata hash.
    }
    for (const bool key : {false,true}) if (key ? options.http_private_key_provided : options.http_token_provided) {
        const auto* path = key ? detail::http_key_path : detail::http_token_path;
        project_path(destination,path); managed.insert(path);
    }
    for (const auto* path : {"partitions.ota.csv","partitions.services.csv"}) {
        project_path(destination,path);
        if (!fs::is_regular_file(destination/path)) continue;
        const auto recorded=prior_metadata.find(quoted("ota_partition_table_hash"));
        if (recorded!=prior_metadata.end() && recorded->second==quoted(std::to_string(fingerprint(destination/path)))) managed.insert(path);
        else if (fs::is_regular_file(prepared/path) && fingerprint(destination/path)==fingerprint(prepared/path)) continue;
        else throw std::runtime_error(std::string("The customized ")+path+" must be merged or restored before changing service partitions; no project files were changed.");
    }
    for (const auto* path : {detail::ota_ca_path,detail::http_certificate_path}) {
        project_path(destination,path);
        if (!fs::is_regular_file(destination/path)) continue;
        const auto recorded=prior_metadata.find(quoted(std::string("service_asset_hash.")+path));
        const auto old=fingerprint(destination/path);
        if (recorded!=prior_metadata.end() && recorded->second==quoted(std::to_string(old))) managed.insert(path);
        else if (fs::is_regular_file(prepared/path) && old!=fingerprint(prepared/path)) throw std::runtime_error("A public service certificate has local edits; merge or remove that asset before replacement. No project files were changed.");
    }
    for (fs::recursive_directory_iterator it(destination),end;it!=end;++it) {
        const auto relative=it->path().lexically_relative(destination);
        const auto* service=service_source(relative);
        if (it->is_directory()) {
            if (!service && !service_companion(relative) && relative!=fs::path("components") && relative!=fs::path("tools") && relative!=fs::path("tools/python") && relative!=fs::path("docs") && relative!=fs::path("examples")) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file() || (!service && !service_companion(relative) && relative!=fs::path("tools/python/service_config.py"))) continue;
        project_path(destination,relative);
        const auto old=fingerprint(it->path()); const auto recorded=prior_metadata.find(quoted("service_hash."+text(relative)));
        if (recorded!=prior_metadata.end() && recorded->second==quoted(std::to_string(old))) managed.insert(relative);
        else if (!service_companion(relative) && fs::is_regular_file(prepared/relative) && old!=fingerprint(prepared/relative)) throw std::runtime_error("The customized service source "+text(relative)+" must be merged before upgrading services; no project files were changed.");
    }
    const fs::path mqtt_ca = detail::mqtt_ca_path;
    project_path(destination, mqtt_ca);
    const auto prior_mqtt_ca = prior_metadata.find(quoted("mqtt_ca_hash"));
    if (!(detail::managed_mqtt(options) && options.mqtt_tls) && !options.mqtt_ca_certificate.empty()) {
        // Keep a prepared trust anchor and its expected public provenance when
        // automatic startup is paused. No inactive certificate content is read.
        if (prior_mqtt_ca != prior_metadata.end()) {
            auto metadata = read_file(prepared / "project.json");
            metadata.insert(metadata.rfind('}'), ",\n  \"mqtt_ca_hash\": " + prior_mqtt_ca->second + "\n");
            write_file(prepared / "project.json", metadata);
        }
    } else if (fs::is_regular_file(destination / mqtt_ca)) {
        const auto old_hash = fingerprint(destination / mqtt_ca);
        const bool owned = prior_mqtt_ca != prior_metadata.end() && prior_mqtt_ca->second == quoted(std::to_string(old_hash));
        if (fs::is_regular_file(prepared / mqtt_ca)) {
            if (owned) managed.insert(mqtt_ca);
            else if (old_hash != fingerprint(prepared / mqtt_ca))
                throw std::runtime_error("The project MQTT CA certificate has local edits; merge or remove that public asset before replacing it. No project files were changed.");
        } else if (owned) managed.insert(mqtt_ca);
    }
    struct Change {
        fs::path relative;
        bool existed = false, install = true, backed_up = false, installed = false;
        std::string original;
        std::uint64_t installed_fingerprint = 0;
        std::uintmax_t bytes = 0;
    };
    std::vector<Change> changes;
    std::set<fs::path> prepared_paths;
    for (fs::recursive_directory_iterator it(prepared), end; it != end; ++it) {
        if (!it->is_regular_file()) continue;
        const auto relative = it->path().lexically_relative(prepared);
        prepared_paths.insert(relative);
        project_path(destination, relative);
        const bool exists = fs::exists(destination / relative);
        if (exists && !fs::is_regular_file(destination / relative))
            throw std::runtime_error("Expected a project file at " + text(relative) + ".");
        if (!exists || managed.count(relative)) {
            Change change;
            change.relative = relative;
            change.existed = exists;
            change.bytes = fs::file_size(it->path());
            if (exists) change.original = read_file(destination / relative);
            changes.push_back(std::move(change));
        }
    }
    // Obsolete integration files and removed generated settings are archived
    // in the same transactional backup as replaced native project settings.
    for (const auto& relative : managed) if (!prepared_paths.count(relative)) {
        project_path(destination, relative);
        if (fs::exists(destination / relative)) {
            if (!fs::is_regular_file(destination / relative)) throw std::runtime_error("Expected a generated file: " + text(relative));
            Change change;
            change.relative = relative;
            change.existed = true;
            change.install = false;
            change.original = read_file(destination / relative);
            changes.push_back(std::move(change));
        }
    }
    // Capture custom ignore bytes and their cleaned replacement together so
    // the normal apply-time comparison also detects a concurrent editor write.
    const fs::path ignore = ".gitignore";
    project_path(destination, ignore);
    if (fs::is_regular_file(destination / ignore)) {
        const auto original = read_file(destination / ignore);
        auto updated = (options.mqtt || options.mqtt_agent || options.mqtt_password_provided) ? detail::mqtt_ignore_rules(without_legacy_ignore_blocks(original)) : without_legacy_ignore_blocks(original);
        if (options.http_service || options.http_private_key_provided || options.http_token_provided) updated=detail::service_ignore_rules(updated);
        if (updated != original) {
            write_file(prepared / ignore, updated);
            Change change;
            change.relative = ignore;
            change.existed = true;
            change.original = original;
            change.bytes = updated.size();
            changes.push_back(std::move(change));
        }
    }
    // project.json is the commit marker for Build/Upload validation.
    std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) {
        if (a.relative == "project.json") return false;
        if (b.relative == "project.json") return true;
        return a.relative < b.relative;
    });
    const std::vector<fs::path> old_build_paths = {
        "build", ".pio", "sdkconfig", "sdkconfig.old", "sdkconfig.espos", "sdkconfig.espos.old",
        "dependencies.lock", "managed_components"};
    std::vector<fs::path> build_paths;
    std::set<fs::path> build_directories;
    for (const auto& relative : old_build_paths) {
        project_path(destination, relative);
        if (fs::exists(destination / relative)) {
            build_paths.push_back(relative);
            if (fs::is_directory(destination / relative)) build_directories.insert(relative);
        }
    }
    project_path(destination, ".creator/regeneration-backups");
    std::vector<fs::path> created_directories;
    const auto make_directories = [&](const fs::path& path) {
        std::vector<fs::path> missing;
        for (auto current_path = path; !same_path(current_path, destination) && !fs::exists(current_path); current_path = current_path.parent_path())
            missing.push_back(current_path);
        for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
            project_path(destination, it->lexically_relative(destination));
            if (fs::create_directory(*it)) created_directories.push_back(*it);
        }
    };
    const auto backup_parent = destination / ".creator/regeneration-backups";
    make_directories(backup_parent);
    fs::path backup;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        const auto candidate = backup_parent / ("regeneration-" + std::to_string(stamp) + "-" + std::to_string(attempt));
        if (fs::create_directory(candidate)) { backup = candidate; created_directories.push_back(backup); break; }
    }
    if (backup.empty()) throw std::runtime_error("Cannot create a project settings backup.");
    std::vector<fs::path> moved_builds;
    current.files_done = staged.files;
    current.bytes_done = staged.bytes;
    current.total_files = staged.files + changes.size() + build_paths.size();
    current.total_bytes = staged.bytes;
    for (const auto& change : changes) current.total_bytes += change.bytes;
    const auto update = [&](const std::string& message) {
        current.status = message;
        if (progress) progress(current);
    };
    const auto check_build_state = [&] {
        for (const auto& relative : old_build_paths) {
            if (build_directories.count(relative)) check_build_scaffold(destination, relative, cancel);
            else {
                cancelled(cancel);
                project_path(destination, relative);
                if (fs::exists(fs::symlink_status(destination / relative)))
                    throw std::runtime_error("Build state changed during regeneration: " + text(relative));
            }
        }
    };
    const auto backup_build = [&](const auto& self, const fs::path& relative) -> void {
        cancelled(cancel);
        project_path(destination, relative);
        const auto source_path = destination / relative;
        const auto target_path = backup / "build-state" / relative;
        make_directories(target_path.parent_path());
        project_path(destination, target_path.lexically_relative(destination));

        // Allocate the journal entry before moving anything. Once publish
        // succeeds, cancellation/callback failures must restore this entry.
        moved_builds.push_back(relative);
        bool split = false;
        try {
            publish(source_path, target_path, cancel);
        } catch (const std::system_error& error) {
            moved_builds.pop_back();
            if (!can_split_build_backup(error, source_path, target_path)) throw;
            split = true;
        } catch (...) {
            moved_builds.pop_back();
            throw;
        }
        if (split) {
            // An editor can hold only a directory (often its working
            // directory) open without allowing its rename. Back up unlocked
            // children instead, preserving only the empty held-open scaffold.
            // Create the mirror exclusively; never merge an unexpected target.
            created_directories.push_back(target_path);
            bool created = false;
            try {
                created = fs::create_directory(target_path);
            } catch (...) {
                created_directories.pop_back();
                throw;
            }
            if (!created) {
                created_directories.pop_back();
                throw std::runtime_error("Build backup destination already exists: " + text(target_path));
            }
            std::vector<fs::path> children;
            for (const auto& entry : fs::directory_iterator(source_path)) {
                cancelled(cancel);
                children.push_back(entry.path().filename());
            }
            std::sort(children.begin(), children.end());
            current.total_files += children.size();
            for (const auto& child : children) self(self, relative / child);
            check_build_scaffold(destination, relative, cancel);
        }
        ++current.files_done;
        update("Backing up " + text(relative));
    };
    try {
        cancelled(cancel);
        update("Backing up previous build state");
        for (const auto& relative : build_paths) {
            backup_build(backup_build, relative);
        }
        check_build_state();
        for (auto& change : changes) {
            cancelled(cancel);
            // project.json is the commit marker. Check again after apply
            // callbacks so a concurrent build cannot leave stale cache files
            // active under newly committed project settings.
            if (change.relative == fs::path("project.json")) check_build_state();
            const auto output = destination / change.relative;
            project_path(destination, change.relative);
            if (change.existed) {
                if (!fs::is_regular_file(output) || read_file(output) != change.original)
                    throw std::runtime_error("Project file changed during regeneration: " + text(change.relative));
                const auto saved = backup / "files" / change.relative;
                make_directories(saved.parent_path());
                publish(output, saved, cancel);
                change.backed_up = true;
            }
            if (change.install) {
                make_directories(output.parent_path());
                change.installed_fingerprint = fingerprint(prepared / change.relative);
                publish(prepared / change.relative, output, cancel);
                change.installed = true;
            }
            ++current.files_done;
            current.bytes_done += change.bytes;
            update("Updating " + text(change.relative));
        }
        cancelled(cancel);
    } catch (...) {
        const auto original_error = std::current_exception();
        std::string rollback_error;
        for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
            try {
                const auto output = destination / it->relative;
                project_path(destination, it->relative);
                if (it->installed) {
                    if (!fs::is_regular_file(output) || fingerprint(output) != it->installed_fingerprint)
                        throw std::runtime_error("A regenerated file was edited concurrently: " + text(it->relative));
                    fs::remove(output);
                }
                if (it->backed_up) publish(backup / "files" / it->relative, output, nullptr);
            } catch (const std::exception& error) { rollback_error += std::string(error.what()) + "\n"; }
        }
        for (auto it = moved_builds.rbegin(); it != moved_builds.rend(); ++it) {
            try {
                project_path(destination, *it);
                make_directories((destination / *it).parent_path());
                publish(backup / "build-state" / *it, destination / *it, nullptr);
            } catch (const std::exception& error) { rollback_error += std::string(error.what()) + "\n"; }
        }
        if (!rollback_error.empty()) throw std::runtime_error("Regeneration stopped; some files could not be restored automatically. Previous settings/build state remain in " + text(backup) + ".\n" + rollback_error);
        for (auto it = created_directories.rbegin(); it != created_directories.rend(); ++it) {
            std::error_code ignored;
            if (same_path(fs::weakly_canonical(*it).parent_path(), fs::weakly_canonical(it->parent_path())) && within(*it, destination))
                fs::remove(*it, ignored); // Only remove empty directories we created.
        }
        std::rethrow_exception(original_error);
    }
    current.status = "Project regenerated";
    if (progress) { try { progress(current); } catch (...) { /* Regeneration already committed. */ } }
    return {destination, changes.size(), current.total_bytes - staged.bytes, staged.build_instructions, backup};
}

}  // namespace espos::creator

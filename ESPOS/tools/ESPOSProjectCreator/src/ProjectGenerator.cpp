#include "ProjectGenerator.h"
#include "FatConfiguration.h"
#include "Lwm2mLegacyHashes.h"
#include "WebSocketLegacyHashes.h"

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
        {Board::GenericS3, "esp32s3", "ESP32-S3", "xtensa-esp32s3-elf-gcc", "esp32-s3-devkitc-1", false, true},
        {Board::GenericEsp32, "esp32", "ESP32", "xtensa-esp32-elf-gcc", "esp32dev", false, true},
        {Board::GenericS2, "esp32s2", "ESP32-S2", "xtensa-esp32s2-elf-gcc", "esp32-s2-saola-1", false, true},
        {Board::GenericC2, "esp32c2", "ESP32-C2", "riscv32-esp-elf-gcc", "esp32-c2-devkitm-1", false, true},
        {Board::GenericC3, "esp32c3", "ESP32-C3", "riscv32-esp-elf-gcc", "esp32-c3-devkitm-1", false, true},
        {Board::GenericC5, "esp32c5", "ESP32-C5", "riscv32-esp-elf-gcc", "esp32-c5-devkitc-1", false, true},
        {Board::GenericC6, "esp32c6", "ESP32-C6", "riscv32-esp-elf-gcc", "esp32-c6-devkitc-1", false, true},
        {Board::GenericC61, "esp32c61", "ESP32-C61", "riscv32-esp-elf-gcc", "esp32-c61-devkitc1", false, true},
        {Board::GenericH2, "esp32h2", "ESP32-H2", "riscv32-esp-elf-gcc", "esp32-h2-devkitm-1", false, false},
        {Board::CrowPanelP4, "esp32p4", "ESP32-P4 (CrowPanel 9-inch 1024 x 600)", "riscv32-esp-elf-gcc", "espos-crowpanel-p4", false, true},
        {Board::GenericH21, "esp32h21", "ESP32-H21 (preview)", "riscv32-esp-elf-gcc", nullptr, true, false},
        {Board::GenericH4, "esp32h4", "ESP32-H4 (preview)", "riscv32-esp-elf-gcc", nullptr, true, false},
        {Board::GenericS31, "esp32s31", "ESP32-S31 (preview)", "riscv32-esp-elf-gcc", "esp32-s31-coreboard-1", true, true},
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
    {"fat_filesystem", &Options::fat_filesystem, "components/fat_filesystem", false},
    {"core_mqtt", &Options::core_mqtt, "third_party/freertos_libraries/components/core_mqtt", true},
    {"core_mqtt_agent", &Options::core_mqtt_agent, "third_party/freertos_libraries/components/core_mqtt_agent", true},
    {"core_sntp", &Options::core_sntp, "third_party/freertos_libraries/components/core_sntp", true},
    {"core_json", &Options::core_json, "third_party/freertos_libraries/components/core_json", true},
    {"core_pkcs11", &Options::core_pkcs11, "third_party/freertos_libraries/components/core_pkcs11", true}};
bool library_enabled(const Options& options, const Library& library)
{
    return options.*library.enabled || (library.enabled == &Options::core_mqtt && options.core_mqtt_agent)
        || (library.enabled == &Options::task_scheduler && options.profile == Profile::Full)
        || (library.enabled == &Options::grasp && (options.vault || options.amqp || options.coap || options.dds || options.lwm2m || options.websocket || options.lvgl));
}
bool grasp_selected(const Options& options)
{
    for (const auto& library : libraries)
        if (library.enabled == &Options::grasp) return library_enabled(options, library);
    return false;
}
std::uint64_t fingerprint(const fs::path& path);

std::string text(const fs::path& path) { return path.generic_u8string(); }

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

void publish(const fs::path& stage, const fs::path& destination, const std::atomic_bool* cancel)
{
    // A check followed by std::filesystem::rename can replace a directory
    // created concurrently on POSIX. Use each platform's exclusive rename.
#if defined(_WIN32)
    DWORD error = ERROR_SUCCESS;
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        cancelled(cancel);
        if (MoveFileW(stage.c_str(), destination.c_str())) return;
        error = GetLastError();
        if (attempt == 9 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION)) break;
        std::error_code status_error;
        if (fs::exists(fs::symlink_status(destination, status_error))) break;
        // File indexers and cloud-sync clients can briefly hold freshly written
        // staging files open. Retry only the same exclusive rename; an existing
        // destination is never replaced and persistent failures remain errors.
        std::this_thread::sleep_for(std::chrono::milliseconds(25 * (attempt + 1)));
    }
    throw std::system_error(static_cast<int>(error), std::system_category(), "Cannot publish project; existing output was preserved");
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

bool excluded(const fs::path& relative)
{
    // Component tests have independent SDK configurations and build trees.
    // Export production components without their local test workspaces.
    for (const auto* tests : {"components/Drivers/tests", "components/espos_trace/tests", "components/cron_scheduler/tests", "components/grasp/tests", "components/vault/tests", "components/aspect/tests", "components/amqp/tests", "components/coap/tests", "components/dds/tests", "components/lwm2m/tests", "components/websocket/tests", "components/fat_filesystem/tests"})
        if (relative == fs::path(tests) || relative.generic_u8string().rfind(std::string(tests) + "/", 0) == 0) return true;
    for (const auto& part : relative) {
        auto name = part.u8string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name == ".git" || name == ".svn" || name == "build" || name == "bin"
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
    if (detail::flash_storage(options)) return "sdkconfig.project.defaults";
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
    if (detail::flash_storage(options) && options.board == Board::CrowPanelP4) {
        // Keep the board's PSRAM/display defaults while replacing only its
        // partition selection. A single defaults file works with IDF and PIO.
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
        value += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.ngram.csv\"\n";
    }
    if (detail::flash_storage(options))
        value += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.fat.csv\"\n";
    if (detail::flash_storage(options) && !options.fat_content_directory.empty())
        value += "CONFIG_FATFS_LFN_HEAP=y\n";
    return value;
}

std::string platformio_config(const Options& options)
{
    std::string value =
        "; Generated for PlatformIO Core 6.2 or newer.\n"
        "; Keep the ESP-IDF package pinned to the bundled ESPOS baseline.\n"
        "[platformio]\ndefault_envs = espos\nsrc_dir = main\n\n"
        "[env:espos]\n"
        "platform = https://github.com/pioarduino/platform-espressif32/releases/download/61.04.00/platform-espressif32.zip\n"
        "framework = espidf\nboard = ";
    value += std::string(target_info(options.board).platformio_board) + "\n";
    value += "platform_packages =\n"
        "    platformio/framework-espidf@4.60100.0\n    platformio/";
    value += std::string(target_info(options.board).compiler).rfind("riscv32-", 0) == 0 ? "toolchain-riscv32-esp" : "toolchain-xtensa-esp-elf";
    value += "@15.2.0+20251204\n"
        "board_build.cmake_extra_args = -DSDKCONFIG_DEFAULTS=" + preset_defaults(options) + " -DESPOS_PLATFORMIO=ON\n"
        "extra_scripts = post:tools/platformio/fat_image.py\n";
    if (options.board != Board::CrowPanelP4) {
        // The board supplies the chip's tool/debug definitions. Match IDF's
        // conservative default flash size until a specific S3 board is chosen.
        value += "board_build.flash_size = 2MB\nboard_upload.flash_size = 2MB\n";
    }
    if (detail::flash_storage(options)) value += "board_build.partitions = partitions.fat.csv\n";
    else if (options.profile == Profile::Full)
        value += std::string("board_build.partitions = ") +
            (options.board == Board::CrowPanelP4 ? "partitions.crowpanel.csv\n" : "partitions.ngram.csv\n");
    value += "monitor_speed = 115200\nupload_speed = 460800\n";
    return value;
}

const char* crowpanel_platformio_board()
{
    return R"JSON({
  "name": "Elecrow CrowPanel Advanced 9-inch ESP32-P4 (1024x600)",
  "vendor": "Elecrow",
  "url": "https://github.com/Elecrow-RD/CrowPanel-Advanced-9inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen",
  "frameworks": ["espidf"],
  "build": {
    "mcu": "esp32p4",
    "f_cpu": "360000000L",
    "f_flash": "80000000L",
    "flash_mode": "qio"
  },
  "upload": {
    "flash_size": "16MB",
    "maximum_size": 16777216,
    "maximum_ram_size": 786432,
    "bootloader_offset": "0x2000",
    "protocol": "esptool",
    "require_upload_port": true,
    "speed": 460800
  },
  "debug": {
    "openocd_target": "esp32p4.cfg",
    "default_tool": "esp-builtin",
    "onboard_tools": ["esp-builtin"]
  }
}
)JSON";
}

const char* platformio_python_setup()
{
    return R"PY(#!/usr/bin/env python3
"""Provide ESPOS's YAML dependency in PlatformIO's dedicated IDF environment."""
import importlib
import subprocess
import sys


def main():
    try:
        import yaml
        return 0
    except ImportError:
        pass
    print("Installing ESPOS configuration dependency PyYAML 6.0.3 in the PlatformIO IDF environment...", flush=True)
    try:
        try:
            import pip
        except ImportError:
            subprocess.check_call([sys.executable, "-m", "ensurepip", "--upgrade"])
        subprocess.check_call([
            sys.executable, "-m", "pip", "install", "--no-input",
            "--disable-pip-version-check", "PyYAML==6.0.3",
        ])
        importlib.invalidate_caches()
        import yaml
    except (ImportError, OSError, subprocess.CalledProcessError) as error:
        print("Cannot prepare the ESPOS YAML dependency: " + str(error), file=sys.stderr)
        print('Install it in this environment with: "' + sys.executable + '" -m pip install PyYAML==6.0.3', file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
)PY";
}

const char* platformio_cmake_setup()
{
    return R"CMAKE(
# PlatformIO creates a separate IDF Python environment. Prepare ESPOS's YAML
# dependency there before invoking the regular configuration generator.
if(ESPOS_PLATFORMIO)
    if(NOT PYTHON)
        message(FATAL_ERROR "PlatformIO did not select its ESP-IDF Python environment")
    endif()
    execute_process(
        COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/tools/platformio/ensure_yaml.py"
        RESULT_VARIABLE espos_python_setup_result)
    if(NOT espos_python_setup_result EQUAL 0)
        message(FATAL_ERROR "Unable to prepare the ESPOS Python dependency. See the installation output above.")
    endif()
endif()

)CMAKE";
}

std::string instructions(const Options& options)
{
    std::string value = "# " + options.project_name + "\n\nGenerated ESPOS firmware for ";
    value += std::string(target_info(options.board).label) + ".\n";
    value += "\nInstall ESP-IDF 6.1.x and activate its development environment (ESP-IDF terminal on Windows; source export.sh on Linux/macOS). "
        "CMake 3.22 or newer, Ninja, the matching Espressif target toolchain, and the IDF Python environment are required.\n\n"
        "From this project directory:\n\n```sh\npython -m pip install -r tools/python/requirements.txt\n"
        "cmake --preset espos\ncmake --build --preset espos\n```\n\n"
        "The selected target and board defaults are recorded in CMakePresets.json. "
        "Use the activated ESP-IDF environment for every command. After building, idf.py -B build flash monitor can program a connected board. "
        "Generating and building this project does not flash hardware.\n\n"
        "Edit espos.yaml to configure the application. The minimal profile runs one statically allocated ESP-OS task. "
        "Every profile also starts the built-in core-0 cron scheduler and its callback worker; see docs/cron-scheduler.md. "
        "The Libraries selections add Task Scheduler, Grasp, Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket and FAT filesystem dependencies to the application; see docs/core-libraries.md. "
        "Grasp is selected by default for application dynamic memory, internal RAM and PSRAM; see docs/memory-management.md. "
        "Vault provides password hashing; see docs/vault.md. "
        "Aspect provides opt-in asynchronous lifecycle/dependency orchestration through an aspect dependency; see docs/aspect.md. "
        "AMQP 0-9-1 publishing and consuming with verified TLS is available through an amqp dependency; see docs/amqp.md. "
        "CoAP datagram requests and responses are available through a coap dependency; see docs/coap.md. "
        "DDS-XRCE agent-based publishing and subscribing are available through a dds dependency; see docs/dds.md. "
        "LwM2M device management is available through a lwm2m dependency; see docs/lwm2m.md. "
        "WebSocket messaging is available through a websocket dependency; see docs/websocket.md. "
        "Configured FAT storage mounts before application startup using the SDK fat_filesystem adapter, with formatting disabled. Mount failures are logged and the application still starts; see docs/fat-filesystem.md. "
        "Full enables the existing driver, scheduler, and trie services. LVGL and keyboard components are available on every processor; automatic display and keyboard startup currently uses the CrowPanel P4 drivers. "
        "Use ESPOS Project Creator's Regenerate project action after changing settings; it preserves application sources, backs up generated settings, "
        "and moves old build directories and SDK configuration aside so the new defaults apply. "
        "Untouched generated main/CMakeLists.txt files are upgraded with a backup; customized application wiring is preserved. "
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
    if (options.board == Board::CrowPanelP4) value += "\nESP32-P4 requires an external radio and a configured transport/backend. Selecting Wi-Fi includes the software but does not configure the companion-radio transport.\n";
    else value += "\nDisplay wiring and panel support are board-specific. This project does not initialize a display; connect an LVGL display and input driver for your board. Configure flash size and other hardware details using idf.py -B build menuconfig.\n";
    if (options.lvgl) {
        value += "\nThe pinned LVGL archive is downloaded on first configure. Keyboard layouts and an English 16 KiB prediction model are included; "
            "ADVANCED_KEYBOARD_MODELS can select other bundled language:size profiles subject to available flash.\n";
        if (options.board == Board::CrowPanelP4)
            value += "\nThe CrowPanel display profile uses its PSRAM/flash defaults and downloads the EK79007 LCD and GT911 touch dependencies through the ESP-IDF component manager.\n";
    }
    if (target_info(options.board).preview)
        value += "\nThis processor has preview support in ESP-IDF 6.1. Install its matching SDK/toolchain and use the native CMake workflow if a PlatformIO board definition is unavailable.\n";
    value += "\nThis export contains firmware sources and selected libraries. Desktop tools, corpora, existing builds, saved credentials and the source checkout's sdkconfig were excluded. "
        "project.json records the generation settings without machine-specific source paths.\n";
    if (options.platformio) {
        value += "\n## PlatformIO\n\nThis folder can also be opened as a PlatformIO project. Install PlatformIO Core 6.2 or newer "
            "(or a PlatformIO IDE using that Core), then run:\n\n```sh\npio run -e espos\n```\n\n"
            "The generated platformio.ini pins pioarduino 61.04.00, ESP-IDF 6.1.0 and the matching compiler. "
            "PlatformIO installs its framework and compiler on the first build. "
            "The generated tools/platformio/ensure_yaml.py installs PyYAML 6.0.3 if missing in PlatformIO's dedicated IDF Python environment. "
            "Keep these pins aligned with the bundled ESP-OS kernel and network sources. "
            "The P4 board definition is in boards/espos-crowpanel-p4.json. "
            "Generic processor exports use a conservative 2 MiB flash setting; adjust flash settings to match your hardware. "
            "Use a project and PlatformIO package path without spaces, as required by this ESP-IDF builder.\n\n"
            "PlatformIO writes build output to .pio and configuration to sdkconfig.espos. "
            "Its board defaults match the CMake preset; the two build directories/configurations remain separate. "
            "Edit espos.yaml for features. To change board/profile defaults after an initial build, regenerate the project in ESPOS Project Creator. "
            "Regeneration preserves application sources and backs up the prior settings and build state. The existing CMake workflow remains available.\n";
    }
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
        const auto& processor = target_info(options.board);
        if (options.lvgl && options.profile != Profile::Full) return "LVGL requires the full profile.";
        if (options.wifi && !processor.wifi) return std::string(processor.label) + " has no Wi-Fi radio; disable Wi-Fi for this processor.";
        if (options.platformio && (!processor.platformio_board || !*processor.platformio_board))
            return std::string(processor.label) + " has no board definition in the pinned PlatformIO platform. Clear Create PlatformIO project to use native ESP-IDF.";
        if (options.source_root.empty() || !fs::is_directory(options.source_root)) return "Select the ESPOS firmware source directory.";
        const auto root = fs::canonical(options.source_root);
        for (const auto* path : {"CMakeLists.txt", "main/CMakeLists.txt", "main/minimal.cpp", "third_party/freertos/CMakeLists.txt", "components/cron_scheduler/CMakeLists.txt"})
            if (!fs::is_regular_file(root / path)) return std::string("The ESPOS source is missing ") + path + ".";
        if (options.wifi) for (const auto* component : network_components)
            if (!fs::is_regular_file(root / "third_party/wifi/components" / component / "CMakeLists.txt"))
                return std::string("The selected source is missing the bundled Wi-Fi component ") + component + ".";
        for (const auto& library : libraries) if (library_enabled(options, library))
            if (!fs::is_regular_file(root / library.source / "CMakeLists.txt"))
                return std::string("The selected source is missing the bundled library ") + library.name + ".";
        if (detail::flash_storage(options)) detail::fat_partition_table(options);
        if (options.trace_enabled && !fs::is_regular_file(root / "components/espos_trace/CMakeLists.txt"))
            return "The selected source is missing the ESPOS trace recorder.";
        if (options.output_parent.empty() || !fs::is_directory(options.output_parent)) return "Select an existing output parent directory.";
        const auto parent = fs::canonical(options.output_parent);
        const auto destination = (parent / options.project_name).lexically_normal();
        if (options.platformio && destination.u8string().find_first_of(" \t\r\n") != std::string::npos)
            return "PlatformIO's ESP-IDF builder requires a project path without spaces. Choose another destination parent.";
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
        + "\n\nlvgl:\n  enabled: " + (options.lvgl ? "true" : "false")
        + "\n\nlibraries:\n";
    for (const auto& library : libraries)
        value += std::string("  ") + library.name + ": " + (library_enabled(options, library) ? "true" : "false") + "\n";
    value += std::string("\ntrace:\n  enabled: ") + (options.trace_enabled ? "true" : "false")
        + "\n  buffer_events: " + std::to_string(options.trace_buffer_events)
        + "\n  stream: " + (options.trace_enabled && options.trace_stream ? "true" : "false") + "\n";
    return value + detail::fat_yaml(options) + "\ni2c: []\ndrivers: []\n";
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
    for (const auto* path : {"main", "components", "Keyboard", "Keyboards"}) {
        cancelled(cancel);
        add_tree(items, root, path);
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
    add_file(items, root, "tools/advanced_keyboard_dependency.cmake", false);
    for (const auto* path : {"tools/python/espos_config.py", "tools/python/requirements.txt",
             "tools/python/pack_ngram_partition.py", "tools/python/build_ngtr_index.py", "tools/python/fat_storage_targets.json"}) add_file(items, root, path);

    auto cmake = read_file(root / "CMakeLists.txt");
    const std::string marker = "project(ESPOS)";
    const auto position = cmake.find(marker);
    if (position == std::string::npos || cmake.find(marker, position + marker.size()) != std::string::npos)
        throw std::runtime_error("The ESPOS CMake project declaration changed; this source version cannot be renamed safely.");
    cmake.replace(position, marker.size(), "project(" + options.project_name + ")");
    if (options.platformio) {
        const auto first_line = cmake.find('\n');
        if (cmake.rfind("cmake_minimum_required(", 0) != 0 || first_line == std::string::npos)
            throw std::runtime_error("The ESPOS CMake header changed; PlatformIO dependency setup cannot be inserted safely.");
        cmake.insert(first_line + 1, platformio_cmake_setup());
    }
    for (auto& item : items) if (item.relative == "CMakeLists.txt") {
        item.generated = cmake;
        item.bytes = cmake.size();
    }
    add_generated(items, "espos.yaml", yaml(options));
    add_generated(items, "CMakePresets.json", presets(options));
    add_generated(items, "sdkconfig.project.defaults", project_defaults(options));
    const auto fat_partitions = detail::fat_partition_table(options);
    if (!fat_partitions.empty()) add_generated(items, "partitions.fat.csv", fat_partitions);
    if (options.platformio) {
        add_generated(items, "platformio.ini", platformio_config(options));
        add_generated(items, "tools/platformio/ensure_yaml.py", platformio_python_setup());
        add_file(items, root, "tools/platformio/fat_image.py");
        if (options.board == Board::CrowPanelP4)
            add_generated(items, "boards/espos-crowpanel-p4.json", crowpanel_platformio_board());
        const auto ignore = std::find_if(items.begin(), items.end(), [](const Item& item) { return item.relative == ".gitignore"; });
        const std::string additions = "\n# PlatformIO build output and per-environment configuration\n.pio/\nsdkconfig.espos\nsdkconfig.espos.old\n";
        if (ignore == items.end()) add_generated(items, ".gitignore", additions);
        else {
            ignore->generated = read_file(root / ".gitignore") + additions;
            ignore->bytes = ignore->generated->size();
        }
    }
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
        + ",\n  \"platformio\": " + (options.platformio ? "true" : "false")
        + ",\n  \"config_tool_hash\": " + quoted(std::to_string(fingerprint(root / "tools/python/espos_config.py")))
        + ",\n  \"main_cmake_hash\": " + quoted(std::to_string(fingerprint(root / "main/CMakeLists.txt")))
        + ",\n  \"fat_targets_hash\": " + quoted(std::to_string(fingerprint(root / "tools/python/fat_storage_targets.json")))
        + detail::fat_metadata(options);
    if (!fat_partitions.empty())
        project_metadata += ",\n  \"fat_partition_table_hash\": " + quoted(std::to_string(detail::content_fingerprint(fat_partitions)));
    if (options.platformio)
        project_metadata += ",\n  \"fat_image_tool_hash\": " + quoted(std::to_string(fingerprint(root / "tools/platformio/fat_image.py")));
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
        if (item.relative == fs::path("components/espos_trace/src/trace_capture.c"))
            project_metadata += ",\n  \"trace_capture_hash\": " + quoted(std::to_string(fingerprint(item.source)));
        if (lwm2m_component_source(item.relative) || lwm2m_companion_source(item.relative))
            project_metadata += ",\n  " + quoted("lwm2m_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (grasp_component_source(item.relative) || grasp_companion_source(item.relative))
            project_metadata += ",\n  " + quoted("grasp_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (native_peripheral_source(item.relative) || native_peripheral_companion(item.relative))
            project_metadata += ",\n  " + quoted("peripheral_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
        if (websocket_component_source(item.relative) || websocket_companion_source(item.relative))
            project_metadata += ",\n  " + quoted("websocket_hash." + relative) + ": " + quoted(std::to_string(fingerprint(item.source)));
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
    const std::string commands = options.platformio
        ? "Open this folder in PlatformIO IDE (Core 6.2+), or run:\n\npio run -e espos\n\nThe CMake presets are also available."
        : "In an activated ESP-IDF 6.1 terminal, open the generated project directory and run:\n\n"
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
    if (source.size() > 65536) throw std::runtime_error("Project metadata is too large.");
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

std::string regenerated_yaml(const std::string& contents, const Options& options)
{
    std::map<std::string, std::map<std::string, std::string>> changes = {
        {"espos", {{"name", quoted(options.project_name)}, {"profile", options.profile == Profile::Minimal ? "minimal" : "full"}}},
        {"wifi", {{"enabled", options.wifi ? "true" : "false"}}},
        {"lvgl", {{"enabled", options.lvgl ? "true" : "false"}}}};
    for (const auto& library : libraries)
        changes["libraries"][library.name] = library_enabled(options, library) ? "true" : "false";
    changes["trace"]["enabled"] = options.trace_enabled ? "true" : "false";
    changes["trace"]["stream"] = options.trace_enabled && options.trace_stream ? "true" : "false";
    changes["trace"]["buffer_events"] = std::to_string(options.trace_buffer_events);
    const std::regex header(R"(^([a-zA-Z_][a-zA-Z0-9_-]*):[ \t]*(.*)$)");
    const std::regex child(R"(^( +)([a-zA-Z_][a-zA-Z0-9_-]*):[ \t]*(.*)$)");
    std::set<std::string> sections;
    std::string section, output;
    std::set<std::string> changed;
    size_t indent = 0;
    bool document_started = false;
    bool skipping_fat = false, saw_fat = false;
    const auto newline = contents.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    const auto finish_section = [&] {
        if (section.empty()) return;
        for (const auto& entry : changes.at(section)) if (!changed.count(entry.first))
            output += std::string(indent ? indent : 2, ' ') + entry.first + ": " + entry.second + newline;
    };
    std::istringstream input(contents);
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (skipping_fat) {
            if (line.empty() || line.front() == ' ' || line.front() == '\t' || line.front() == '#') continue;
            skipping_fat = false;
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
            const bool allowed = canonical || (selected == "partitions_singleapp.csv" && !fs::exists(destination / "partitions_singleapp.csv")) ||
                (prior_flash && selected == "partitions.fat.csv");
            if (!allowed) throw std::runtime_error(std::string("The project selects a custom partition layout in ") + config +
                " (" + selected + "). Merge that layout into the source template before selecting internal FAT storage; no project files were changed.");
        }
        if (std::regex_search(contents, match, std::regex(R"((?:^|\n)CONFIG_PARTITION_TABLE_OFFSET=([^\r\n]+))")) &&
            match[1] != "0x8000" && match[1] != "32768")
            throw std::runtime_error("Internal FAT generation requires the standard partition-table offset 0x8000; merge the custom flash layout first.");
        if (std::regex_search(contents, match, std::regex(R"((?:^|\n)CONFIG_ESPTOOLPY_FLASHSIZE_([0-9]+)MB=y)"))) {
            const unsigned expected = options.board == Board::CrowPanelP4 ? 16 : 2;
            const auto old_target = metadata.find(quoted("target"));
            if (old_target != metadata.end() && old_target->second == quoted(target(options)) && std::stoul(match[1]) < expected)
                throw std::runtime_error(std::string("The project flash size in ") + config + " is smaller than the generated layout. Resolve the board flash configuration before regenerating.");
        }
    }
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
            (!field("platformio").empty() && field("platformio") != "true" && field("platformio") != "false"))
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
        validate_fat_regeneration(options, destination, metadata);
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
        "project.json", "README.md", "platformio.ini", "tools/platformio/ensure_yaml.py",
        "boards/espos-crowpanel-p4.json"};
    // Upgrade untouched LwM2M integration sources, including the first release
    // before file ownership was recorded. Refuse customized code before any
    // project mutation rather than producing incompatible security APIs.
    const auto prior_metadata = project_metadata(destination / "project.json");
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
            const bool legacy = relative == peripheral_cmake &&
                (old_hash == 0xbb58051edb654e4bull || old_hash == 0x5f6d9ad5998c0cb0ull ||
                 old_hash == 0xf4f1ba7d0d866098ull || old_hash == 0xa893cf6cc9b3bc52ull);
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
    if (fs::is_regular_file(prepared / trace_capture) && fs::is_regular_file(destination / trace_capture)) {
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
    const fs::path fat_image_tool = "tools/platformio/fat_image.py";
    project_path(destination, fat_image_tool);
    if (fs::is_regular_file(destination / fat_image_tool)) {
        const auto hash = fingerprint(destination / fat_image_tool);
        const auto recorded = prior_metadata.find(quoted("fat_image_tool_hash"));
        if (recorded != prior_metadata.end() && recorded->second == quoted(std::to_string(hash))) managed.insert(fat_image_tool);
        else if (options.platformio && detail::flash_storage(options) && !options.fat_content_directory.empty() &&
                 hash != fingerprint(prepared / fat_image_tool))
            throw std::runtime_error("The customized PlatformIO FAT image script must be merged before generating an upload image; no project files were changed.");
    }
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
    // Upgrade only an untouched generated application dependency list. Preserve
    // custom main wiring; source files under main are never managed here.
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
        if (unchanged_owned || original_hash == pristine_legacy_config_tool) {
            managed.insert(config_tool);
        } else if (original_hash != fingerprint(prepared / config_tool)
                   && (read_file(destination / config_tool).find("ESPOS_OPTIONAL_CORE_LIBRARIES v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_TRACE_CONFIGURATION v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_APPLICATION_LIBRARIES v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_COAP_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_DDS_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_LWM2M_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_WEBSOCKET_LIBRARY v1") == std::string::npos ||
                       read_file(destination / config_tool).find("ESPOS_FAT_FILESYSTEM_LIBRARY v1") == std::string::npos ||
                       (options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly &&
                        read_file(destination / config_tool).find("ESPOS_FAT_STORAGE_CONFIGURATION v1") == std::string::npos) ||
                       (options.fat_filesystem && options.fat_backend != FatStorage::LibraryOnly &&
                        read_file(destination / config_tool).find("ESPOS_FAT_STORAGE_AUTOSTART v1") == std::string::npos) ||
                       (detail::flash_storage(options) && !options.fat_content_directory.empty() &&
                        read_file(destination / config_tool).find("ESPOS_FAT_CONTENT_IMAGE v1") == std::string::npos))) {
            throw std::runtime_error("The customized tools/python/espos_config.py must support the selected libraries, trace and FAT storage/startup/image settings before regeneration. Merge the updated configuration tool into your custom script; no project files were changed.");
        }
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
    // A disabled PlatformIO export has no active platformio.ini or generated
    // board/helper files. Existing copies are moved to the same settings backup.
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
    // Preserve custom ignore rules while adding the two new PlatformIO rules.
    if (options.platformio && fs::is_regular_file(destination / ".gitignore")) {
        project_path(destination, ".gitignore");
        const auto original = read_file(destination / ".gitignore");
        auto updated = original;
        for (const auto* rule : {".pio/", "sdkconfig.espos", "sdkconfig.espos.old"})
            if (updated.find(rule) == std::string::npos) updated += "\n" + std::string(rule) + "\n";
        if (updated != original) {
            write_file(prepared / ".gitignore", updated);
            Change change;
            change.relative = ".gitignore";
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
        "build", ".pio/build", "sdkconfig", "sdkconfig.old", "sdkconfig.espos", "sdkconfig.espos.old",
        "dependencies.lock", "managed_components"};
    std::vector<fs::path> build_paths;
    for (const auto& relative : old_build_paths) {
        project_path(destination, relative);
        if (fs::exists(destination / relative)) build_paths.push_back(relative);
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
    try {
        cancelled(cancel);
        update("Backing up previous build state");
        for (const auto& relative : build_paths) {
            cancelled(cancel);
            project_path(destination, relative);
            const auto target_path = backup / "build-state" / relative;
            make_directories(target_path.parent_path());
            publish(destination / relative, target_path, cancel);
            moved_builds.push_back(relative);
            ++current.files_done;
            update("Backing up " + text(relative));
        }
        for (auto& change : changes) {
            cancelled(cancel);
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

#include "ProjectBuild.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace espos::creator {
namespace {
#ifdef _WIN32
constexpr char path_separator = ';';
constexpr const char* program_suffix = ".exe";
#else
constexpr char path_separator = ':';
constexpr const char* program_suffix = "";
#endif

std::string environment(const char* name)
{
#ifdef _WIN32
    const auto key = fs::path(name).wstring();
    const auto size = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    GetEnvironmentVariableW(key.c_str(), value.data(), size);
    value.resize(size - 1);
    return fs::path(value).u8string();
#else
    const auto value = std::getenv(name);
    return value ? value : "";
#endif
}

fs::path home()
{
#ifdef _WIN32
    return fs::u8path(environment("USERPROFILE"));
#else
    return fs::u8path(environment("HOME"));
#endif
}

bool file(const fs::path& path)
{
    std::error_code ignored;
    return !path.empty() && fs::is_regular_file(path, ignored);
}

std::string read(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot read " + path.u8string());
    std::string result{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) throw std::runtime_error("Cannot read " + path.u8string());
    return result;
}

struct Json {
    enum Type { Null, String, Boolean, Number, Object, Array } type = Null;
    std::string value;
    std::map<std::string, Json> fields;
    std::vector<Json> items;
    const Json& at(const std::string& name) const {
        static const Json empty;
        const auto found = fields.find(name);
        return found == fields.end() ? empty : found->second;
    }
};

class JsonReader {
    const std::string& source_;
    size_t offset_ = 0;
    void space() { while (offset_ < source_.size() && std::isspace(static_cast<unsigned char>(source_[offset_]))) ++offset_; }
    char take() { if (offset_ >= source_.size()) throw std::runtime_error("Incomplete JSON"); return source_[offset_++]; }
    bool consume(char value) { space(); if (offset_ < source_.size() && source_[offset_] == value) { ++offset_; return true; } return false; }
    unsigned hex4() {
        unsigned value = 0;
        for (int i = 0; i < 4; ++i) {
            const auto c = take();
            value <<= 4;
            if (c >= '0' && c <= '9') value += c - '0';
            else if (c >= 'a' && c <= 'f') value += c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') value += c - 'A' + 10;
            else throw std::runtime_error("Invalid JSON Unicode escape");
        }
        return value;
    }
    static void utf8(std::string& output, unsigned value) {
        if (value <= 0x7f) output += static_cast<char>(value);
        else if (value <= 0x7ff) { output += static_cast<char>(0xc0 | (value >> 6)); output += static_cast<char>(0x80 | (value & 63)); }
        else if (value <= 0xffff) { output += static_cast<char>(0xe0 | (value >> 12)); output += static_cast<char>(0x80 | ((value >> 6) & 63)); output += static_cast<char>(0x80 | (value & 63)); }
        else { output += static_cast<char>(0xf0 | (value >> 18)); output += static_cast<char>(0x80 | ((value >> 12) & 63)); output += static_cast<char>(0x80 | ((value >> 6) & 63)); output += static_cast<char>(0x80 | (value & 63)); }
    }
    std::string string() {
        if (take() != '"') throw std::runtime_error("Invalid JSON string");
        std::string result;
        for (;;) {
            const unsigned char c = static_cast<unsigned char>(take());
            if (c == '"') return result;
            if (c < 32) throw std::runtime_error("Invalid JSON control character");
            if (c != '\\') { result += static_cast<char>(c); continue; }
            switch (take()) {
            case '"': result += '"'; break;
            case '\\': result += '\\'; break;
            case '/': result += '/'; break;
            case 'b': result += '\b'; break;
            case 'f': result += '\f'; break;
            case 'n': result += '\n'; break;
            case 'r': result += '\r'; break;
            case 't': result += '\t'; break;
            case 'u': {
                unsigned code = hex4();
                if (code >= 0xd800 && code <= 0xdbff) {
                    if (take() != '\\' || take() != 'u') throw std::runtime_error("Invalid JSON surrogate");
                    const auto low = hex4();
                    if (low < 0xdc00 || low > 0xdfff) throw std::runtime_error("Invalid JSON surrogate");
                    code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
                } else if (code >= 0xdc00 && code <= 0xdfff) throw std::runtime_error("Invalid JSON surrogate");
                utf8(result, code);
                break;
            }
            default: throw std::runtime_error("Invalid JSON escape");
            }
        }
    }
    Json value(unsigned depth = 0) {
        if (depth > 64) throw std::runtime_error("JSON nesting is too deep");
        space();
        if (offset_ >= source_.size()) throw std::runtime_error("Missing JSON value");
        Json result;
        if (source_[offset_] == '"') { result.type = Json::String; result.value = string(); return result; }
        if (consume('{')) {
            result.type = Json::Object;
            if (consume('}')) return result;
            do {
                space();
                const auto key = string();
                if (!consume(':')) throw std::runtime_error("Missing JSON colon");
                if (!result.fields.emplace(key, value(depth + 1)).second) throw std::runtime_error("Duplicate JSON field");
                if (consume('}')) return result;
            } while (consume(','));
            throw std::runtime_error("Invalid JSON object");
        }
        if (consume('[')) {
            result.type = Json::Array;
            if (consume(']')) return result;
            do { result.items.push_back(value(depth + 1)); if (consume(']')) return result; } while (consume(','));
            throw std::runtime_error("Invalid JSON array");
        }
        for (const auto token : {"true", "false", "null"}) {
            if (source_.compare(offset_, std::char_traits<char>::length(token), token) == 0) {
                offset_ += std::char_traits<char>::length(token);
                result.type = token[0] == 'n' ? Json::Null : Json::Boolean;
                result.value = token;
                return result;
            }
        }
        const auto begin = offset_;
        while (offset_ < source_.size() && std::string("-+0123456789.eE").find(source_[offset_]) != std::string::npos) ++offset_;
        if (begin == offset_) throw std::runtime_error("Invalid JSON value");
        result.type = Json::Number;
        result.value = source_.substr(begin, offset_ - begin);
        static const std::regex number("-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?");
        if (!std::regex_match(result.value, number)) throw std::runtime_error("Invalid JSON number");
        return result;
    }
public:
    explicit JsonReader(const std::string& source) : source_(source) {}
    Json parse() { auto result = value(); space(); if (offset_ != source_.size()) throw std::runtime_error("Unexpected JSON content"); return result; }
};

Json json_file(const fs::path& path)
{
    const auto source = read(path);
    return JsonReader(source).parse();
}

std::vector<fs::path> directories(const fs::path& root)
{
    std::vector<fs::path> values;
    std::error_code error;
    for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error))
        if (it->is_directory(error)) values.push_back(it->path());
    std::sort(values.rbegin(), values.rend());
    return values;
}

fs::path executable(fs::path candidate)
{
    if (candidate.empty()) return {};
    if (file(candidate)) return fs::absolute(candidate);
#ifdef _WIN32
    if (!candidate.has_extension() && file(fs::path(candidate.wstring() + L".exe"))) return fs::absolute(fs::path(candidate.wstring() + L".exe"));
#endif
    if (candidate.has_parent_path()) return {};
    const auto paths = environment("PATH");
    size_t start = 0;
    for (;;) {
        const auto finish = paths.find(path_separator, start);
        auto entry = paths.substr(start, finish == std::string::npos ? finish : finish - start);
        if (entry.size() > 1 && entry.front() == '"' && entry.back() == '"') entry = entry.substr(1, entry.size() - 2);
        if (!entry.empty()) {
            auto path = fs::u8path(entry) / candidate;
            if (file(path)) return fs::absolute(path);
#ifdef _WIN32
            if (!path.has_extension() && file(fs::path(path.wstring() + L".exe"))) return fs::absolute(fs::path(path.wstring() + L".exe"));
#endif
        }
        if (finish == std::string::npos) return {};
        start = finish + 1;
    }
}

fs::path python_at(const fs::path& directory)
{
    if (directory.empty()) return {};
    for (const auto* relative : {"Scripts/python.exe", "bin/python", "bin/python3"}) if (file(directory / relative)) return directory / relative;
    return {};
}

bool idf_61(const fs::path& path)
{
    if (path.empty()) return false;
    if (!file(path / "tools/cmake/project.cmake") || !file(path / "tools/idf.py")) return false;
    try {
        const auto version = read(path / "tools/cmake/version.cmake");
        return std::regex_search(version, std::regex(R"(set\(IDF_VERSION_MAJOR\s+6\))"))
            && std::regex_search(version, std::regex(R"(set\(IDF_VERSION_MINOR\s+1\))"));
    } catch (...) { return false; }
}

std::vector<fs::path> tool_roots(const BuildTools& tools)
{
    std::vector<fs::path> roots;
    const auto add = [&](const fs::path& path) {
        std::error_code error;
        if (!path.empty() && fs::is_directory(path / "tools", error) && std::find(roots.begin(), roots.end(), path) == roots.end()) roots.push_back(path);
    };
    add(fs::u8path(environment("IDF_TOOLS_PATH")));
    if (!tools.idf_python.empty()) for (auto parent = tools.idf_python.parent_path(); !parent.empty() && parent != parent.parent_path(); parent = parent.parent_path()) add(parent);
    add(home() / ".espressif");
#ifdef _WIN32
    add("C:/Espressif");
#endif
    return roots;
}

struct ToolEnvironment {
    std::vector<fs::path> paths;
    std::map<std::string, std::string> variables;
    fs::path root;
};

ToolEnvironment installed_tools(const BuildTools& tools)
{
    ToolEnvironment result;
    if (!file(tools.idf_path / "tools/tools.json")) return result;
    const auto description = json_file(tools.idf_path / "tools/tools.json");
    const auto roots = tool_roots(tools);
    for (const auto& tool : description.at("tools").items) {
        const auto name = tool.at("name").value;
        if (name != "xtensa-esp-elf" && name != "riscv32-esp-elf" && name != "ninja" && name != "cmake" && name != "esp-rom-elfs") continue;
        std::vector<Json> versions = tool.at("versions").items;
        std::stable_sort(versions.begin(), versions.end(), [](const Json& a, const Json& b) { return a.at("status").value == "recommended" && b.at("status").value != "recommended"; });
        fs::path selected;
        for (const auto& version : versions) {
            for (const auto& root : roots) {
                auto candidate = root / "tools" / fs::u8path(name) / fs::u8path(version.at("name").value);
                std::error_code error;
                if (fs::is_directory(candidate, error)) { selected = candidate; if (result.root.empty()) result.root = root; break; }
            }
            if (!selected.empty()) break;
        }
        if (selected.empty()) continue;
        for (const auto& parts : tool.at("export_paths").items) {
            auto path = selected;
            for (const auto& part : parts.items) path /= fs::u8path(part.value);
            if (fs::is_directory(path)) result.paths.push_back(path);
        }
        for (const auto& [key, value] : tool.at("export_vars").fields) {
            auto text = value.value;
            const std::string marker = "${TOOL_PATH}";
            size_t offset = 0;
            while ((offset = text.find(marker, offset)) != std::string::npos) {
                const auto replacement = selected.generic_u8string();
                text.replace(offset, marker.size(), replacement);
                offset += replacement.size();
            }
            result.variables[key] = text;
        }
    }
    return result;
}

std::string target(const Options& options) { return target_info(options.board).id; }

std::map<std::string, std::string> native_environment(const BuildRequest& request)
{
    auto installed = installed_tools(request.tools);
    auto values = installed.variables;
    std::vector<fs::path> paths{request.tools.idf_python.parent_path(), request.tools.cmake_executable.parent_path()};
    paths.insert(paths.end(), installed.paths.begin(), installed.paths.end());
    std::string path;
    std::set<fs::path> seen;
    for (const auto& item : paths) if (!item.empty() && seen.insert(item).second) {
        if (!path.empty()) path += path_separator;
        path += item.u8string();
    }
    if (!path.empty()) path += path_separator;
    values["PATH"] = path + environment("PATH");
    values["IDF_PATH"] = request.tools.idf_path.u8string();
    values["IDF_TARGET"] = target(request.options);
    if (!installed.root.empty()) values["IDF_TOOLS_PATH"] = installed.root.u8string();
    auto python_root = request.tools.idf_python.parent_path();
    if (python_root.filename() == "Scripts" || python_root.filename() == "bin") python_root = python_root.parent_path();
    values["IDF_PYTHON_ENV_PATH"] = python_root.u8string();
    values["PYTHONUTF8"] = "1";
    values["IDF_PYTHON_CHECK_CONSTRAINTS"] = "1";
    if (request.options.lvgl) values["IDF_COMPONENT_MANAGER"] = "1";
    return values;
}

bool available_in(const std::string& name, const ToolEnvironment& tools)
{
    for (const auto& directory : tools.paths) if (file(directory / (name + program_suffix))) return true;
    return !executable(name).empty();
}

std::string project_error(const BuildRequest& request)
{
    if (const auto problem = validate_fat_configuration(request.options); !problem.empty()) return problem;
    const auto& processor = target_info(request.options.board);
    if (request.options.wifi && !processor.wifi)
        return std::string(processor.label) + " has no Wi-Fi radio. Clear Include Wi-Fi and regenerate the project.";
    if (request.options.platformio && (!processor.platformio_board || !*processor.platformio_board))
        return std::string("The pinned PlatformIO platform has no board definition for ") + processor.label + ". Use the native ESP-IDF build.";
    const auto root = request.project_directory;
    if (root.empty() || !fs::is_directory(root)) return "Generate a project before building or uploading.";
    if (!file(root / "project.json") || !file(root / "CMakePresets.json") || !file(root / "CMakeLists.txt"))
        return "Select a project created by ESPOS Project Creator (project.json and CMake presets are required).";
    const auto metadata = json_file(root / "project.json");
    if (metadata.type != Json::Object || metadata.at("format").type != Json::Number || metadata.at("format").value != "1") return "The generated project metadata has an unsupported format.";
    const auto same_text = [&](const char* key, const std::string& value) { const auto& item = metadata.at(key); return item.type == Json::String && item.value == value; };
    const auto same_bool = [&](const char* key, bool value) { const auto& item = metadata.at(key); return item.type == Json::Boolean && (item.value == "true") == value; };
    const auto same_optional_bool = [&](const char* key, bool value, bool legacy_default = false) {
        const auto found = metadata.fields.find(key);
        return found == metadata.fields.end() ? value == legacy_default :
            found->second.type == Json::Boolean && (found->second.value == "true") == value;
    };
    if (!same_text("name", request.options.project_name) || !same_text("target", target(request.options))
        || !same_text("profile", request.options.profile == Profile::Minimal ? "minimal" : "full")
        || !same_bool("wifi", request.options.wifi) || !same_bool("lvgl", request.options.lvgl))
        return "The project settings have changed. Regenerate the project before building or uploading.";
    if (!same_optional_bool("task_scheduler", request.options.task_scheduler || request.options.profile == Profile::Full,
                            request.options.profile == Profile::Full)
        || !same_optional_bool("grasp", request.options.grasp || request.options.vault || request.options.amqp || request.options.coap || request.options.dds || request.options.lwm2m || request.options.websocket || request.options.lvgl, true)
        || !same_optional_bool("vault", request.options.vault)
        || !same_optional_bool("amqp", request.options.amqp)
        || !same_optional_bool("coap", request.options.coap)
        || !same_optional_bool("dds", request.options.dds)
        || !same_optional_bool("lwm2m", request.options.lwm2m)
        || !same_optional_bool("websocket", request.options.websocket)
        || !same_optional_bool("fat_filesystem", request.options.fat_filesystem)
        || !same_optional_bool("core_mqtt", request.options.core_mqtt || request.options.core_mqtt_agent)
        || !same_optional_bool("core_mqtt_agent", request.options.core_mqtt_agent)
        || !same_optional_bool("core_sntp", request.options.core_sntp)
        || !same_optional_bool("core_json", request.options.core_json)
        || !same_optional_bool("core_pkcs11", request.options.core_pkcs11))
        return "The selected library settings have changed. Regenerate the project before building or uploading.";
    if (request.options.fat_filesystem) {
        const auto backend = metadata.fields.find("fat_backend");
        const bool matching_backend = backend == metadata.fields.end() ? request.options.fat_backend == FatStorage::LibraryOnly :
            same_text("fat_backend", fat_storage_name(request.options.fat_backend));
        const auto same_number = [&](const char* key, int value) {
            return metadata.at(key).type == Json::Number && metadata.at(key).value == std::to_string(value);
        };
        bool matches = matching_backend;
        if (request.options.fat_backend != FatStorage::LibraryOnly)
            matches = matches && same_text("fat_mount_path", request.options.fat_mount_path);
        if (request.options.fat_backend == FatStorage::InternalFlash)
            matches = matches && same_text("fat_partition_label", request.options.fat_partition_label) &&
                same_number("fat_partition_size_kib", static_cast<int>(request.options.fat_partition_size_kib)) &&
                (metadata.fields.count("fat_content_directory") ? same_text("fat_content_directory", request.options.fat_content_directory.empty() ? "" :
                    fs::absolute(request.options.fat_content_directory).lexically_normal().generic_u8string()) : request.options.fat_content_directory.empty());
        if (request.options.fat_backend == FatStorage::Sdmmc) {
            matches = matches && same_number("fat_sdmmc_width", request.options.fat_sdmmc_width) &&
                same_number("fat_sdmmc_slot", request.options.fat_sdmmc_slot) &&
                same_number("fat_sdmmc_clk", request.options.fat_sdmmc_clk) &&
                same_number("fat_sdmmc_cmd", request.options.fat_sdmmc_cmd) && same_number("fat_sdmmc_d0", request.options.fat_sdmmc_d0);
            if (request.options.fat_sdmmc_width == 4)
                matches = matches && same_number("fat_sdmmc_d1", request.options.fat_sdmmc_d1) &&
                    same_number("fat_sdmmc_d2", request.options.fat_sdmmc_d2) && same_number("fat_sdmmc_d3", request.options.fat_sdmmc_d3);
        }
        if (request.options.fat_backend == FatStorage::Sdspi)
            matches = matches && same_number("fat_sdspi_host", request.options.fat_sdspi_host) &&
                same_number("fat_sdspi_clk", request.options.fat_sdspi_clk) && same_number("fat_sdspi_mosi", request.options.fat_sdspi_mosi) &&
                same_number("fat_sdspi_miso", request.options.fat_sdspi_miso) && same_number("fat_sdspi_cs", request.options.fat_sdspi_cs);
        if (!matches) return "The FAT storage settings have changed. Regenerate the project before building or uploading.";
    }
    if (!same_optional_bool("trace_enabled", request.options.trace_enabled)
        || !same_optional_bool("trace_stream", request.options.trace_enabled && request.options.trace_stream)
        || (request.options.trace_enabled &&
            (metadata.at("trace_buffer_events").type != Json::Number ||
             metadata.at("trace_buffer_events").value != std::to_string(request.options.trace_buffer_events))))
        return "The trace settings have changed. Regenerate the project before building or uploading.";
    if (request.options.platformio && (metadata.at("platformio").type != Json::Boolean || metadata.at("platformio").value != "true" || !file(root / "platformio.ini")))
        return "Regenerate with Create PlatformIO project selected, or use the native build.";
    if (request.options.platformio && fs::absolute(root).u8string().find_first_of(" \t\r\n") != std::string::npos)
        return "PlatformIO requires a project path without spaces.";
    const auto presets = json_file(root / "CMakePresets.json");
    bool matched = false;
    for (const auto& preset : presets.at("configurePresets").items) {
        if (preset.at("name").value == "espos") {
            matched = preset.at("cacheVariables").at("IDF_TARGET").value == target(request.options);
            break;
        }
    }
    if (!matched) return "The project's espos CMake preset has a different or missing target.";
    return {};
}
}

BuildTools discover_build_tools(const fs::path& tool_root_or_executable, const BuildTools& configured)
{
    BuildTools result = configured;
    if (result.platformio_executable.empty()) {
        std::vector<fs::path> starts;
        if (!tool_root_or_executable.empty()) starts.push_back(fs::is_directory(tool_root_or_executable) ? tool_root_or_executable : tool_root_or_executable.parent_path());
        starts.push_back(fs::current_path());
        for (auto start : starts) {
            for (int level = 0; level != 9 && !start.empty(); ++level, start = start.parent_path()) {
                for (const auto* relative : {".cache/platformio-creator-venv/Scripts/pio.exe", ".cache/platformio-creator-venv/bin/pio"}) {
                    if (file(start / relative)) { result.platformio_executable = start / relative; break; }
                }
                if (!result.platformio_executable.empty() || start == start.parent_path()) break;
            }
            if (!result.platformio_executable.empty()) break;
        }
        if (result.platformio_executable.empty()) result.platformio_executable = executable("pio");
        if (result.platformio_executable.empty()) result.platformio_executable = executable("platformio");
        if (result.platformio_executable.empty()) {
            auto core = fs::u8path(environment("PLATFORMIO_CORE_DIR"));
            if (core.empty()) core = home() / ".platformio";
            for (const auto* relative : {"penv/Scripts/platformio.exe", "penv/bin/platformio"})
                if (file(core / relative)) { result.platformio_executable = core / relative; break; }
        }
    } else if (const auto found = executable(result.platformio_executable); !found.empty()) result.platformio_executable = found;
    if (result.idf_path.empty()) {
        const auto selected = fs::u8path(environment("IDF_PATH"));
        if (idf_61(selected)) result.idf_path = selected;
        std::vector<fs::path> candidates{home() / "esp/esp-idf", home() / "esp/esp-idf-v6.1"};
        for (const auto& parent : {home() / ".espressif/frameworks", home() / "esp"}) {
            for (const auto& child : directories(parent)) { candidates.push_back(child); candidates.push_back(child / "esp-idf"); }
        }
#ifdef _WIN32
        for (const auto& child : directories("C:/esp")) candidates.push_back(child / "esp-idf");
        for (const auto& child : directories("C:/Espressif/frameworks")) candidates.push_back(child);
#endif
        for (const auto& candidate : candidates) if (result.idf_path.empty() && idf_61(candidate)) result.idf_path = candidate;
    }
    if (result.idf_python.empty()) {
        result.idf_python = python_at(fs::u8path(environment("IDF_PYTHON_ENV_PATH")));
        for (const auto& root : tool_roots(result)) {
            if (!result.idf_python.empty()) break;
            result.idf_python = python_at(root / "tools/python/v6.1/venv");
            if (!result.idf_python.empty()) break;
            for (const auto& candidate : directories(root / "python_env"))
                if (candidate.filename().u8string().rfind("idf6.1", 0) == 0 && !(result.idf_python = python_at(candidate)).empty()) break;
        }
    } else if (const auto found = executable(result.idf_python); !found.empty()) result.idf_python = found;
    if (result.cmake_executable.empty()) {
        result.cmake_executable = executable("cmake");
        if (result.cmake_executable.empty() && idf_61(result.idf_path)) {
            for (const auto& directory : installed_tools(result).paths) {
                const auto candidate = directory / (std::string("cmake") + program_suffix);
                if (file(candidate)) { result.cmake_executable = candidate; break; }
            }
        }
    } else if (const auto found = executable(result.cmake_executable); !found.empty()) result.cmake_executable = found;
    return result;
}

std::string validate_project_settings(const BuildRequest& request)
{
    try { return project_error(request); }
    catch (const std::exception& error) { return std::string("Cannot read project settings: ") + error.what(); }
}

std::string validate_build(const BuildRequest& request)
{
    try {
        if (const auto error = project_error(request); !error.empty()) return error;
        if (request.upload && request.serial_port.empty()) return "Select a serial port before uploading.";
        if (request.serial_port.find_first_of("\r\n") != std::string::npos) return "Select a valid serial port.";
        if (request.options.platformio) {
            if (executable(request.tools.platformio_executable).empty()) return "Select a PlatformIO Core 6.2+ executable in Build tools.";
        } else {
            if (!idf_61(request.tools.idf_path)) return "Select an ESP-IDF 6.1 installation in Build tools.";
            if (executable(request.tools.idf_python).empty()) return "Select the ESP-IDF Python executable in Build tools.";
            if (executable(request.tools.cmake_executable).empty()) return "Select a CMake executable in Build tools.";
            const auto tools = installed_tools(request.tools);
            const auto compiler = target_info(request.options.board).compiler;
            if (!available_in(compiler, tools)) return std::string("The ESP-IDF target compiler is missing: ") + compiler + ". Install the selected target's ESP-IDF tools.";
            if (!available_in("ninja", tools)) return "Ninja is missing from the ESP-IDF tools and PATH.";
        }
        return {};
    } catch (const std::exception& error) { return std::string("Cannot build this project: ") + error.what(); }
}

std::vector<Command> plan_build(const BuildRequest& request)
{
    if (const auto error = validate_build(request); !error.empty()) throw std::invalid_argument(error);
    const auto directory = fs::absolute(request.project_directory);
    if (request.options.platformio) {
        Command command;
        command.executable = executable(request.tools.platformio_executable);
        command.working_directory = directory;
        command.arguments = {"run", "-e", "espos", "--jobs", "4"};
        if (request.upload) command.arguments.insert(command.arguments.end(), {"--target", "upload", "--upload-port", request.serial_port});
        command.environment["PYTHONUTF8"] = "1";
        const auto isolated_cache = command.executable.parent_path().parent_path().parent_path();
        if (isolated_cache.filename() == ".cache" && fs::is_directory(isolated_cache / "platformio-creator-platforms"))
            command.environment["PLATFORMIO_PLATFORMS_DIR"] = (isolated_cache / "platformio-creator-platforms").u8string();
        return {command};
    }
    auto resolved = request;
    resolved.tools.idf_path = fs::absolute(request.tools.idf_path);
    resolved.tools.idf_python = executable(request.tools.idf_python);
    resolved.tools.cmake_executable = executable(request.tools.cmake_executable);
    const auto environment = native_environment(resolved);
    Command configure;
    configure.executable = executable(request.tools.cmake_executable);
    configure.working_directory = directory;
    configure.arguments = {"--preset", "espos", "-DPYTHON=" + resolved.tools.idf_python.generic_u8string()};
    configure.environment = environment;
    Command build = configure;
    build.arguments = {"--build", "--preset", "espos", "--parallel", "4"};
    Command prepare = configure;
    prepare.executable = executable(request.tools.idf_python);
    prepare.arguments = {"-c", R"PY(import importlib.util, os, subprocess, sys
from pathlib import Path
if importlib.util.find_spec("yaml") is None:
    print("Preparing ESPOS configuration dependency PyYAML 6.0.3...", flush=True)
    if importlib.util.find_spec("pip") is None:
        subprocess.check_call([sys.executable, "-m", "ensurepip", "--upgrade"])
    subprocess.check_call([sys.executable, "-m", "pip", "install", "--no-input", "--disable-pip-version-check", "PyYAML==6.0.3"])
import yaml
idf_path = Path(os.environ["IDF_PATH"])
tools_path = Path(os.environ.get("IDF_TOOLS_PATH") or (Path.home() / ".espressif"))
constraints = tools_path / "espidf.constraints.v6.1.txt"
if not constraints.is_file():
    print("Preparing the missing ESP-IDF 6.1 dependency constraints...", flush=True)
    sys.path.insert(0, str(idf_path / "tools"))
    import idf_tools
    idf_tools.g.idf_path = str(idf_path)
    idf_tools.g.idf_tools_path = str(tools_path)
    idf_tools.g.tools_json = str(idf_path / "tools/tools.json")
    idf_tools.g.non_interactive = True
    version = idf_tools.get_idf_version()
    if version != "6.1":
        raise RuntimeError("The selected SDK does not provide ESP-IDF 6.1 constraints")
    idf_tools.get_constraints(version, online=True)
)PY"};
    std::vector<Command> commands{prepare, configure, build};
    if (request.upload) {
        // Use the same build preset for flash as for compilation, including
        // any preset-specific binary directory. IDF's serial-tool wrapper
        // passes ESPPORT explicitly to esptool.
        Command upload = build;
        upload.arguments = {"--build", "--preset", "espos", "--target", "flash"};
        upload.environment["ESPPORT"] = request.serial_port;
        commands.push_back(std::move(upload));
    }
    return commands;
}
}

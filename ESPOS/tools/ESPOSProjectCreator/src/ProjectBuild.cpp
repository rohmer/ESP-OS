#include "ProjectBuild.h"
#include "BootScreenConfiguration.h"
#include "FatConfiguration.h"
#include "SntpConfiguration.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"
#include "LvglConfiguration.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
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

// Settings are JSONC. Strip only syntax outside strings, preserving token
// boundaries; the existing strict reader then rejects malformed values/keys.
std::string settings_json(std::string text)
{
    if (text.compare(0, 3, "\xef\xbb\xbf") == 0) text.erase(0, 3);
    bool quoted = false, escaped = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) { if (escaped) escaped = false; else if (c == '\\') escaped = true; else if (c == '"') quoted = false; continue; }
        if (c == '"') { quoted = true; continue; }
        if (c != '/' || i + 1 == text.size()) continue;
        if (text[i + 1] == '/') {
            text[i++] = ' '; text[i] = ' ';
            while (i + 1 < text.size() && text[i + 1] != '\n' && text[i + 1] != '\r') text[++i] = ' ';
        } else if (text[i + 1] == '*') {
            text[i++] = ' '; text[i] = ' '; bool closed = false;
            while (++i < text.size()) {
                if (text[i] == '*' && i + 1 < text.size() && text[i + 1] == '/') { text[i++] = ' '; text[i] = ' '; closed = true; break; }
                if (text[i] != '\n' && text[i] != '\r') text[i] = ' ';
            }
            if (!closed) throw std::runtime_error("Unterminated settings comment");
        }
    }
    quoted = escaped = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) { if (escaped) escaped = false; else if (c == '\\') escaped = true; else if (c == '"') quoted = false; continue; }
        if (c == '"') quoted = true;
        else if (c == ',') {
            auto next = i + 1;
            while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next]))) ++next;
            auto previous = i;
            while (previous && std::isspace(static_cast<unsigned char>(text[previous - 1]))) --previous;
            if (previous && text[previous - 1] != '{' && text[previous - 1] != '[' &&
                next < text.size() && (text[next] == '}' || text[next] == ']')) text[i] = ' ';
        }
    }
    return text;
}

std::string json_quote(const std::string& value)
{
    static constexpr char hex[] = "0123456789abcdef";
    std::string output = "\"";
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') { output += '\\'; output += static_cast<char>(c); }
        else if (c < 32) { output += "\\u00"; output += hex[c >> 4]; output += hex[c & 15]; }
        else output += static_cast<char>(c);
    }
    return output + '"';
}

std::string json_text(const Json& value, unsigned depth = 0)
{
    if (value.type == Json::String) return json_quote(value.value);
    if (value.type == Json::Boolean || value.type == Json::Number) return value.value;
    if (value.type == Json::Null) return "null";
    const bool object = value.type == Json::Object;
    std::string output = object ? "{" : "[";
    const std::string indent((depth + 1) * 2, ' ');
    bool first = true;
    const auto add = [&](const std::string& entry) {
        output += first ? "\n" : ",\n"; first = false; output += indent + entry;
    };
    if (object) for (const auto& entry : value.fields) add(json_quote(entry.first) + ": " + json_text(entry.second, depth + 1));
    else for (const auto& entry : value.items) add(json_text(entry, depth + 1));
    if (!first) output += '\n' + std::string(depth * 2, ' ');
    return output + (object ? '}' : ']');
}

Json json_string(std::string value) { Json result; result.type = Json::String; result.value = std::move(value); return result; }

bool redirected_settings_path(const fs::path& path)
{
    std::error_code error;
    if (fs::is_symlink(fs::symlink_status(path, error))) return true;
#ifdef _WIN32
    WIN32_FIND_DATAW data{};
    const auto handle = FindFirstFileW(path.c_str(), &data);
    if (handle != INVALID_HANDLE_VALUE) {
        FindClose(handle);
        // Cloud placeholders are allowed; symlinks/junctions redirect ownership.
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (data.dwReserved0 & 0x20000000u)) return true;
    }
#endif
    return false;
}

bool same_path(const fs::path& left, const fs::path& right)
{
    std::error_code error;
    if (fs::equivalent(left, right, error)) return true;
    auto a = fs::absolute(left).lexically_normal().generic_u8string();
    auto b = fs::absolute(right).lexically_normal().generic_u8string();
#ifdef _WIN32
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return a == b;
}

std::vector<fs::path> installation_roots();

std::string settings_sdk_spelling(const Json& settings, const BuildTools& tools, const fs::path& tool_root)
{
    std::vector<fs::path> registries{tool_root / "tools/eim_idf.json", tool_root / "eim_idf.json"};
    for (const auto& root : installation_roots()) registries.push_back(root / "tools/eim_idf.json");
    for (const auto& registry : registries) {
        if (!file(registry)) continue;
        try {
            const auto registry_json = json_file(registry);
            for (const auto& entry : registry_json.at("idfInstalled").items) {
                const auto& path = entry.at("path");
                if (path.type == Json::String && same_path(fs::u8path(path.value), tools.idf_path)) return path.value;
            }
        } catch (const std::exception&) { /* An optional installer registry is not the project setting. */ }
    }
    const auto& previous = settings.at("idf.currentSetup");
    if (previous.type == Json::String && !previous.value.empty() && same_path(fs::u8path(previous.value), tools.idf_path)) return previous.value;
    return tools.idf_path.u8string();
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

fs::path sdk_below(const fs::path& root, unsigned remaining = 4)
{
    if (root.empty()) return {};
    if (idf_61(root)) return root;
    if (!remaining) return {};
    // Espressif installers may nest version and esp-idf containers. Restrict
    // discovery to those containers rather than walking SDK source trees,
    // project directories or unrelated caches.
    static const std::regex version(R"(v?[0-9]+(\.[0-9]+)*([._-][a-z0-9]+)*)");
    for (const auto& child : directories(root)) {
        std::error_code error;
        if (fs::is_symlink(fs::symlink_status(child, error))) continue;
        auto name = child.filename().u8string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name != "frameworks" && name != "esp" && name.rfind("esp-idf", 0) != 0 &&
            name.rfind("esp_idf", 0) != 0 && !std::regex_match(name, version)) continue;
        if (auto found = sdk_below(child, remaining - 1); !found.empty()) return found;
    }
    return {};
}

std::vector<fs::path> installation_roots()
{
    std::vector<fs::path> roots{home() / ".espressif"};
#ifdef _WIN32
    const auto drives = GetLogicalDrives();
    for (unsigned index = 0; index < 26; ++index) {
        if (!(drives & (1UL << index))) continue;
        const wchar_t drive[]{static_cast<wchar_t>(L'A' + index), L':', L'\\', L'\0'};
        if (GetDriveTypeW(drive) != DRIVE_FIXED) continue;
        roots.push_back(fs::path(drive) / "Espressif");
        roots.push_back(fs::path(drive) / "esp");
    }
#endif
    return roots;
}

std::vector<fs::path> tool_roots(const BuildTools& tools)
{
    std::vector<fs::path> roots;
    const auto add = [&](const fs::path& path) {
        std::error_code error;
        if (!path.empty() && fs::is_directory(path / "tools", error) && std::find(roots.begin(), roots.end(), path) == roots.end()) roots.push_back(path);
    };
    if (!tools.idf_python.empty()) for (auto parent = tools.idf_python.parent_path(); !parent.empty() && parent != parent.parent_path(); parent = parent.parent_path()) add(parent);
    if (!tools.idf_path.empty()) for (auto parent = tools.idf_path; !parent.empty() && parent != parent.parent_path(); parent = parent.parent_path()) add(parent);
    add(fs::u8path(environment("IDF_TOOLS_PATH")));
    for (const auto& root : installation_roots()) add(root);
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

std::string environment_key(std::string value)
{
#ifdef _WIN32
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
#endif
    return value;
}

// Keep a user's extra search directories, but place the selected SDK tools
// first and expand the editor's PATH at configure time, not generation time.
std::string editor_path(const std::vector<fs::path>& selected, const Json& previous)
{
    if (previous.type != Json::Null && previous.type != Json::String)
        throw std::runtime_error("A CMake environment PATH must be a string or null");
    std::vector<std::string> entries;
    std::set<std::string> seen;
    const auto add = [&](std::string entry) {
        if (entry.empty()) return;
        auto key = environment_key(entry);
#ifdef _WIN32
        std::replace(key.begin(), key.end(), '\\', '/');
#endif
        // Both editor spellings refer to the original inherited PATH.
        if (key == environment_key("${env:PATH}")) return;
        if (seen.insert(key).second) entries.push_back(std::move(entry));
    };
    for (const auto& path : selected) if (!path.empty()) add(path.u8string());
    if (previous.type == Json::String) {
        size_t offset = 0;
        for (;;) {
            // POSIX uses ':' as its separator, including inside ${env:PATH}.
            // Variable expressions must remain a single search-path entry.
            auto next = offset;
            bool expression = false;
            for (; next < previous.value.size(); ++next) {
                if (previous.value[next] == '$' && next + 1 < previous.value.size() && previous.value[next + 1] == '{') expression = true;
                else if (previous.value[next] == '}') expression = false;
                else if (previous.value[next] == path_separator && !expression) break;
            }
            if (next == previous.value.size()) next = std::string::npos;
            add(previous.value.substr(offset, next == std::string::npos ? next : next - offset));
            if (next == std::string::npos) break;
            offset = next + 1;
        }
    }
    std::string value;
    for (const auto& entry : entries) { value += entry; value += path_separator; }
    return value + "${env:PATH}";
}

void editor_environment(Json& settings, const char* key, const std::map<std::string, std::string>& managed,
                        const std::vector<fs::path>& selected, bool all)
{
    const auto found = settings.fields.find(key);
    if (found == settings.fields.end() && !all) return;
    Json values;
    values.type = Json::Object;
    if (found != settings.fields.end()) {
        if (found->second.type != Json::Object) throw std::runtime_error(std::string(key) + " must be an object");
        values = found->second;
    }
    // On Windows, PATH/Path and other case aliases name the same variable.
    // Consolidate managed aliases so a stale phase override cannot win.
    std::map<std::string, Json> previous;
    for (auto it = values.fields.begin(); it != values.fields.end();) {
        const auto canonical = environment_key(it->first);
        if (managed.count(canonical)) {
            if (!previous.count(canonical) || it->first == canonical) previous[canonical] = it->second;
            it = values.fields.erase(it);
        } else ++it;
    }
    for (const auto& entry : managed) {
        const auto old = previous.find(entry.first);
        if (!all && old == previous.end()) continue;
        values.fields[entry.first] = json_string(entry.first == "PATH"
            ? editor_path(selected, old == previous.end() ? Json{} : old->second) : entry.second);
    }
    settings.fields[key] = std::move(values);
}

bool managed_cmake_definition(const std::string& definition)
{
    const auto end = definition.find_first_of(":=");
    const auto name = definition.substr(0, end);
    return name == "PYTHON" || name == "CMAKE_MAKE_PROGRAM";
}

Json editor_configure_args(const Json& previous, const BuildTools& tools, const fs::path& ninja)
{
    if (previous.type != Json::Null && previous.type != Json::Array)
        throw std::runtime_error("cmake.configureArgs must be an array of strings");
    for (const auto& item : previous.items) if (item.type != Json::String)
        throw std::runtime_error("cmake.configureArgs must contain only strings");
    Json args;
    args.type = Json::Array;
    for (size_t i = 0; i < previous.items.size(); ++i) {
        const auto& value = previous.items[i].value;
        if (value == "-D" && i + 1 < previous.items.size() && managed_cmake_definition(previous.items[i + 1].value)) { ++i; continue; }
        if (value.rfind("-D", 0) == 0 && managed_cmake_definition(value.substr(2))) continue;
        args.items.push_back(previous.items[i]);
    }
    args.items.push_back(json_string("-DPYTHON=" + tools.idf_python.generic_u8string()));
    args.items.push_back(json_string("-DCMAKE_MAKE_PROGRAM=" + ninja.generic_u8string()));
    return args;
}

void verify_editor_paths(const fs::path& project, const fs::path& directory, const fs::path& settings)
{
    if (redirected_settings_path(project) || redirected_settings_path(directory) || redirected_settings_path(settings))
        throw std::runtime_error("The project, .vscode directory and settings.json must not be symbolic links or junctions");
    if (!fs::is_directory(project)) throw std::runtime_error("Generate or select a project directory before configuring VS Code");
    if (fs::exists(directory) && !fs::is_directory(directory)) throw std::runtime_error(".vscode is not a directory");
    if (fs::exists(settings) && !file(settings)) throw std::runtime_error(".vscode/settings.json is not a regular file");
}

void write_editor_settings(const fs::path& project, const fs::path& settings, const std::string& original,
                           bool existed, const std::string& output)
{
    const auto directory = settings.parent_path();
    verify_editor_paths(project, directory, settings);
    if (!fs::exists(directory) && !fs::create_directory(directory)) throw std::runtime_error("Cannot create .vscode directory");
    verify_editor_paths(project, directory, settings);
    // An exclusive temporary directory avoids following an existing temporary
    // file. Replacement stays on the same filesystem and keeps the old file
    // intact if an editor holds it open or publication fails.
    static std::atomic<unsigned long long> sequence{0};
    fs::path temporary_directory;
    std::string token;
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        token = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(++sequence);
        const auto candidate = directory / (".espos-settings-tmp-" + token);
        std::error_code error;
        if (fs::create_directory(candidate, error)) { temporary_directory = candidate; break; }
        if (error && error != std::errc::file_exists) throw fs::filesystem_error("Cannot prepare VS Code settings", candidate, error);
    }
    if (temporary_directory.empty()) throw std::runtime_error("Cannot reserve a temporary VS Code settings file");
    const auto temporary_file = temporary_directory / "settings.json";
    const auto cleanup = [&] {
        std::error_code ignored;
        fs::remove(temporary_file, ignored);
        fs::remove(temporary_directory, ignored);
    };
    try {
        {
            std::ofstream stream(temporary_file, std::ios::binary | std::ios::trunc);
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            stream.write(output.data(), static_cast<std::streamsize>(output.size()));
            stream.close();
        }
        verify_editor_paths(project, directory, settings);
        if (fs::exists(settings) != existed || (existed && read(settings) != original))
            throw std::runtime_error("VS Code settings changed during generation; retry to preserve the editor's changes");
        if (existed) {
            const auto backup = directory / ("settings.json.espos-backup-" + token);
            if (!fs::copy_file(settings, backup)) throw std::runtime_error("Cannot back up existing VS Code settings");
        }
        verify_editor_paths(project, directory, settings);
        if (fs::exists(settings) != existed || (existed && read(settings) != original))
            throw std::runtime_error("VS Code settings changed during generation; retry to preserve the editor's changes");
#ifdef _WIN32
        const auto flags = MOVEFILE_WRITE_THROUGH | (existed ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!MoveFileExW(temporary_file.c_str(), settings.c_str(), flags))
            throw std::runtime_error("Cannot atomically replace VS Code settings (Windows error " + std::to_string(GetLastError()) + ")");
#else
        fs::rename(temporary_file, settings);
#endif
        cleanup();
    } catch (...) { cleanup(); throw; }
}

std::string project_error(const BuildRequest& request)
{
    if (const auto problem = validate_fat_configuration(request.options); !problem.empty()) return problem;
    if (const auto problem = validate_boot_configuration(request.options); !problem.empty()) return problem;
    if (const auto problem = validate_sntp_configuration(request.options); !problem.empty()) return problem;
    if (const auto problem = validate_network_services_configuration(request.options); !problem.empty()) return problem;
    if (const auto problem = validate_mqtt_configuration(request.options); !problem.empty()) return problem;
    if (const auto problem = validate_lvgl_configuration(request.options); !problem.empty()) return problem;
    const auto& processor = target_info(request.options.board);
    if (request.options.wifi && !processor.wifi)
        return std::string(processor.label) + " has no Wi-Fi radio. Clear Include Wi-Fi and regenerate the project.";
    const auto root = request.project_directory;
    if (root.empty() || !fs::is_directory(root)) return "Generate a project before building or uploading.";
    if (!file(root / "project.json") || !file(root / "CMakePresets.json") || !file(root / "CMakeLists.txt"))
        return "Select a project created by ESPOS Project Creator (project.json and CMake presets are required).";
    const auto metadata = json_file(root / "project.json");
    if (metadata.type != Json::Object || metadata.at("format").type != Json::Number || metadata.at("format").value != "1") return "The generated project metadata has an unsupported format.";
    if (const auto system = metadata.fields.find("build_system"); system != metadata.fields.end() &&
        (system->second.type != Json::String || system->second.value != "esp-idf"))
        return "The project uses an unsupported build system. Regenerate it for native ESP-IDF.";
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
    if (request.options.lvgl) {
        const Options defaults;
        bool matching = request.options.lvgl_board == defaults.lvgl_board && request.options.lvgl_width == defaults.lvgl_width &&
            request.options.lvgl_height == defaults.lvgl_height && request.options.lvgl_rotation == defaults.lvgl_rotation &&
            request.options.lvgl_buffer_lines == defaults.lvgl_buffer_lines && request.options.lvgl_double_buffer == defaults.lvgl_double_buffer &&
            request.options.lvgl_draw_buffers_in_psram == defaults.lvgl_draw_buffers_in_psram;
        const auto version = metadata.fields.find("lvgl_settings_version");
        if (version != metadata.fields.end()) {
            const auto same_number = [&](const char* key, unsigned value) {
                return metadata.at(key).type == Json::Number && metadata.at(key).value == std::to_string(value);
            };
            matching = version->second.type == Json::Number && version->second.value == "1" &&
                same_text("lvgl_board", request.options.lvgl_board) && same_number("lvgl_width", request.options.lvgl_width) &&
                same_number("lvgl_height", request.options.lvgl_height) && same_number("lvgl_rotation", request.options.lvgl_rotation) &&
                same_number("lvgl_buffer_lines", request.options.lvgl_buffer_lines) && same_bool("lvgl_double_buffer", request.options.lvgl_double_buffer) &&
                same_optional_bool("lvgl_draw_buffers_in_psram", request.options.lvgl_draw_buffers_in_psram);
        } else {
            for (const auto* key : {"lvgl_board", "lvgl_width", "lvgl_height", "lvgl_rotation", "lvgl_buffer_lines", "lvgl_double_buffer", "lvgl_draw_buffers_in_psram"})
                if (metadata.fields.count(key)) matching = false;
        }
        if (!matching) return "The LVGL display settings have changed. Regenerate the project before building or uploading.";
    }
    if (!same_optional_bool("task_scheduler", request.options.task_scheduler || request.options.profile == Profile::Full || request.options.sntp || request.options.mqtt_agent || request.options.mqtt_outbox || detail::services_need_time(request.options),
                            request.options.profile == Profile::Full)
        || !same_optional_bool("grasp", detail::any_service_library(request.options) || request.options.grasp || request.options.vault || request.options.amqp || request.options.coap || request.options.dds || request.options.lwm2m || request.options.websocket || request.options.esphome_api || request.options.upnp || request.options.lvgl || request.options.sntp || request.options.mqtt || request.options.mqtt_agent, true)
        || !same_optional_bool("vault", request.options.vault)
        || !same_optional_bool("amqp", request.options.amqp)
        || !same_optional_bool("coap", request.options.coap)
        || !same_optional_bool("dds", request.options.dds)
        || !same_optional_bool("lwm2m", request.options.lwm2m)
        || !same_optional_bool("websocket", request.options.websocket)
        || !same_optional_bool("esphome_api", request.options.esphome_api)
        || !same_optional_bool("mqtt", request.options.mqtt || request.options.mqtt_agent || request.options.mqtt_outbox)
        || !same_optional_bool("mqtt_agent", request.options.mqtt_agent || request.options.mqtt_outbox)
        || !same_optional_bool("ddns", request.options.ddns)
        || !same_optional_bool("upnp", request.options.upnp)
        || !same_optional_bool("fat_filesystem", request.options.fat_filesystem || request.options.mqtt_outbox)
        || !same_optional_bool("sntp", request.options.sntp || detail::mqtt_sync_required(request.options) || detail::services_need_time(request.options))
        || !same_optional_bool("core_mqtt", request.options.core_mqtt || request.options.core_mqtt_agent)
        || !same_optional_bool("core_mqtt_agent", request.options.core_mqtt_agent)
        || !same_optional_bool("core_sntp", request.options.core_sntp)
        || !same_optional_bool("core_json", request.options.core_json)
        || !same_optional_bool("core_pkcs11", request.options.core_pkcs11))
        return "The selected library settings have changed. Regenerate the project before building or uploading.";
    for (const auto& f : detail::service_libraries) if (!same_optional_bool(f.key,request.options.*f.member))
        return "The selected service libraries have changed. Regenerate the project before building or uploading.";
    if (metadata.fields.count("service_settings_version") || detail::any_service_library(request.options)) {
        Options saved = request.options;
        try {
            if (!load_service_configuration(request.project_directory,saved) || !detail::same_service_configuration(saved,request.options))
                return "The service settings have changed. Regenerate the project before building or uploading.";
            for (const bool key : {false,true}) {
                if (!(key ? request.options.http_private_key_provided : request.options.http_token_provided)) continue;
                const auto& source = key ? request.options.http_private_key_file : request.options.http_token_file;
                const auto destination = request.project_directory / (key ? detail::http_key_path : detail::http_token_path);
                if (source.empty() ? fs::exists(destination) : detail::read_service_asset(source,key,!key) != detail::read_service_asset(destination,key,!key))
                    return "The HTTP project-local credentials have changed. Regenerate the project before building or uploading.";
            }
        } catch (...) { return "The service certificate or private credential file cannot be read."; }
    }
    if (metadata.fields.count("network_services_settings_version") || request.options.ddns || request.options.upnp) {
        Options saved = request.options;
        if (!load_network_services_configuration(request.project_directory, saved) ||
            !detail::same_network_services(saved, request.options))
            return "The network service settings have changed. Regenerate the project before building or uploading.";
    }
    if (metadata.fields.count("mqtt_settings_version") || request.options.mqtt_agent) {
        Options saved = request.options;
        if (!load_mqtt_configuration(request.project_directory, saved, request.options.mqtt_password_provided && detail::managed_mqtt(request.options)) || !detail::same_mqtt_configuration(saved, request.options))
            return "The MQTT connection settings have changed. Regenerate the project before building or uploading.";
        if (request.options.mqtt_password_provided && detail::managed_mqtt(request.options)) {
            try {
                if (saved.mqtt_password != request.options.mqtt_password)
                    return "The MQTT project-local password has changed. Regenerate the project before building or uploading.";
            } catch (...) { return "The MQTT project-local password file cannot be read."; }
        }
    }
    if (request.options.sntp || detail::mqtt_sync_required(request.options) || detail::services_need_time(request.options)) {
        if (metadata.at("sntp_settings_version").type != Json::Number || metadata.at("sntp_settings_version").value != "1" ||
            !same_text("sntp_server", request.options.sntp_server) ||
            !same_bool("sntp_sync_on_startup", request.options.sntp_sync_on_startup || detail::mqtt_sync_required(request.options) || detail::services_need_time(request.options)) || !same_bool("sntp_daily_sync", request.options.sntp_daily_sync) ||
            metadata.at("sntp_timeout_ms").type != Json::Number || metadata.at("sntp_timeout_ms").value != std::to_string(request.options.sntp_timeout_ms))
            return "The SNTP settings have changed. Regenerate the project before building or uploading.";
    }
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
    Options saved_boot;
    bool saved_logo = false;
    if (metadata.fields.count("boot_screen_version")) {
        if (metadata.at("boot_screen_version").type != Json::Number || metadata.at("boot_screen_version").value != "1" ||
            metadata.at("boot_title").type != Json::String || !detail::valid_boot_title(metadata.at("boot_title").value) ||
            metadata.at("boot_logo").type != Json::String ||
            (!metadata.at("boot_logo").value.empty() && metadata.at("boot_logo").value != detail::boot_logo_asset))
            return "The generated boot screen settings are invalid. Regenerate the project.";
        saved_boot.boot_title = metadata.at("boot_title").value;
        saved_logo = !metadata.at("boot_logo").value.empty();
        for (const auto& color : detail::boot_colors) {
            const auto& value = metadata.at(color.key);
            if (value.type != Json::String || !detail::valid_boot_color(value.value)) return "The generated boot screen colors are invalid. Regenerate the project.";
            saved_boot.*color.member = value.value;
        }
    }
    bool matching_boot = saved_boot.boot_title == request.options.boot_title && saved_logo == !request.options.boot_logo.empty();
    for (const auto& color : detail::boot_colors) matching_boot = matching_boot && saved_boot.*color.member == request.options.*color.member;
    if (matching_boot && saved_logo) {
        const auto asset = root / detail::boot_logo_asset;
        matching_boot = file(asset) && fs::file_size(asset) <= 2u * 1024u * 1024u &&
            fs::file_size(asset) == fs::file_size(request.options.boot_logo);
        if (matching_boot) {
            const auto relative = fs::relative(fs::canonical(asset), fs::canonical(root));
            matching_boot = !relative.empty() && *relative.begin() != "..";
        }
        if (matching_boot) {
            const auto selected = detail::content_fingerprint(read(request.options.boot_logo));
            const auto installed = detail::content_fingerprint(read(asset));
            matching_boot = selected == installed && same_text("boot_logo_hash", std::to_string(selected));
        }
    }
    if (!matching_boot) return "The boot screen settings or logo content have changed. Regenerate the project before building or uploading.";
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
    if (!result.idf_path.empty()) {
        // A saved installer container may contain the actual SDK several
        // version directories below it. Preserve invalid explicit selections
        // when no SDK exists beneath them so validation explains the problem.
        if (auto found = sdk_below(result.idf_path); !found.empty()) result.idf_path = found;
    } else {
        std::vector<fs::path> roots{fs::u8path(environment("IDF_PATH")),
            home() / "esp", home() / ".espressif/frameworks"};
        if (!tool_root_or_executable.empty()) {
            std::error_code error;
            const auto selected = fs::is_directory(tool_root_or_executable, error)
                ? tool_root_or_executable : tool_root_or_executable.parent_path();
            roots.insert(roots.begin() + 1, {selected / "esp-idf", selected / "frameworks", selected / "esp"});
        }
        for (const auto& installation : installation_roots()) {
            roots.push_back(installation / "frameworks");
            roots.push_back(installation);
        }
        for (const auto& root : roots) {
            if (auto found = sdk_below(root); !found.empty()) { result.idf_path = found; break; }
        }
    }
    if (result.idf_python.empty()) {
        result.idf_python = python_at(fs::u8path(environment("IDF_PYTHON_ENV_PATH")));
        for (const auto& root : tool_roots(result)) {
            if (!result.idf_python.empty()) break;
            for (const auto& candidate : directories(root / "tools/python")) {
                if (!std::regex_match(candidate.filename().u8string(), std::regex(R"(v6\.1(\.[0-9]+)*)"))) continue;
                if (!(result.idf_python = python_at(candidate / "venv")).empty()) break;
            }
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
        if (!idf_61(request.tools.idf_path)) return "Select an ESP-IDF 6.1 installation in Build tools.";
        if (executable(request.tools.idf_python).empty()) return "Select the ESP-IDF Python executable in Build tools.";
        if (executable(request.tools.cmake_executable).empty()) return "Select a CMake executable in Build tools.";
        const auto tools = installed_tools(request.tools);
        const auto compiler = target_info(request.options.board).compiler;
        if (!available_in(compiler, tools)) return std::string("The ESP-IDF target compiler is missing: ") + compiler + ". Install the selected target's ESP-IDF tools.";
        if (!available_in("ninja", tools)) return "Ninja is missing from the ESP-IDF tools and PATH.";
        return {};
    } catch (const std::exception& error) { return std::string("Cannot build this project: ") + error.what(); }
}

VscodeProjectResult configure_vscode_project(const BuildRequest& request)
{
    VscodeProjectResult result;
    try {
        if (request.project_directory.empty()) throw std::runtime_error("Select a project directory before configuring VS Code");
        const auto project = fs::absolute(request.project_directory).lexically_normal();
        result.settings_file = project / ".vscode/settings.json";
        verify_editor_paths(project, result.settings_file.parent_path(), result.settings_file);
        auto resolved = request;
        resolved.tools = discover_build_tools({}, request.tools);
        if (!idf_61(resolved.tools.idf_path)) throw std::runtime_error("Select an installed ESP-IDF 6.1 SDK in Build tools");
        resolved.tools.idf_path = fs::absolute(resolved.tools.idf_path).lexically_normal();
        resolved.tools.idf_python = executable(resolved.tools.idf_python);
        resolved.tools.cmake_executable = executable(resolved.tools.cmake_executable);
        if (resolved.tools.idf_python.empty()) throw std::runtime_error("Select the ESP-IDF Python executable in Build tools");
        if (resolved.tools.cmake_executable.empty()) throw std::runtime_error("Select a CMake executable in Build tools");
        const auto installed = installed_tools(resolved.tools);
        const auto compiler = target_info(resolved.options.board).compiler;
        if (!available_in(compiler, installed)) throw std::runtime_error(std::string("Install the selected target's ESP-IDF compiler: ") + compiler);
        fs::path ninja;
        for (const auto& directory : installed.paths) {
            const auto candidate = directory / (std::string("ninja") + program_suffix);
            if (file(candidate)) { ninja = fs::absolute(candidate); break; }
        }
        if (ninja.empty()) ninja = executable("ninja");
        if (ninja.empty()) throw std::runtime_error("Install Ninja with the selected ESP-IDF tools");

        const bool existed = fs::exists(result.settings_file);
        const auto original = existed ? read(result.settings_file) : std::string{};
        Json settings;
        settings.type = Json::Object;
        if (existed) {
            const auto source = settings_json(original);
            settings = JsonReader(source).parse();
            if (settings.type != Json::Object) throw std::runtime_error("VS Code settings.json must contain an object");
        }
        auto managed = native_environment(resolved);
        managed["PATH"] = ""; // Built separately without capturing the parent process PATH.
        managed["PYTHONNOUSERSITE"] = "1";
        std::vector<fs::path> selected{resolved.tools.idf_python.parent_path(), resolved.tools.cmake_executable.parent_path()};
        selected.insert(selected.end(), installed.paths.begin(), installed.paths.end());
        editor_environment(settings, "cmake.environment", managed, selected, true);
        for (const auto* phase : {"cmake.configureEnvironment", "cmake.buildEnvironment", "cmake.testEnvironment"})
            editor_environment(settings, phase, managed, selected, false);
        // The IDF extension applies existing custom variables after the EIM
        // setup. Refresh stale SDK overrides while preserving unrelated flags.
        // Its PATH handling differs from CMake Tools, so do not introduce the
        // editor-specific ${env:PATH} expression into this optional map.
        auto idf_overrides = managed;
        idf_overrides.erase("PATH");
        idf_overrides["PYTHON"] = resolved.tools.idf_python.u8string();
        editor_environment(settings, "idf.customExtraVars", idf_overrides, selected, false);
        settings.fields["idf.currentSetup"] = json_string(settings_sdk_spelling(settings, resolved.tools, installed.root));
        settings.fields["cmake.useCMakePresets"] = json_string("always");
        settings.fields["cmake.useVsDeveloperEnvironment"] = json_string("never");
        settings.fields["cmake.cmakePath"] = json_string(resolved.tools.cmake_executable.u8string());
        settings.fields["cmake.configureArgs"] = editor_configure_args(settings.at("cmake.configureArgs"), resolved.tools, ninja);
        const auto output = json_text(settings) + '\n';
        if (existed && original == output) {
            result.configured = true;
            result.message = "VS Code is configured for the selected ESP-IDF toolchain.";
            return result;
        }
        write_editor_settings(project, result.settings_file, original, existed, output);
        result.configured = result.changed = true;
        result.message = "VS Code settings updated for the selected ESP-IDF toolchain.";
        if (existed) result.message += " Previous settings were backed up; JSONC formatting was normalized.";
    } catch (const std::exception& error) {
        result.message = std::string("VS Code setup was not updated: ") + error.what() + ". Portable project files are still available.";
    }
    return result;
}

std::vector<Command> plan_build(const BuildRequest& request)
{
    if (const auto error = validate_build(request); !error.empty()) throw std::invalid_argument(error);
    const auto directory = fs::absolute(request.project_directory);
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

# Resolve the explicit pinned checkout before CMake component discovery. Legacy
# projects without the dependency bridge keep their existing build preparation.
project_root = Path.cwd()
dependency_bridge = project_root / "tools" / "advanced_keyboard_dependency.cmake"
if dependency_bridge.is_file():
    try:
        with (project_root / "espos.yaml").open(encoding="utf-8") as stream:
            document = yaml.safe_load(stream)
    except (OSError, yaml.YAMLError) as error:
        raise SystemExit("Cannot read ESPOS configuration for AdvancedKeyboard: " + str(error))
    if not isinstance(document, dict):
        raise SystemExit("ESPOS configuration must be a mapping before preparing AdvancedKeyboard")
    espos = document.get("espos", {})
    lvgl = document.get("lvgl", {})
    if not isinstance(espos, dict) or not isinstance(lvgl, dict):
        raise SystemExit("ESPOS configuration sections espos and lvgl must be mappings")
    profile = espos.get("profile", "full")
    lvgl_enabled = lvgl.get("enabled", False)
    if profile not in ("minimal", "full"):
        raise SystemExit("espos.profile must be minimal or full")
    if type(lvgl_enabled) is not bool:
        raise SystemExit("lvgl.enabled must be true or false")
    if profile == "minimal" and lvgl_enabled:
        raise SystemExit("lvgl.enabled requires espos.profile: full")
    if profile == "full" or lvgl_enabled is True:
        setup = project_root / "tools" / "setup_advanced_keyboard.py"
        if not setup.is_file() or not (project_root / "advanced-keyboard.lock.json").is_file():
            raise SystemExit("AdvancedKeyboard dependency bootstrap is missing; regenerate the project")
        print("Preparing the pinned AdvancedKeyboard dependency...", flush=True)
        subprocess.check_call([sys.executable, str(setup), "--project-root", str(project_root), "--kind", "espos", "--init"])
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

#include "ProjectBuild.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace espos::creator;
namespace {
#ifdef _WIN32
constexpr const char* executable_suffix = ".exe";
constexpr const char* python_relative = "Scripts/python.exe";
#else
constexpr const char* executable_suffix = "";
constexpr const char* python_relative = "bin/python";
#endif

void check(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
void put(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << content; stream.close(); check(bool(stream), "Cannot write fixture " + path.u8string());
}
std::string get(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    check(bool(stream), "Cannot read fixture " + path.u8string());
    return {std::istreambuf_iterator<char>(stream), {}};
}
std::string slash_path(std::string value) {
    std::replace(value.begin(), value.end(), '\\', '/'); return value;
}
bool same_path(const std::string& value, const fs::path& path) {
    return fs::u8path(value).lexically_normal() == path.lexically_normal();
}
std::string json_quoted(const std::string& value) {
    std::ostringstream stream; stream << std::quoted(value); return stream.str();
}
class EnvironmentOverride final {
public:
    EnvironmentOverride(const char* key, const fs::path& value) {
#ifdef _WIN32
        name_ = fs::path(key).wstring();
        const auto length = GetEnvironmentVariableW(name_.c_str(), nullptr, 0);
        if (length) {
            before_.resize(length);
            GetEnvironmentVariableW(name_.c_str(), before_.data(), length);
            before_.resize(length - 1);
        }
        check(SetEnvironmentVariableW(name_.c_str(), value.c_str()) != 0, "Cannot set test environment");
#else
        name_ = key;
        if (const auto prior = std::getenv(key)) { before_ = prior; existed_ = true; }
        check(::setenv(key, value.c_str(), 1) == 0, "Cannot set test environment");
#endif
    }
    ~EnvironmentOverride() {
#ifdef _WIN32
        SetEnvironmentVariableW(name_.c_str(), before_.empty() ? nullptr : before_.c_str());
#else
        if (existed_) ::setenv(name_.c_str(), before_.c_str(), 1);
        else ::unsetenv(name_.c_str());
#endif
    }
    EnvironmentOverride(const EnvironmentOverride&) = delete;
    EnvironmentOverride& operator=(const EnvironmentOverride&) = delete;
private:
#ifdef _WIN32
    std::wstring name_, before_;
#else
    std::string name_, before_;
    bool existed_ = false;
#endif
};

struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path root = parent / (".espos-vscode-tests-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    BuildRequest request;
    fs::path installation, ninja, compiler, rom;
    unsigned queries = 0;
    Fixture() {
        check(fs::create_directory(root), "VS Code fixture must be new");
        request.project_directory = root / "application with spaces";
        request.options.project_name = "vscode-fixture";
        request.options.board = Board::GenericS3;
        select_sdk("SDK installation with spaces");
        put(request.project_directory / "CMakeLists.txt", "project(vscode_fixture)\n");
        put(request.project_directory / "project.json", R"({"format":1,"name":"vscode-fixture","target":"esp32s3","profile":"minimal","wifi":false,"lvgl":false,"build_system":"esp-idf"})");
        put(request.project_directory / "CMakePresets.json", R"({"configurePresets":[{"name":"espos","cacheVariables":{"IDF_TARGET":"esp32s3"}}]})");
    }
    ~Fixture() {
        try {
            if (fs::weakly_canonical(root).parent_path() == parent &&
                root.filename().u8string().rfind(".espos-vscode-tests-", 0) == 0) fs::remove_all(root);
        } catch (...) {}
    }
    fs::path settings() const { return request.project_directory / ".vscode/settings.json"; }
    void select_sdk(const std::string& name) {
        installation = root / name;
        request.tools.idf_path = installation / "frameworks/esp-idf-v6.1.1";
        request.tools.idf_python = installation / "tools/python/v6.1.1/venv" / python_relative;
        request.tools.cmake_executable = installation / "tools/cmake/fixture-vscode-recommended/bin" / (std::string("cmake") + executable_suffix);
        put(request.tools.idf_path / "tools/cmake/project.cmake", "# fake native SDK\n");
        put(request.tools.idf_path / "tools/cmake/version.cmake", "set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\nset(IDF_VERSION_PATCH 1)\n");
        put(request.tools.idf_path / "tools/idf.py", "# fake native SDK entry\n");
        put(request.tools.idf_python, "fake Python executable\n");
        put(request.tools.cmake_executable, "fake CMake executable\n");
        put(request.tools.idf_path / "tools/tools.json", R"({"tools":[
{"name":"xtensa-esp-elf","versions":[{"name":"fixture-vscode-old","status":"supported"},{"name":"fixture-vscode-recommended","status":"recommended"}],"export_paths":[["xtensa-esp-elf","bin"]]},
{"name":"ninja","versions":[{"name":"fixture-vscode-old","status":"supported"},{"name":"fixture-vscode-recommended","status":"recommended"}],"export_paths":[[""]]},
{"name":"cmake","versions":[{"name":"fixture-vscode-recommended","status":"recommended"}],"export_paths":[["bin"]]},
{"name":"esp-rom-elfs","versions":[{"name":"fixture-vscode-recommended","status":"recommended"}],"export_paths":[[""]],"export_vars":{"ESP_ROM_ELF_DIR":"${TOOL_PATH}/"}}
]})");
        compiler = installation / "tools/xtensa-esp-elf/fixture-vscode-recommended/xtensa-esp-elf/bin/xtensa-esp32s3-elf-gcc";
        compiler += executable_suffix;
        ninja = installation / "tools/ninja/fixture-vscode-recommended/ninja";
        ninja += executable_suffix;
        rom = installation / "tools/esp-rom-elfs/fixture-vscode-recommended";
        put(compiler, "fake selected compiler\n"); put(ninja, "fake selected Ninja\n");
        put(installation / "tools/xtensa-esp-elf/fixture-vscode-old/xtensa-esp-elf/bin" / compiler.filename(), "obsolete compiler\n");
        put(installation / "tools/ninja/fixture-vscode-old" / ninja.filename(), "obsolete Ninja\n");
        fs::create_directories(rom);
    }
    VscodeProjectResult configure() { return configure_vscode_project(request); }
    // CMake is an independent JSON consumer; do not validate the writer using
    // a second copy of its own JSONC parser. The SDK's fake CMake never runs.
    std::string query(std::initializer_list<std::string> fields, bool length = false, bool member = false) {
        const auto prefix = "json-query-" + std::to_string(++queries);
        const auto script = root / (prefix + ".cmake"), output = root / (prefix + ".txt");
        std::string expression = "file(READ [==[" + settings().generic_u8string() + "]==] content)\nstring(JSON value ";
        expression += length ? "LENGTH" : member ? "MEMBER" : "GET";
        expression += " \"${content}\"";
        for (const auto& field : fields) expression += " [==[" + field + "]==]";
        expression += ")\nfile(WRITE [==[" + output.generic_u8string() + "]==] \"${value}\")\n";
        put(script, expression);
        Command command;
        command.executable = fs::u8path(ESPOS_TEST_CMAKE_COMMAND);
        command.arguments = {"-P", script.u8string()}; command.working_directory = root;
        std::string diagnostics;
        const auto result = run_process(command, [&](const std::string& text) { diagnostics += text; });
        check(result.exit_code == 0 && !result.cancelled, "Settings are not valid JSON: " + diagnostics);
        return get(output);
    }
    std::vector<std::string> args() {
        const auto count = static_cast<unsigned>(std::stoul(query({"cmake.configureArgs"}, true)));
        std::vector<std::string> result;
        for (unsigned i = 0; i < count; ++i) result.push_back(query({"cmake.configureArgs", std::to_string(i)}));
        return result;
    }
    std::vector<std::string> keys(const std::string& field) {
        const auto count = static_cast<unsigned>(std::stoul(query({field}, true)));
        std::vector<std::string> result;
        for (unsigned i = 0; i < count; ++i) result.push_back(query({field, std::to_string(i)}, false, true));
        return result;
    }
    bool has_root_key(const std::string& name) {
        const auto count = static_cast<unsigned>(std::stoul(query({}, true)));
        for (unsigned i = 0; i < count; ++i)
            if (query({std::to_string(i)}, false, true) == name) return true;
        return false;
    }
};

void assert_configured(const VscodeProjectResult& result) {
    check(result.configured, "VS Code configuration failed: " + result.message);
}
void check_managed_arguments(Fixture& fixture) {
    const auto args = fixture.args();
    unsigned python = 0, ninja = 0;
    for (const auto& arg : args) {
        if (arg.rfind("-DPYTHON", 0) == 0) {
            ++python; check(slash_path(arg).find(fixture.request.tools.idf_python.generic_u8string()) != std::string::npos,
                            "Managed PYTHON argument does not use the selected executable");
        }
        if (arg.rfind("-DCMAKE_MAKE_PROGRAM", 0) == 0) {
            ++ninja; check(slash_path(arg).find(fixture.ninja.generic_u8string()) != std::string::npos,
                           "Managed Ninja argument does not use the SDK-recommended installation");
        }
        check(arg.find("obsolete-python") == std::string::npos && arg.find("obsolete-ninja") == std::string::npos,
              "Stale managed CMake argument survived");
    }
    check(python == 1 && ninja == 1, "Managed CMake arguments are missing or duplicated");
}

void test_selected_paths_and_recommended_tools() {
    Fixture fixture;
    const auto result = fixture.configure(); assert_configured(result);
    check(result.changed && result.settings_file == fixture.settings(), "New settings file was not reported");
    check(!fixture.has_root_key("idf.customExtraVars"), "Fresh settings introduced unnecessary extension environment overrides");
    check(same_path(fixture.query({"idf.currentSetup"}), fixture.request.tools.idf_path), "Selected IDF extension setup changed");
    check(same_path(fixture.query({"cmake.cmakePath"}), fixture.request.tools.cmake_executable), "Selected CMake executable changed");
    check(same_path(fixture.query({"cmake.environment", "IDF_PATH"}), fixture.request.tools.idf_path), "Selected IDF path changed");
    check(same_path(fixture.query({"cmake.environment", "IDF_TOOLS_PATH"}), fixture.installation), "Selected IDF tools root changed");
    check(same_path(fixture.query({"cmake.environment", "IDF_PYTHON_ENV_PATH"}), fixture.request.tools.idf_python.parent_path().parent_path()), "Selected Python environment changed");
    auto rom = fixture.query({"cmake.environment", "ESP_ROM_ELF_DIR"});
    while (!rom.empty() && (rom.back() == '/' || rom.back() == '\\')) rom.pop_back();
    check(same_path(rom, fixture.rom), "ROM ELF environment not discovered from tools.json");
    const auto path = slash_path(fixture.query({"cmake.environment", "PATH"}));
    check(path.find(fixture.request.tools.idf_python.parent_path().generic_u8string()) != std::string::npos &&
          path.find(fixture.compiler.parent_path().generic_u8string()) != std::string::npos &&
          path.find(fixture.ninja.parent_path().generic_u8string()) != std::string::npos &&
          path.find("fixture-vscode-old") == std::string::npos && path.find("${env:PATH}") != std::string::npos,
          "VS Code PATH omits selected tools, picks obsolete tools or loses the inherited PATH");
    check(fixture.query({"cmake.useVsDeveloperEnvironment"}) == "never", "MSVC developer environment was not disabled for IDF");
    check(fixture.query({"cmake.useCMakePresets"}) == "always", "Native ESPOS presets were not selected");
    check_managed_arguments(fixture);
}

void test_jsonc_preserves_user_values_and_replaces_stale_tools() {
    Fixture fixture;
    const auto old_extension_sdk = fixture.root / "existing old extension SDK";
    const auto old_extension_python = fixture.root / "existing old extension Python" / (std::string("python") + executable_suffix);
    put(old_extension_sdk / "tools/idf.py", "# existing old SDK entry point\n");
    put(old_extension_python, "existing old Python executable\n");
    std::string original = R"({
// Existing user-owned editor configuration.
"editor.fontSize": 17,
"clangd.path": "C:/user-owned clangd/bin/clangd.exe",
"clangd.arguments": ["--background-index", "--query-driver=**",],
"files.associations": {"*.sensor": "cpp",},
"cmake.environment": {"PROJECT_FLAG": "preserve me", "IDF_PATH": "obsolete SDK", "PATH": "obsolete tools",},
"cmake.configureEnvironment": {"CONFIGURE_FLAG": "keep configure", "IDF_PATH": "obsolete configure SDK", "IDF_PYTHON_ENV_PATH": "obsolete configure Python",},
"cmake.buildEnvironment": {"BUILD_FLAG": "keep build", "IDF_PATH": "obsolete build SDK",},
"cmake.configureArgs": ["-DUSER_SWITCH=ON", "-DPYTHON:FILEPATH=obsolete-python-1", "-DPYTHON=obsolete-python-2", "-D", "PYTHON:FILEPATH=obsolete-python-3", "-DCMAKE_MAKE_PROGRAM=obsolete-ninja-1", "-D", "CMAKE_MAKE_PROGRAM:FILEPATH=obsolete-ninja-2",],
})";
    original.insert(original.find('{') + 1,
        "\n\"idf.customExtraVars\": {\"IDF_PATH\":" + json_quoted(old_extension_sdk.generic_u8string()) +
        ",\"PYTHON\":" + json_quoted(old_extension_python.generic_u8string()) +
        ",\"IDF_PYTHON_ENV_PATH\":" + json_quoted(old_extension_python.parent_path().generic_u8string()) +
        ",\"CUSTOM\":\"preserve extension preference\"},\n");
#ifdef _WIN32
    const auto common = original.find("\"cmake.environment\": {") + std::string("\"cmake.environment\": {").size();
    original.insert(common, "\"idf_path\": \"obsolete alias SDK\", \"Path\": \"C:/custom-alias-bin\", ");
    const auto configure = original.find("\"cmake.configureEnvironment\": {") + std::string("\"cmake.configureEnvironment\": {").size();
    original.insert(configure, "\"iDf_PaTh\": \"obsolete phase alias SDK\", \"idf_python_env_path\": \"obsolete phase alias Python\", ");
    const auto build = original.find("\"cmake.buildEnvironment\": {") + std::string("\"cmake.buildEnvironment\": {").size();
    original.insert(build, "\"idf_path\": \"obsolete build alias SDK\", ");
#endif
    put(fixture.settings(), original);
    const auto result = fixture.configure(); assert_configured(result);
    check(result.changed, "Stale JSONC settings were not updated");
    check(fixture.query({"editor.fontSize"}) == "17" && fixture.query({"files.associations", "*.sensor"}) == "cpp", "Unrelated editor settings were lost");
    check(fixture.query({"clangd.path"}) == "C:/user-owned clangd/bin/clangd.exe" &&
          fixture.query({"clangd.arguments", "0"}) == "--background-index" &&
          fixture.query({"clangd.arguments", "1"}) == "--query-driver=**", "Unrelated clangd settings were changed");
    check(fixture.query({"cmake.environment", "PROJECT_FLAG"}) == "preserve me", "Custom CMake environment was lost");
    check(same_path(fixture.query({"idf.customExtraVars", "IDF_PATH"}), fixture.request.tools.idf_path) &&
          same_path(fixture.query({"idf.customExtraVars", "PYTHON"}), fixture.request.tools.idf_python) &&
          same_path(fixture.query({"idf.customExtraVars", "IDF_PYTHON_ENV_PATH"}), fixture.request.tools.idf_python.parent_path().parent_path()),
          "Existing extension SDK/Python overrides survived the selected toolchain update");
    check(fixture.query({"idf.customExtraVars", "CUSTOM"}) == "preserve extension preference",
          "Unrelated extension environment preference was lost");
    check(same_path(fixture.query({"cmake.environment", "IDF_PATH"}), fixture.request.tools.idf_path), "Stale SDK override survived");
    check(same_path(fixture.query({"cmake.configureEnvironment", "IDF_PATH"}), fixture.request.tools.idf_path) &&
          same_path(fixture.query({"cmake.configureEnvironment", "IDF_PYTHON_ENV_PATH"}), fixture.request.tools.idf_python.parent_path().parent_path()) &&
          fixture.query({"cmake.configureEnvironment", "CONFIGURE_FLAG"}) == "keep configure", "Configure-phase overrides survived or custom environment was lost");
    check(same_path(fixture.query({"cmake.buildEnvironment", "IDF_PATH"}), fixture.request.tools.idf_path) &&
          fixture.query({"cmake.buildEnvironment", "BUILD_FLAG"}) == "keep build", "Build-phase override survived or custom environment was lost");
    const auto args = fixture.args();
    check(std::find(args.begin(), args.end(), "-DUSER_SWITCH=ON") != args.end(), "Custom CMake argument was removed");
    check_managed_arguments(fixture);
#ifdef _WIN32
    for (const auto* field : {"cmake.environment", "cmake.configureEnvironment", "cmake.buildEnvironment"})
        for (const auto& key : fixture.keys(field)) {
            auto lower = key;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c);
            });
            if (lower == "idf_path") check(key == "IDF_PATH", "Stale case-insensitive SDK alias survived");
            if (lower == "idf_python_env_path") check(key == "IDF_PYTHON_ENV_PATH", "Stale case-insensitive Python alias survived");
            if (lower == "path") check(key == "PATH", "Case-insensitive PATH alias survived");
        }
#endif
    bool backed_up = false;
    for (const auto& item : fs::recursive_directory_iterator(fixture.request.project_directory))
        if (item.is_regular_file() && item.path() != fixture.settings() && get(item.path()) == original) backed_up = true;
    check(backed_up, "Original JSONC settings were not retained in a backup");
}

void test_selected_installation_wins_over_inherited_tools_root() {
    Fixture fixture;
    const auto inherited = fixture.root / "Stale inherited tools root";
    fs::create_directories(inherited);
    fs::copy(fixture.installation / "tools", inherited / "tools", fs::copy_options::recursive);
    // Both roots contain exactly the SDK's recommended version names, so
    // choosing the first existing environment fallback would silently mix SDKs.
    EnvironmentOverride environment("IDF_TOOLS_PATH", inherited);
    assert_configured(fixture.configure());
    check(same_path(fixture.query({"cmake.environment", "IDF_TOOLS_PATH"}), fixture.installation),
          "Inherited tools root overrode the explicitly selected installation");
    const auto path = slash_path(fixture.query({"cmake.environment", "PATH"}));
    check(path.find(fixture.compiler.parent_path().generic_u8string()) != std::string::npos &&
          path.find(fixture.ninja.parent_path().generic_u8string()) != std::string::npos &&
          path.find(inherited.generic_u8string()) == std::string::npos,
          "Compiler or Ninja came from an inherited installation instead of the selected SDK");
    auto rom = fixture.query({"cmake.environment", "ESP_ROM_ELF_DIR"});
    while (!rom.empty() && (rom.back() == '/' || rom.back() == '\\')) rom.pop_back();
    check(same_path(rom, fixture.rom), "ROM ELF path came from an inherited installation");
    check_managed_arguments(fixture);
}

void test_repeated_configuration_is_idempotent_and_sdk_changes_update_it() {
    Fixture fixture;
    put(fixture.settings(), "{\"editor.wordWrap\":\"on\",\"clangd.arguments\":[\"--background-index\"]}\n");
    assert_configured(fixture.configure());
    const auto original = get(fixture.settings());
    const auto modified = fs::last_write_time(fixture.settings());
    const auto repeated = fixture.configure(); assert_configured(repeated);
    check(!repeated.changed && get(fixture.settings()) == original && fs::last_write_time(fixture.settings()) == modified,
          "Unchanged configuration rewrote settings or changed their timestamp");
    fixture.select_sdk("A different selected SDK with spaces");
    const auto changed = fixture.configure(); assert_configured(changed);
    check(changed.changed && same_path(fixture.query({"cmake.environment", "IDF_PATH"}), fixture.request.tools.idf_path),
          "Switching the selected SDK did not update project settings");
    check(fixture.query({"editor.wordWrap"}) == "on" && fixture.query({"clangd.arguments", "0"}) == "--background-index",
          "Switching SDK lost unrelated editor settings");
    check_managed_arguments(fixture);
}

void test_existing_equivalent_extension_setup_spelling_is_retained() {
    Fixture fixture;
    auto spelling = fixture.request.tools.idf_path.generic_u8string();
#ifdef _WIN32
    // The ESP-IDF extension identifies an EIM setup by its exact registry key.
    // Keep the existing equivalent spelling on a case-insensitive filesystem.
    std::transform(spelling.begin(), spelling.end(), spelling.begin(), [](unsigned char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c);
    });
#endif
    put(fixture.settings(), "{\"idf.currentSetup\":\"" + spelling + "\",\"editor.fontSize\":19}\n");
    assert_configured(fixture.configure());
    check(fixture.query({"idf.currentSetup"}) == spelling, "Equivalent extension setup spelling was replaced");
    check(fixture.query({"editor.fontSize"}) == "19", "Equivalent setup handling lost an editor preference");
}

void test_matching_eim_registry_spelling_wins_over_old_setup() {
    Fixture fixture;
    auto registered = fixture.request.tools.idf_path.generic_u8string();
#ifdef _WIN32
    std::transform(registered.begin(), registered.end(), registered.begin(), [](unsigned char c) {
        if (c == '/') return '\\';
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c);
    });
#endif
    put(fixture.installation / "tools/eim_idf.json", "{\"idfInstalled\":[{\"path\":" + json_quoted(registered) + "}]}\n");
    put(fixture.settings(), "{\"idf.currentSetup\":" + json_quoted(fixture.request.tools.idf_path.generic_u8string()) +
        ",\"editor.fontSize\":21}\n");
    assert_configured(fixture.configure());
    check(fixture.query({"idf.currentSetup"}) == registered, "Selected EIM setup did not retain its registry's exact spelling");
    check(fixture.query({"editor.fontSize"}) == "21", "EIM selection lost an editor preference");
}

void test_malformed_or_ambiguous_settings_are_preserved() {
    for (const auto* text : {"{\"editor.fontSize\": 14,", "[]", "{\"a\":1,\"a\":2}",
                            "{\"cmake.environment\":\"custom shell expression\"}",
                            "{\"cmake.configureArgs\":\"custom command\"}"}) {
        Fixture fixture; put(fixture.settings(), text);
        const auto result = fixture.configure();
        check(!result.configured && !result.changed && !result.message.empty(), "Malformed/ambiguous settings were accepted");
        check(get(fixture.settings()) == text, "Rejected settings were modified");
    }
}

void test_invalid_sdk_does_not_create_settings() {
    Fixture fixture;
    fixture.request.tools.idf_path = fixture.root / "missing selected SDK";
    const auto result = fixture.configure();
    check(!result.configured && !result.message.empty() && !fs::exists(fixture.settings()),
          "An unavailable selected SDK produced misleading VS Code settings");
}

void test_settings_and_directory_symlinks_are_rejected() {
    for (const bool directory : {false, true}) {
        Fixture fixture;
        const auto external = fixture.root / "external-user-settings";
        put(external / "settings.json", "{\"editor.fontSize\":29}\n");
        std::error_code error;
        if (directory) fs::create_directory_symlink(external, fixture.request.project_directory / ".vscode", error);
        else {
            fs::create_directories(fixture.settings().parent_path());
            fs::create_symlink(external / "settings.json", fixture.settings(), error);
        }
        if (error) { std::cout << "Skipping unavailable " << (directory ? "directory" : "file") << " symlink fixture: " << error.message() << '\n'; continue; }
        const auto result = fixture.configure();
        check(!result.configured && !result.changed, "Settings redirect was followed");
        check(get(external / "settings.json") == "{\"editor.fontSize\":29}\n", "Redirect target was modified");
    }
}
}

int main() {
    try {
        test_selected_paths_and_recommended_tools();
        test_jsonc_preserves_user_values_and_replaces_stale_tools();
        test_selected_installation_wins_over_inherited_tools_root();
        test_repeated_configuration_is_idempotent_and_sdk_changes_update_it();
        test_existing_equivalent_extension_setup_spelling_is_retained();
        test_matching_eim_registry_spelling_wins_over_old_setup();
        test_malformed_or_ambiguous_settings_are_preserved();
        test_invalid_sdk_does_not_create_settings();
        test_settings_and_directory_symlinks_are_rejected();
        std::cout << "VS Code SDK discovery, JSONC merge, preservation and idempotence checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

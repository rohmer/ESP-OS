#include "UiDesigner.h"
#include <algorithm>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <array>
#include <chrono>
#include <cstdint>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace espos::creator {
namespace {
bool file(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}
bool inside(const fs::path& path, const fs::path& root) {
    auto current = path.begin();
    for (const auto& part : root) {
        if (current == path.end()) return false;
#ifdef _WIN32
        auto left = current->native(), right = part.native();
        const auto lower = [](wchar_t c) { return std::towlower(c); };
        std::transform(left.begin(), left.end(), left.begin(), lower);
        std::transform(right.begin(), right.end(), right.begin(), lower);
        if (left != right) return false;
#else
        if (*current != part) return false;
#endif
        ++current;
    }
    return true;
}
std::string ui_revision(const fs::path& project) {
    std::ifstream input(project / "components/GeneratedUI/espos-ui.json", std::ios::binary);
    if (!input) throw std::runtime_error("Cannot read the returned UI manifest");
    std::uint64_t hash = 14695981039346656037ull;
    std::array<char, 8192> bytes{};
    while (input.read(bytes.data(), bytes.size()) || input.gcount())
        for (std::streamsize i = 0; i < input.gcount(); ++i) { hash ^= static_cast<unsigned char>(bytes[static_cast<size_t>(i)]); hash *= 1099511628211ull; }
    if (input.bad()) throw std::runtime_error("Cannot read the returned UI manifest");
    return std::to_string(hash);
}
}

fs::path ui_designer_executable(const fs::path& source) {
    const auto runtime = source / "tools/LVGL_UI_Creator/ESPOSBundle/runtime";
#ifdef _WIN32
    return runtime / "windows-x64/UICreator.exe";
#elif defined(__APPLE__) && defined(__aarch64__)
    return runtime / "macos-arm64/UICreator";
#elif defined(__APPLE__)
    return runtime / "macos-x64/UICreator";
#elif defined(__aarch64__)
    return runtime / "linux-arm64/UICreator";
#else
    return runtime / "linux-x64/UICreator";
#endif
}

bool project_has_designed_ui(const fs::path& project) {
    const auto component = project / "components/GeneratedUI";
    return file(component / "espos-ui.json") && file(component / "ui.h") &&
        (file(component / "ui.c") || file(component / "ui.cpp")) && file(component / "CMakeLists.txt");
}

bool designed_ui_needs_regeneration(const fs::path& project) {
    if (!project_has_designed_ui(project)) return false;
    try {
        std::ifstream input(project / ".creator/ui/applied.hash");
        std::string applied;
        input >> applied;
        return !input || applied != ui_revision(project);
    } catch (...) { return true; }
}

void mark_designed_ui_applied(const fs::path& project) {
    const auto root = fs::canonical(project);
    const auto directory = root / ".creator/ui";
    if (!inside(fs::weakly_canonical(directory), root)) throw std::runtime_error("UI settings path redirects outside the project");
    fs::create_directories(directory);
    const auto destination = directory / "applied.hash";
    auto temporary = directory / ("applied-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp");
    try {
        std::ofstream output(temporary, std::ios::binary);
        output << ui_revision(root) << '\n'; output.close();
        if (!output) throw std::runtime_error("Cannot save the applied UI revision");
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot save the applied UI revision");
#else
        fs::rename(temporary, destination);
#endif
    } catch (...) { std::error_code ignored; fs::remove(temporary, ignored); throw; }
}

Command plan_ui_designer(const Options& options, const std::string& format) {
    if (format != "c" && format != "protobuf") throw std::invalid_argument("Select Compiled C or Protobuf runtime for the UI.");
    if (const auto problem = validate_regeneration(options); !problem.empty())
        throw std::invalid_argument("Generate a project before opening its UI Designer. " + problem);
    const auto executable = ui_designer_executable(options.source_root);
    if (!file(executable)) throw std::runtime_error("Build the bundled UI Designer using tools/LVGL_UI_Creator/ESPOSBundle/Build.ps1.");
    const auto project = fs::canonical(options.output_parent / options.project_name);
    const auto session = project / ".creator/ui/session";
    if (!inside(fs::weakly_canonical(session), project)) throw std::runtime_error("The UI Designer session path redirects outside the project.");
    Command command;
    command.executable = fs::absolute(executable);
    command.working_directory = command.executable.parent_path();
    command.arguments = {"--espos-project", project.u8string(), "--espos-format", format};
    const auto design = project / "components/GeneratedUI/project.json";
    if (project_has_designed_ui(project) && file(design)) {
        if (!inside(fs::canonical(design), project)) throw std::runtime_error("The UI design path redirects outside the project.");
        command.arguments.push_back(design.u8string());
    }
    command.environment["UICREATOR_SESSION_DIR"] = session.u8string();
    return command;
}
}

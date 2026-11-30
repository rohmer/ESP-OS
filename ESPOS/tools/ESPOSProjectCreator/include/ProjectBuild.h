#pragma once

#include "HostProcess.h"
#include "ProjectGenerator.h"

namespace espos::creator {
struct BuildTools {
    fs::path idf_path, idf_python, cmake_executable;
};

struct BuildRequest {
    fs::path project_directory;
    Options options;
    BuildTools tools;
    std::string serial_port;
    bool upload = false;
};

// Discovery reads the local installation and PATH; it does not start tools.
BuildTools discover_build_tools(const fs::path& tool_root_or_executable = {},
                               const BuildTools& configured = {});
// Checks saved project settings without requiring a local build toolchain.
std::string validate_project_settings(const BuildRequest& request);
// Returns a concise error for an unavailable tool or a mismatched project.
std::string validate_build(const BuildRequest& request);
struct VscodeProjectResult {
    bool configured = false;
    bool changed = false;
    fs::path settings_file;
    std::string message;
};
// Write machine-local workspace settings for the selected ESP-IDF toolchain.
// Missing tools or invalid/custom JSON return a diagnostic without changing the
// file or preventing portable project generation. Unrelated settings are kept;
// JSONC comments/trailing commas are accepted and normalized to strict JSON.
// A changed existing file is backed up before atomic replacement. This does
// not mutate the process environment or execute build/install commands.
VscodeProjectResult configure_vscode_project(const BuildRequest& request);
// Commands use explicit argv and child-only environment overrides, never shell text.
std::vector<Command> plan_build(const BuildRequest& request);
}

#pragma once

#include "ProjectGenerator.h"
#include "ProjectBuild.h"
#include "QemuRunner.h"

namespace espos::creator {
std::filesystem::path default_settings_path();
// Read-only port preference shared with the standalone trace viewer.
unsigned load_qemu_trace_port_setting(const std::filesystem::path& path);
Options load_settings(const std::filesystem::path& path, Options defaults);
struct HostPreferences {
    BuildTools tools;
    std::string serial_port;
    unsigned monitor_baud = 115200;
    std::string ui_format = "c";
    bool qemu_trace = true;
    unsigned qemu_trace_port = default_qemu_trace_port;
};
HostPreferences load_host_preferences(const std::filesystem::path& path);
void save_settings(const std::filesystem::path& path, const Options& options,
                   const HostPreferences& host = {});
}

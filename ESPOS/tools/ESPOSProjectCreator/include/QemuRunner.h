#pragma once

#include "ProjectBuild.h"

namespace espos::creator {
inline constexpr unsigned default_qemu_trace_port = 45678;
// Checks emulator target, bundled runtime and a local Python interpreter.
// Build/project validation remains with validate_build and plan_build.
std::string validate_qemu(const BuildRequest& request, const fs::path& bundle_root);
// Run after the build commands. Creates the emulated flash image, starts QEMU,
// and streams the virtual UART on stdout until the host cancels the process.
std::vector<Command> plan_qemu_build(const BuildRequest& request, const fs::path& bundle_root);
Command plan_qemu(const BuildRequest& request, const fs::path& bundle_root,
                  const fs::path& viewer_executable = {}, bool viewer_headless = false,
                  const fs::path& input_script = {}, const fs::path& screenshot = {},
                  const fs::path& trace_viewer_executable = {},
                  unsigned trace_port = default_qemu_trace_port);
}

#pragma once
#include "ProjectGenerator.h"
#include "HostProcess.h"

namespace espos::creator {
fs::path ui_designer_executable(const fs::path& firmware_source);
Command plan_ui_designer(const Options& options, const std::string& format = "c");
bool project_has_designed_ui(const fs::path& project);
bool designed_ui_needs_regeneration(const fs::path& project);
void mark_designed_ui_applied(const fs::path& project);
}

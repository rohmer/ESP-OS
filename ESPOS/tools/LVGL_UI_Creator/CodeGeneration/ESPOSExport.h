#pragma once
#include "CodeGeneratorBase.h"
#include <filesystem>

namespace ESPOSExport {
struct Result {
    std::filesystem::path componentDirectory;
    std::filesystem::path backupDirectory;
    size_t files = 0;
};

// Validates the generated project without modifying it.
std::string ValidateTarget(const std::filesystem::path& projectDirectory);
// Exports the editable snapshot and its complete C/assets into one IDF component.
// Prior exports are retained as backups; application sources stay outside it.
Result Send(nlohmann::json document, const std::filesystem::path& sourceDirectory,
            const std::filesystem::path& projectDirectory, const std::string& format = "c");
}

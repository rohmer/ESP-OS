#pragma once
#include <Serialization/Protobuf.h>
#include <filesystem>
#include <string>

// Consumer integration state lives outside the upstream UI class. Every
// upstream translation unit retains the same public API and object layout.
namespace ESPOSEditor {
void SetProject(const std::filesystem::path& project, const std::string& format);
const std::filesystem::path& Project() noexcept;
const std::string& Format() noexcept;
nlohmann::json LoadDocument(const std::filesystem::path& file);
std::filesystem::path Send(nlohmann::json document,
                           const std::filesystem::path& sourceDirectory);
}

#include "ESPOSEditor.h"
#include <ESPOSExport.h>
#include <Validation/ScreenValidation.h>
#include <stdexcept>
#include <utility>

namespace ESPOSEditor {
namespace {
std::filesystem::path projectDirectory;
std::string outputFormat = "c";

class DocumentReader final : public CodeGeneratorBase {
public:
    bool ExportProject(std::string) override { return false; }
    nlohmann::json Take() { return std::move(project); }
};
}

void SetProject(const std::filesystem::path& project, const std::string& format)
{
    if (format != "c" && format != "protobuf")
        throw std::invalid_argument("ESP-OS output must be c or protobuf");
    if (const auto error = ESPOSExport::ValidateTarget(project); !error.empty())
        throw std::runtime_error(error);
    auto canonical = std::filesystem::canonical(project);
    auto selectedFormat = format;
    projectDirectory.swap(canonical);
    outputFormat.swap(selectedFormat);
}

const std::filesystem::path& Project() noexcept { return projectDirectory; }
const std::string& Format() noexcept { return outputFormat; }

nlohmann::json LoadDocument(const std::filesystem::path& file)
{
    DocumentReader reader;
    if (!reader.LoadProject(file.u8string()))
        throw std::runtime_error(reader.GetLastError() + ": " + file.u8string());
    return reader.Take();
}

std::filesystem::path Send(nlohmann::json document,
                           const std::filesystem::path& sourceDirectory)
{
    if (projectDirectory.empty())
        throw std::runtime_error("Launch UI Creator from ESP-OS Project Creator to choose the receiving project");
    if (const auto errors = ScreenValidation::BlockingErrors(document); !errors.empty())
        throw std::runtime_error(errors);
    return ESPOSExport::Send(std::move(document), sourceDirectory,
                             projectDirectory, outputFormat).componentDirectory;
}
}

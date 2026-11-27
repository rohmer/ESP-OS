#pragma once
#include <map>
#include <string>
#include <vector>

namespace ESPOSProtobuf {
// Existing device renderer and codec sources; LVGL and keyboard come from ESPOS.
std::map<std::string,std::string> Files();
std::vector<std::string> AdditionalRequirements();
// Shared with the C exporter for projects whose preserved keyboard CMake is older.
std::string InputModeCompatibilityCmake(const std::string& relativeSource);
}

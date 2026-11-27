#pragma once
#include "../../LVSerial/Serialization/Json.h"
#include <map>
#include <string>
namespace CGeneration
{
void ValidateTarget(const std::string &target);
void NormalizePixels(lvjson::Json &record, bool canvas);
void PrepareTarget(lvjson::Json &project, const std::string &target, bool runtime = false);
void AdaptTarget(std::map<std::string, std::string> &files, const std::string &target);
} // namespace CGeneration

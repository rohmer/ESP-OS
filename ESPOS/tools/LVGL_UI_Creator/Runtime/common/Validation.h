#pragma once
#include "../../LVSerial/Serialization/Json.h"
namespace RuntimeValidation
{
void ValidateFonts(const lvjson::Json &document);
void ValidateFeatures(const lvjson::Json &document);
}

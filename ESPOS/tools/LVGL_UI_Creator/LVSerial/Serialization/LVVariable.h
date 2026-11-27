#pragma once
#include "Protobuf.h"
#include <cstddef>
#include <vector>

namespace Serialization
{
    enum class VariableType { String, Integer, Boolean, Float, DateTime };
    enum class VariableBindingDirection { TwoWay, ToWidget, FromWidget };
    struct VariableBinding
    {
        size_t screen = 0;
        int objectId = -1;
        std::string property;
        VariableBindingDirection direction = VariableBindingDirection::TwoWay;
        lvjson::Json extra = lvjson::Json::object();
    };
    struct VariableBindingProperty
    {
        std::string path, label;
        bool readable = false, writable = true;
    };
    struct VariableData
    {
        std::string name;
        VariableType type = VariableType::Integer;
        lvjson::Json defaultValue = 0;
        uint16_t history = 1;
        int objectId = -1;
        std::string property;
        lvjson::Json values = lvjson::Json::array();
        lvjson::Json extra = lvjson::Json::object();
    };
    class LVVariable
    {
    public:
        static lvjson::Json ToJSON(const VariableData& variable, bool storeValues = true);
        static VariableData FromJSON(const lvjson::Json& record);
        static Binary ToProtobuf(const VariableData& variable, bool storeValues = true);
        static VariableData FromProtobuf(const Binary& record);
        static lvjson::Json NormalizeList(const lvjson::Json& records);
        // Explicit bindings supersede the legacy oid/property/screen fields.
        // An absent list retains the old single-binding representation.
        static std::vector<VariableBinding> Bindings(const VariableData& variable);
        static lvjson::Json BindingToJSON(const VariableBinding& binding);
        static std::vector<VariableBindingProperty> BindingProperties(const lvjson::Json& widget, VariableType type);
        static void ValidateBinding(const VariableData& variable, const VariableBinding& binding, const lvjson::Json& widget);
        static std::string CodeType(const VariableData& variable);
        static std::string CodeSymbol(const VariableData& variable);
        // Checks a candidate value against an already validated definition,
        // without serializing or copying its bindings/history metadata.
        static void ValidateValue(const VariableData& variable, const lvjson::Json& value);
    };
}

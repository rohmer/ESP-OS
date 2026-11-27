#pragma once
#include "Types.h"

namespace lwm2m {
enum class ValueType : std::uint8_t { Integer, Float, Boolean, String, Opaque };
// Bytes returned by a read callback are copied immediately after the callback
// returns. Return persistent application storage, never callback-local arrays.
// Bytes passed to write/execute callbacks are borrowed until that callback returns.
struct Value {
    ValueType type{ValueType::Integer};
    std::int64_t asInteger{0};
    double asFloat{0};
    bool asBoolean{false};
    Bytes data{};
    [[nodiscard]] static constexpr Value integer(std::int64_t value) noexcept {
        Value result; result.asInteger = value; return result;
    }
    [[nodiscard]] static constexpr Value real(double value) noexcept {
        Value result; result.type = ValueType::Float; result.asFloat = value; return result;
    }
    [[nodiscard]] static constexpr Value boolean(bool value) noexcept {
        Value result; result.type = ValueType::Boolean; result.asBoolean = value; return result;
    }
    [[nodiscard]] static Value string(std::string_view value) noexcept {
        Value result; result.type = ValueType::String; result.data = bytes(value); return result;
    }
    [[nodiscard]] static constexpr Value opaque(Bytes value) noexcept {
        Value result; result.type = ValueType::Opaque; result.data = value; return result;
    }
};
using ReadHandler = Result (*)(Path path, Value& output, void* context) noexcept;
using WriteHandler = Result (*)(Path path, const Value& value, void* context) noexcept;
using ExecuteHandler = Result (*)(Path path, Bytes arguments, void* context) noexcept;
// Fixed resources at configured object/instance paths; creation and deletion are
// intentionally unsupported. Descriptors are copied by configure(); contexts
// and any application state they refer to remain borrowed.
struct Resource {
    Path path{};
    ValueType type{ValueType::Integer};
    ReadHandler read{nullptr};
    WriteHandler write{nullptr};
    ExecuteHandler execute{nullptr};
    void* context{nullptr};
};
} // namespace lwm2m

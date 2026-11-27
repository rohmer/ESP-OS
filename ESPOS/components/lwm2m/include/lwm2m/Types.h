#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace lwm2m {
using Bytes = std::span<const std::uint8_t>;
using MutableBytes = std::span<std::uint8_t>;
enum class Status : std::uint8_t {
    Ok, Timeout, InvalidArgument, Malformed, Unsupported, NoMemory,
    TransportError, NotReady, Busy, ResourceLimit, ServerError, SessionLost, MessageTooLarge,
    AuthenticationFailed
};
struct Result {
    Status status{Status::Ok};
    const char* message{"ok"};
    std::uint8_t coapCode{0};
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return status == Status::Ok; }
    [[nodiscard]] static constexpr Result success() noexcept { return {}; }
    [[nodiscard]] static constexpr Result failure(Status status, const char* message, std::uint8_t coapCode = 0) noexcept {
        return {status, message, coapCode};
    }
};
[[nodiscard]] inline Bytes bytes(std::string_view value) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}
[[nodiscard]] inline std::string_view text(Bytes value) noexcept {
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}
struct Path {
    std::uint16_t object{0xffff};
    std::uint16_t instance{0xffff};
    std::uint16_t resource{0xffff};
    [[nodiscard]] constexpr bool valid() const noexcept {
        return object != 0xffff && instance != 0xffff && resource != 0xffff;
    }
    friend constexpr bool operator==(const Path&, const Path&) noexcept = default;
};
enum class State : std::uint8_t { Unconfigured, Configured, Registering, Registered, Deregistering, Stopped, Failed, Bootstrapping };
struct MemoryUsage {
    std::size_t usedBytes{0};
    std::size_t peakBytes{0};
    std::size_t usedBlocks{0};
    std::size_t peakBlocks{0};
    std::size_t allocationFailures{0};
};
} // namespace lwm2m

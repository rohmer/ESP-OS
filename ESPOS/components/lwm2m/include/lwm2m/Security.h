#pragma once
#include "Types.h"

namespace lwm2m {
// Values are the LwM2M Security object resource 2 values.
enum class SecurityMode : std::uint8_t { PreSharedKey = 0, NoSec = 3 };
inline constexpr std::size_t MaxPskIdentityBytes = 128;
inline constexpr std::size_t MaxPskKeyBytes = 64;
inline constexpr std::size_t MinPskKeyBytes = 16;
struct SecuritySessionConfig {
    SecurityMode mode{SecurityMode::NoSec};
    Bytes identity{};
    Bytes key{};
};
using SecurityConfig = SecuritySessionConfig;
} // namespace lwm2m

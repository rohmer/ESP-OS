#pragma once
#include <cstdint>
using TickType_t = std::uint32_t;
using UBaseType_t = unsigned;
inline constexpr unsigned configTICK_RATE_HZ = 100;
inline constexpr unsigned tskIDLE_PRIORITY = 0;
inline constexpr TickType_t portMAX_DELAY = 0xffffffffu;

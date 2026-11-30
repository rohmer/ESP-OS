#pragma once
#include <cstdint>
#include <mutex>
using TickType_t = std::uint32_t;
using UBaseType_t = unsigned;
using BaseType_t = int;
using portMUX_TYPE = std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(mux) (mux)->lock()
#define portEXIT_CRITICAL(mux) (mux)->unlock()
inline constexpr unsigned configTICK_RATE_HZ = 1000;
inline constexpr TickType_t portMAX_DELAY = UINT32_MAX;
inline constexpr unsigned tskIDLE_PRIORITY = 0;
#define pdMS_TO_TICKS(ms) static_cast<TickType_t>(ms)

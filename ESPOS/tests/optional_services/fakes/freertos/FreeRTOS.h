#pragma once
#include <cstdint>
using StackType_t=std::uint32_t;
using TaskHandle_t=void*;
using TickType_t=std::uint32_t;
struct StaticTask_t {std::uint32_t native[16]{};};
inline constexpr unsigned portBYTE_ALIGNMENT=16,tskIDLE_PRIORITY=0,pdTRUE=1;
inline constexpr TickType_t portMAX_DELAY=UINT32_MAX;
#define pdMS_TO_TICKS(ms) (ms)

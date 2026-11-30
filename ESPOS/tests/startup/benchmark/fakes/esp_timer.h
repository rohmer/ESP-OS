#pragma once
#include <cstdint>
inline std::int64_t esp_timer_get_time() { static std::int64_t ticks = 0; return ++ticks; }

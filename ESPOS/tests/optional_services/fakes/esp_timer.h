#pragma once
#include "FakeSdk.h"
inline std::int64_t esp_timer_get_time(){return fixture::clockUs;}

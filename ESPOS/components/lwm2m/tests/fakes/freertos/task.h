#pragma once
#include "../../../../grasp/tests/native/freertos_fakes/freertos/task.h"
#include <thread>
inline void vTaskDelay(TickType_t) { std::this_thread::yield(); }

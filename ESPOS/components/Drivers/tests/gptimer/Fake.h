#pragma once
#include "driver/gptimer.h"
#include <array>
#include <cstddef>

namespace fake {
enum class Operation : std::size_t {
    Create, Delete, Enable, Disable, Start, Stop, Callback, Alarm, SetCount,
    GetCount, GetCaptured, Resolution, Count
};
void reset();
void fail_next(Operation, esp_err_t error = ESP_FAIL, bool after_transition = false);
std::size_t calls(Operation);
Operation recorded(std::size_t index);
std::size_t recorded_count();
const gptimer_config_t& config();
const gptimer_alarm_config_t& alarm();
bool alarm_enabled();
bool allocated();
bool fire();
}

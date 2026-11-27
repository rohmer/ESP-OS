#pragma once

#include "driver/gpio.h"

namespace espos::drivers::detail {

// Fixed-storage reservations shared by native ESP-OS digital wrappers. They
// cannot detect users which access the same pad directly through ESP-IDF.
bool reserve_gpio(gpio_num_t pin, const void* owner) noexcept;
void release_gpio(gpio_num_t pin, const void* owner) noexcept;

} // namespace espos::drivers::detail

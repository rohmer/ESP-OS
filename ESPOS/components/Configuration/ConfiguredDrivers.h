#pragma once

#include <string_view>

#include "DriverManager.h"
#include "esp_err.h"

namespace espos {
void initialize_configured_drivers();
// Initialize the configured I2C buses/sensors once per boot. A failed attempt
// remains failed; already registered devices keep their process lifetime.
// Returns the first native error rather than treating logged failures as ready.
esp_err_t initialize_configured_drivers_checked();
// Atomic status snapshot. NOT_FINISHED until initialization completes.
esp_err_t configured_drivers_status() noexcept;
bool configured_drivers_ready() noexcept;
DriverManager &driver_manager();
Driver *driver_by_id(std::string_view id);
}  // namespace espos

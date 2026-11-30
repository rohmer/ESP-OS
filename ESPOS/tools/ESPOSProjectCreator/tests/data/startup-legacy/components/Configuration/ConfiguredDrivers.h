#pragma once

#include <string_view>

#include "DriverManager.h"

namespace espos {
void initialize_configured_drivers();
DriverManager &driver_manager();
Driver *driver_by_id(std::string_view id);
}  // namespace espos

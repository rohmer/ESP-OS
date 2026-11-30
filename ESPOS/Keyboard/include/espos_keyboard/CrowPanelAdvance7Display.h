#pragma once

#include <cstdint>
#include "lvgl.h"

namespace espos::keyboard {

// Native LVGL 9 callbacks for the CrowPanel Advance 7-inch ESP32-S3 V1.3–V1.5.
// The shared startup runtime owns lv_init(), the tick callback and timer task.
void my_display_flush(lv_display_t* display, const lv_area_t* area, std::uint8_t* pixels);
void my_touchpad_read(lv_indev_t* input, lv_indev_data_t* data);

}  // namespace espos::keyboard

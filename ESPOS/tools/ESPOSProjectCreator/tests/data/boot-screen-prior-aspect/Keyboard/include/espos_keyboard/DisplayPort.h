#pragma once

#include "esp_err.h"
#include "lvgl.h"

namespace espos::keyboard {

// Called on the LVGL task with a 1024×600 display. Initialize the panel and
// register its draw buffers, flush callback, and any touch input. Handle the
// selected LVGL rotation in the panel port. On failure, release any hardware
// resources acquired during setup before returning an error.
esp_err_t configure_board_display(lv_display_t* display);

}  // namespace espos::keyboard

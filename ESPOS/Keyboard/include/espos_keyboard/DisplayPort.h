#pragma once

#include "esp_err.h"
#include "lvgl.h"

namespace espos::keyboard {

// Called on the LVGL task with the board's physical display geometry. Initialize the panel and
// register its draw buffers, flush callback, and any touch input. Handle the
// selected LVGL rotation in the panel port. Successful output setup transfers
// hardware ownership to the display; deleting the display releases it. A later
// input failure leaves that output available to render the startup error.
esp_err_t configure_board_display(lv_display_t* display);

// Early boot initializes output first; slower/optional input is attached only
// when application startup reaches the UI phase. The legacy function above
// performs both operations. Repeated input setup on one display is idempotent.
esp_err_t configure_boot_display(lv_display_t* display);
esp_err_t configure_display_input(lv_display_t* display);

}  // namespace espos::keyboard

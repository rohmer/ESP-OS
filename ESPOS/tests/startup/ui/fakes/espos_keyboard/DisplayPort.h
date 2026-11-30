#pragma once
#include "lvgl.h"
#include "esp_err.h"
namespace espos::keyboard {
esp_err_t configure_board_display(lv_display_t*);
esp_err_t configure_boot_display(lv_display_t*);
esp_err_t configure_display_input(lv_display_t*);
}

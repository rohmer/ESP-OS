#include "espos_keyboard/DisplayPort.h"

namespace espos::keyboard {

// Custom boards provide strong definitions of these existing DisplayPort
// hooks. Their output setup installs buffers and a flush callback on display;
// it must not call lv_init(), install another tick, or run another LVGL task.
// Honor ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM for both LVGL draw buffers. CPU-copy
// ports can use detail::cpu_draw_buffer_request() from
// espos_keyboard/detail/DisplayDrawBuffer.h (declare a grasp dependency).
// With PSRAM selected, fail explicitly if unavailable; do not fall back to
// internal RAM. Direct DMA ports must keep their required DMA/cache/alignment
// rules, using an internal transfer buffer if PSRAM cannot be read directly.
// Driver-owned framebuffers and rotation scratch have independent requirements.
esp_err_t __attribute__((weak)) configure_board_display(lv_display_t*)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t __attribute__((weak)) configure_boot_display(lv_display_t* display)
{
    // Preserve the original all-in-one custom-board callback contract.
    return configure_board_display(display);
}

esp_err_t __attribute__((weak)) configure_display_input(lv_display_t*)
{
    // New custom ports can defer touch until application UI startup by
    // overriding this hook separately from configure_boot_display().
    return ESP_OK;
}

}  // namespace espos::keyboard

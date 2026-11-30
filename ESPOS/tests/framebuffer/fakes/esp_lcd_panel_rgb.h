#pragma once

#include "esp_lcd_panel_ops.h"

#include <algorithm>
#include <cstdarg>

inline constexpr std::size_t ESP_RGB_LCD_PANEL_MAX_FB_NUM = 3;
inline constexpr unsigned LCD_COLOR_FMT_RGB565 = 1, LCD_COLOR_FMT_RGB888 = 2;
struct esp_lcd_rgb_panel_config_t {
    unsigned in_color_format = 0;
    struct { std::uint32_t h_res = 0, v_res = 0; } timings;
    std::size_t num_fbs = 0;
    void* user_fbs[ESP_RGB_LCD_PANEL_MAX_FB_NUM]{};
    std::size_t bounce_buffer_size_px = 0;
    std::size_t dma_burst_size = 0;
    struct { bool fb_in_psram = false, double_fb = false, no_fb = false; } flags;
};

inline esp_err_t esp_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t* config,
                                      esp_lcd_panel_handle_t* result)
{
    ++fake_framebuffer::create_calls;
    assert(config && result && config->num_fbs == 1 && config->flags.fb_in_psram);
    assert(config->user_fbs[0] && !config->user_fbs[1] && !config->user_fbs[2]);
    const auto pointer = config->user_fbs[0];
    const auto caps = fake_heap_caps_allocations.at(pointer);
    assert((caps & (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT)) ==
           (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
    assert((reinterpret_cast<std::uintptr_t>(pointer) & 63) == 0);
    const auto* bytes = static_cast<const unsigned char*>(pointer);
    assert(std::all_of(bytes, bytes + fake_heap_caps_sizes.at(pointer), [](auto byte) { return byte == 0; }));
    fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Create, pointer});
    if (fake_framebuffer::create_result != ESP_OK) return fake_framebuffer::create_result;
    for (auto& panel : fake_framebuffer::panels) {
        if (panel.active) continue;
        panel = {pointer, true};
        fake_framebuffer::sdk_references.insert(pointer);
        *result = &panel;
        return ESP_OK;
    }
    return ESP_ERR_NO_MEM;
}
inline esp_err_t esp_lcd_rgb_panel_get_frame_buffer(esp_lcd_panel_handle_t panel, std::uint32_t count, ...)
{
    assert(panel && panel->active && count == 1);
    fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Get, panel->framebuffer});
    if (fake_framebuffer::get_result != ESP_OK) return fake_framebuffer::get_result;
    va_list arguments;
    va_start(arguments, count);
    auto** output = va_arg(arguments, void**);
    va_end(arguments);
    *output = fake_framebuffer::mismatch_framebuffer ? nullptr : panel->framebuffer;
    return ESP_OK;
}

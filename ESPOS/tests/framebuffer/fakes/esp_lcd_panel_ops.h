#pragma once

#include "esp_err.h"
#include "esp_heap_caps.h"

#include <array>
#include <cassert>

struct esp_lcd_panel_t { void* framebuffer = nullptr; bool active = false; };
using esp_lcd_panel_handle_t = esp_lcd_panel_t*;

namespace fake_framebuffer {
inline std::array<esp_lcd_panel_t, 4> panels;
inline esp_err_t create_result = ESP_OK, get_result = ESP_OK, reset_result = ESP_OK,
    init_result = ESP_OK, delete_result = ESP_OK;
inline bool mismatch_framebuffer = false;
inline unsigned create_calls = 0, delete_calls = 0;

inline void reset()
{
    assert(fake_heap_caps_allocations.empty());
    assert(sdk_references.empty());
    fake_heap_caps_reset();
    fake_heap_caps_external_total = 2 * 1024 * 1024;
    fake_heap_caps_external_free = fake_heap_caps_external_total;
    events.clear(); requests.clear();
    freed_while_referenced = false; freed_unknown_pointer = false;
    create_result = get_result = reset_result = init_result = delete_result = ESP_OK;
    mismatch_framebuffer = false;
    create_calls = delete_calls = 0;
    for (auto& panel : panels) { assert(!panel.active); panel = {}; }
}
}

inline esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel)
{
    assert(panel && panel->active);
    fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Reset, panel->framebuffer});
    return fake_framebuffer::reset_result;
}
inline esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel)
{
    assert(panel && panel->active);
    fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Init, panel->framebuffer});
    return fake_framebuffer::init_result;
}
inline esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t panel)
{
    assert(panel && panel->active);
    ++fake_framebuffer::delete_calls;
    fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Delete, panel->framebuffer});
    if (fake_framebuffer::delete_result != ESP_OK) return fake_framebuffer::delete_result;
    fake_framebuffer::sdk_references.erase(panel->framebuffer);
    panel->active = false;
    return ESP_OK;
}

#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "hal/color_hal.h"

typedef struct esp_lcd_dsi_bus_t* esp_lcd_dsi_bus_handle_t;
typedef struct esp_lcd_panel_t* esp_lcd_panel_handle_t;
typedef struct { uint32_t h_size; uint32_t v_size; } esp_lcd_video_timing_t;
typedef struct {
    uint8_t virtual_channel;
    unsigned dpi_clk_src;
    float dpi_clock_freq_mhz;
    lcd_color_format_t in_color_format;
    lcd_color_format_t out_color_format;
    uint8_t num_fbs;
    unsigned video_burst_type;
    esp_lcd_video_timing_t video_timing;
    struct { uint32_t disable_lp: 1; uint32_t disable_frame_ack: 1; } flags;
} esp_lcd_dpi_panel_config_t;
typedef struct { unsigned reserved; } esp_lcd_dpi_panel_event_data_t;
typedef bool (*esp_lcd_dpi_panel_general_cb_t)(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*);
typedef struct {
    esp_lcd_dpi_panel_general_cb_t on_color_trans_done;
    esp_lcd_dpi_panel_general_cb_t on_frame_buf_complete;
    esp_lcd_dpi_panel_general_cb_t on_vsync;
} esp_lcd_dpi_panel_event_callbacks_t;
typedef unsigned mipi_dsi_pattern_type_t;
typedef struct { unsigned reserved; } esp_lcd_color_conv_yuv_config_t;
typedef struct { void* draw_bitmap_hook; } esp_lcd_panel_hooks_t;

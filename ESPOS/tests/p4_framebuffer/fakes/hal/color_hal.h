#pragma once
#include <stddef.h>
#include <stdint.h>
typedef uint32_t lcd_color_format_t;
#define LCD_COLOR_FMT_RGB565 16U
#define LCD_COLOR_FMT_RGB888 24U
#define LCD_COLOR_FMT_L8 8U
#define LCD_COLOR_FMT_RGB444 12U
#define LCD_COLOR_FMT_YUV422_YUYV 1001U
#define LCD_COLOR_FMT_YUV422_YVYU 1002U
#define LCD_COLOR_FMT_YUV422_VYUY 1003U
#define LCD_COLOR_FMT_YUV422_UYVY 1004U
#ifdef __cplusplus
extern "C" {
#endif
size_t color_hal_pixel_format_fourcc_get_bit_depth(lcd_color_format_t format);
#ifdef __cplusplus
}
#endif

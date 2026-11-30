#pragma once
// ESPOS_BOOT_SCREEN_CONFIGURATION v1
// Mirrors the generated header contract; no runtime image decoder/file input.
#include "lvgl.h"
#include <array>
#ifdef BOOT_THEME_WIDE
#define ESPOS_BOOT_TITLE "A very long controller title that must remain on one line while the live startup status progresses"
#else
#define ESPOS_BOOT_TITLE "Caf\xc3\xa9 Controller"
#endif
#define ESPOS_BOOT_BACKGROUND_COLOR 0x101923
#define ESPOS_BOOT_TITLE_COLOR 0xfefefd
#define ESPOS_BOOT_TEXT_COLOR 0xcaefff
#define ESPOS_BOOT_MUTED_COLOR 0x8197a6
#define ESPOS_BOOT_BAR_BACKGROUND_COLOR 0x314653
#define ESPOS_BOOT_BAR_COLOR 0x98d83b
#define ESPOS_BOOT_ERROR_COLOR 0xff4060
#define ESPOS_BOOT_HAS_LOGO 1
#ifdef BOOT_THEME_WIDE
inline constexpr unsigned test_logo_width=512,test_logo_height=128;
#else
inline constexpr unsigned test_logo_width=128,test_logo_height=512;
#endif
inline constexpr std::array<std::uint8_t,test_logo_width*test_logo_height*4> test_logo_pixels{0x33,0x22,0x11,0xff};
inline const lv_image_dsc_t espos_boot_logo{
 .header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.flags=0,
          .w=test_logo_width,.h=test_logo_height,.stride=test_logo_width*4},
 .data_size=test_logo_width*test_logo_height*4,
 .data=test_logo_pixels.data()
};

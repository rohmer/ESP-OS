#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include "esp_err.h"
namespace fake {
extern esp_err_t create_error,board_error;
extern bool fail_display,fail_ui,fail_boot_alloc,popup_on_init;
extern bool fail_logo_alloc;
extern esp_err_t input_error;
extern std::atomic<bool> boot_visible,boot_error,overlay_foreground,wrong_lvgl_thread;
extern std::atomic<unsigned> input_calls,refresh_calls,app_deletes,max_percent;
std::string boot_text();
struct ThemeSnapshot {
 std::string title;
 unsigned background=0,title_color=0,text_color=0,muted=0,bar_background=0,bar=0,percent_color=0;
 int width=0,height=0,title_y=0,bar_y=0,status_y=0,percent_y=0,rail_width=0,fill_width=0,title_width=0,title_height=0,title_max_lines=0;
 unsigned title_long_mode=0;
 bool has_logo=false;
 unsigned logo_scale=0,logo_width=0,logo_height=0;
 int logo_x=0,logo_y=0;
 const std::uint8_t* logo_data=nullptr;
};
ThemeSnapshot theme();
void resize(int width,int height);
extern std::atomic<unsigned> creates,inits,deinits,board_calls,ui_calls,releases,timer_calls;
void reset();
void run();
void block_board();
void unblock_board();
bool wait(const std::function<bool()>& predicate);
}

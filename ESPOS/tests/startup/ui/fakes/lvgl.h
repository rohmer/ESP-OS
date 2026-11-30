#pragma once
#include <cstdint>
#include <string>
#include <vector>
struct lv_image_header_t {unsigned magic=0,cf=0,flags=0,w=0,h=0,stride=0,reserved_2=0;};
struct lv_image_dsc_t {lv_image_header_t header;unsigned data_size=0;const std::uint8_t* data=nullptr;};
struct lv_obj_t {lv_obj_t* parent=nullptr;std::vector<lv_obj_t*> children;std::string text;int width=0,height=0,role=-1,x=0,y=0,max_lines=0;unsigned color=0,text_color=0,scale=256,long_mode=0;const lv_image_dsc_t* image=nullptr;bool deleted=false;};
struct _lv_display_t {lv_obj_t screen,top;int width=0,height=0;};
using lv_display_t = _lv_display_t;
struct lv_event_t {};
using lv_color_t=unsigned;
inline constexpr unsigned LV_EVENT_VALUE_CHANGED=1,LV_OBJ_FLAG_CLICKABLE=2,LV_OBJ_FLAG_SCROLLABLE=4;
inline constexpr unsigned LV_OPA_COVER=255,LV_ALIGN_CENTER=0,LV_TEXT_ALIGN_CENTER=0,LV_LABEL_LONG_MODE_WRAP=0,LV_LABEL_LONG_MODE_DOTS=1;
inline constexpr unsigned LV_IMAGE_HEADER_MAGIC=0x19,LV_COLOR_FORMAT_ARGB8888=0x10;
#define LV_FONT_MONTSERRAT_28 0
#define LV_FONT_DEFAULT nullptr
void lv_init();void lv_deinit();void lv_tick_set_cb(std::uint32_t (*)());
lv_display_t* lv_display_create(int,int);
lv_obj_t* lv_display_get_screen_active(lv_display_t*);
lv_obj_t* lv_display_get_layer_top(lv_display_t*);
int lv_display_get_horizontal_resolution(lv_display_t*);int lv_display_get_vertical_resolution(lv_display_t*);
std::uint32_t lv_timer_handler();void lv_refr_now(lv_display_t*);
void* lv_event_get_target(lv_event_t*);const char* lv_textarea_get_text(lv_obj_t*);
void* lv_obj_add_event_cb(lv_obj_t*,void (*)(lv_event_t*),unsigned,void*);
lv_obj_t* lv_obj_create(lv_obj_t*);lv_obj_t* lv_label_create(lv_obj_t*);
lv_obj_t* lv_image_create(lv_obj_t*);void lv_image_set_src(lv_obj_t*,const void*);
void lv_image_set_scale(lv_obj_t*,std::uint32_t);void lv_image_set_pivot(lv_obj_t*,std::int32_t,std::int32_t);
void lv_obj_delete(lv_obj_t*);void lv_obj_remove_style_all(lv_obj_t*);
void lv_obj_set_size(lv_obj_t*,int,int);void lv_obj_set_width(lv_obj_t*,int);void lv_obj_set_height(lv_obj_t*,int);
void lv_obj_set_pos(lv_obj_t*,int,int);void lv_obj_align(lv_obj_t*,unsigned,int,int);
void lv_obj_add_flag(lv_obj_t*,unsigned);void lv_obj_clear_flag(lv_obj_t*,unsigned);
void lv_obj_set_style_bg_color(lv_obj_t*,lv_color_t,unsigned);void lv_obj_set_style_bg_opa(lv_obj_t*,unsigned,unsigned);
void lv_obj_set_style_radius(lv_obj_t*,int,unsigned);void lv_obj_set_style_text_color(lv_obj_t*,lv_color_t,unsigned);
void lv_obj_set_style_text_font(lv_obj_t*,const void*,unsigned);void lv_obj_set_style_text_letter_space(lv_obj_t*,int,unsigned);
void lv_obj_set_style_text_align(lv_obj_t*,unsigned,unsigned);void lv_label_set_long_mode(lv_obj_t*,unsigned);
void lv_label_set_max_lines(lv_obj_t*,std::int32_t);
void lv_label_set_text(lv_obj_t*,const char*);void lv_obj_move_to_index(lv_obj_t*,int);
inline int lv_pct(int value) {return value;}
inline lv_color_t lv_color_hex(unsigned color) {return color;}

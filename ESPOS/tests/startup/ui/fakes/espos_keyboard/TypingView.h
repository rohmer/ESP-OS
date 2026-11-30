#pragma once
#include "lvgl.h"
namespace espos::keyboard {
lv_display_t* create_default_typing_display();
lv_obj_t* create_en_us_typing_view(lv_obj_t*);
lv_obj_t* typing_view_editor(lv_obj_t*);
}

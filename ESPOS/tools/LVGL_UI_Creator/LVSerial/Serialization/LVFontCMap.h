#pragma once

#include <string>

#include "Json.h"
#include <lvgl/lvgl.h>
using json = lvjson::Json;

namespace Serialization
{
    class LVFontCMap
    {
    public:
        static json ToJSON(lv_font_fmt_txt_cmap_t& cmap);
        static lv_font_fmt_txt_cmap_t FromJSON(json j);
    };
}

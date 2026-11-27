#pragma once

#include <string>

#include "Json.h"
#include <lvgl/lvgl.h>
#include "LVFontDsc.h"

using json = lvjson::Json;

namespace Serialization
{
    class LVFont
    {
    public:
        static json ToJSON(const lv_font_t& font);
        static lv_font_t& FromJSON(json j);
    };
}

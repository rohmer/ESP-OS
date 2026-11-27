#pragma once

#include <string>

#include "Json.h"
#include <lvgl/lvgl.h>
#include "LVFontCMap.h"
#include "LVFontGlyphDsc.h"
#include "LVFontKernDSC.h"

using json = lvjson::Json;

namespace Serialization
{
    class LVFontDsc
    {
    public:
        static json ToJSON(lv_font_fmt_txt_dsc_t& fontDsc, lv_font_t font);
        static void* FromJSON(json j);
    };
}

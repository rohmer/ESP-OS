#include "Json.h"
#include <lvgl/lvgl.h>

using json = lvjson::Json;

namespace Serialization
{
    class LVFontGlyphDsc
    {
    public:
        static json ToJSON(const lv_font_fmt_txt_glyph_dsc_t& glyphDsc);
        static lv_font_fmt_txt_glyph_dsc_t* FromJSON(json j);
    };
}

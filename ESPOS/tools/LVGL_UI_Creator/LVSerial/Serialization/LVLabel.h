#pragma once

#include <string>

#include "Json.h"
#include <lvgl/lvgl.h>

#include "LVObject.h"

using json = lvjson::Json;

namespace Serialization
{
    class LVLabel
    {
    public:
        static json ToJSON(lv_obj_t* label);
        static lv_obj_t* FromJSON(json j);
    };
}

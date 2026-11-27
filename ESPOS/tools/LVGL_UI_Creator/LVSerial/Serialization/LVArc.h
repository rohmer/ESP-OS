#pragma once

#include <string>

#include "Json.h"
#include <lvgl/lvgl.h>

#include "LVObject.h"

using json = lvjson::Json;

namespace Serialization
{
    class LVArc
    {
    public:
        static json ToJSON(lv_obj_t* label);
        static lv_obj_t* Create(lv_obj_t* parent);
        static lv_obj_t* FromJSON(json j);
        static bool SetValue(lv_obj_t* obj, std::string key, int value);
    };
}

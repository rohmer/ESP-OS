#pragma once

#include <string>

#include "Json.h"
#include <lvgl/lvgl.h>

#include "LVObject.h"

using json = lvjson::Json;

namespace Serialization
{
    class LVButtonMatrix
    {
    public:
#if LVGL_VERSION_MAJOR >= 9 || defined(LV_RUNTIME_PORTABLE)
        static void Apply(lv_obj_t* object, json record, bool applyStyles = true);
        static uint16_t ReadControl(lv_obj_t* object, uint32_t index);
#endif
        static json ToJSON(lv_obj_t* obj);
        static lv_obj_t* FromJSON(json j);
        static bool SetValue(lv_obj_t* obj, std::string key, int value);
        static bool SetValue(lv_obj_t* obj, std::string key, lv_style_t* style);
        static bool SetValue(lv_obj_t* obj, std::string key, std::vector<std::string> value);
        static bool SetValue(lv_obj_t* obj, std::string key, std::vector<uint16_t> value);
    };
}

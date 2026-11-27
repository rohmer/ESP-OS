#pragma once
#include <vector>
#include "Json.h"

class ToolTray;
using json = lvjson::Json;

struct ObjectUserData
{
public:
    json objectJson;
    uint16_t objectID = 0, parentID = 0;
    ToolTray* toolTray = nullptr;
    std::string objectName;
};

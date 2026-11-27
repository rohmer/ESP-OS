#pragma once
#include "FatFilesystem.h"
inline const char* esp_err_to_name(esp_err_t result) {
    return result == ESP_OK ? "ESP_OK" : "FAKE_ESP_ERROR";
}

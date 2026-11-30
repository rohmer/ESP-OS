#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t esp_cache_get_alignment(uint32_t caps, size_t* alignment);
#ifdef __cplusplus
}
#endif

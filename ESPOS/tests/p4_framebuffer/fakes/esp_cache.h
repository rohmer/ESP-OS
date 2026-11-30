#pragma once
#include <stddef.h>
#include "esp_err.h"
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2
#ifdef __cplusplus
extern "C" {
#endif
size_t esp_cache_get_line_size_by_addr(const void* pointer);
esp_err_t esp_cache_msync(void* pointer, size_t size, int flags);
#ifdef __cplusplus
}
#endif

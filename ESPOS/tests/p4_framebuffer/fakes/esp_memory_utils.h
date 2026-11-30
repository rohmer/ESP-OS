#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
bool esp_ptr_external_ram(const void* pointer);
bool esp_ptr_internal(const void* pointer);
bool esp_ptr_dma_capable(const void* pointer);
bool esp_ptr_dma_ext_capable(const void* pointer);
#ifdef __cplusplus
}
#endif

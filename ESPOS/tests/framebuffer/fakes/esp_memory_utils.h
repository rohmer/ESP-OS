#pragma once

#include "esp_heap_caps.h"

inline bool esp_ptr_external_ram(const void* pointer)
{
    const auto found = fake_heap_caps_allocations.find(pointer);
    return found != fake_heap_caps_allocations.end() && (found->second & MALLOC_CAP_SPIRAM) != 0;
}
inline bool esp_ptr_internal(const void* pointer)
{
    const auto found = fake_heap_caps_allocations.find(pointer);
    return found != fake_heap_caps_allocations.end() && (found->second & MALLOC_CAP_INTERNAL) != 0;
}

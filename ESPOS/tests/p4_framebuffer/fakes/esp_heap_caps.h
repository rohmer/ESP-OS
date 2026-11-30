#pragma once
#include <stddef.h>
#include <stdint.h>

#define MALLOC_CAP_8BIT (1U << 0)
#define MALLOC_CAP_INTERNAL (1U << 1)
#define MALLOC_CAP_SPIRAM (1U << 2)
#define MALLOC_CAP_DMA (1U << 3)
#define MALLOC_CAP_EXEC (1U << 4)

#ifdef __cplusplus
extern "C" {
#endif
void* heap_caps_malloc(size_t bytes, uint32_t caps);
void* heap_caps_calloc(size_t count, size_t bytes, uint32_t caps);
void* heap_caps_aligned_alloc(size_t alignment, size_t bytes, uint32_t caps);
void* heap_caps_realloc(void* pointer, size_t bytes, uint32_t caps);
void heap_caps_free(void* pointer);
size_t heap_caps_get_allocated_size(const void* pointer);
size_t heap_caps_get_total_size(uint32_t caps);
size_t heap_caps_get_free_size(uint32_t caps);
size_t heap_caps_get_minimum_free_size(uint32_t caps);
size_t heap_caps_get_largest_free_block(uint32_t caps);
#ifdef __cplusplus
}
#endif

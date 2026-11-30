#pragma once

#include "FakeState.h"

// Reuse the Grasp instrumentation while modeling S3's external DMA heap.
// The shared fake deliberately models targets without external DMA instead.
#define heap_caps_malloc framebuffer_base_malloc
#define heap_caps_calloc framebuffer_base_calloc
#define heap_caps_realloc framebuffer_base_realloc
#define heap_caps_aligned_alloc framebuffer_base_aligned_alloc
#define heap_caps_free framebuffer_base_free
#define heap_caps_get_total_size framebuffer_base_total
#define heap_caps_get_free_size framebuffer_base_free_size
#define heap_caps_get_minimum_free_size framebuffer_base_minimum
#define heap_caps_get_largest_free_block framebuffer_base_largest
#include "../../../components/grasp/tests/native/fakes/esp_heap_caps.h"
#undef heap_caps_malloc
#undef heap_caps_calloc
#undef heap_caps_realloc
#undef heap_caps_aligned_alloc
#undef heap_caps_free
#undef heap_caps_get_total_size
#undef heap_caps_get_free_size
#undef heap_caps_get_minimum_free_size
#undef heap_caps_get_largest_free_block

inline std::uint32_t framebuffer_base_caps(std::uint32_t caps)
{
    return (caps & MALLOC_CAP_SPIRAM) ? caps & ~MALLOC_CAP_DMA : caps;
}
inline void* framebuffer_record_allocation(void* pointer, std::size_t bytes, std::uint32_t caps)
{
    if (pointer) {
        fake_heap_caps_allocations[pointer] = caps;
        // Make uninitialized pixels observable: production must clear the buffer.
        std::memset(pointer, 0xa5, bytes);
        fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Allocate, pointer});
    }
    return pointer;
}
inline void* heap_caps_malloc(std::size_t bytes, std::uint32_t caps)
{
    fake_framebuffer::requests.push_back({bytes, alignof(std::max_align_t), caps});
    return framebuffer_record_allocation(framebuffer_base_malloc(bytes, framebuffer_base_caps(caps)), bytes, caps);
}
inline void* heap_caps_calloc(std::size_t count, std::size_t size, std::uint32_t caps)
{
    fake_framebuffer::requests.push_back({count * size, alignof(std::max_align_t), caps});
    auto* pointer = framebuffer_base_calloc(count, size, framebuffer_base_caps(caps));
    if (pointer) {
        fake_heap_caps_allocations[pointer] = caps;
        fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Allocate, pointer});
    }
    return pointer;
}
inline void* heap_caps_aligned_alloc(std::size_t alignment, std::size_t bytes, std::uint32_t caps)
{
    fake_framebuffer::requests.push_back({bytes, alignment, caps});
    return framebuffer_record_allocation(
        framebuffer_base_aligned_alloc(alignment, bytes, framebuffer_base_caps(caps)), bytes, caps);
}
inline void* heap_caps_realloc(void* pointer, std::size_t bytes, std::uint32_t caps)
{
    auto* resized = framebuffer_base_realloc(pointer, bytes, framebuffer_base_caps(caps));
    if (resized) fake_heap_caps_allocations[resized] = caps;
    return resized;
}
inline void heap_caps_free(void* pointer)
{
    if (!pointer) return;
    fake_framebuffer::freed_while_referenced |= fake_framebuffer::sdk_references.count(pointer) != 0;
    fake_framebuffer::freed_unknown_pointer |= fake_heap_caps_allocations.count(pointer) == 0;
    fake_framebuffer::events.push_back({fake_framebuffer::EventKind::Free, pointer});
    framebuffer_base_free(pointer);
}
inline std::size_t heap_caps_get_total_size(std::uint32_t caps)
{ return framebuffer_base_total(framebuffer_base_caps(caps)); }
inline std::size_t heap_caps_get_free_size(std::uint32_t caps)
{ return framebuffer_base_free_size(framebuffer_base_caps(caps)); }
inline std::size_t heap_caps_get_minimum_free_size(std::uint32_t caps)
{ return framebuffer_base_minimum(framebuffer_base_caps(caps)); }
inline std::size_t heap_caps_get_largest_free_block(std::uint32_t caps)
{ return framebuffer_base_largest(framebuffer_base_caps(caps)); }

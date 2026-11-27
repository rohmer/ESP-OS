#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <cstring>
#ifdef _MSC_VER
#include <malloc.h>
#endif

#define MALLOC_CAP_8BIT (1U << 0)
#define MALLOC_CAP_INTERNAL (1U << 1)
#define MALLOC_CAP_SPIRAM (1U << 2)
#define MALLOC_CAP_DMA (1U << 3)
#ifndef GRASP_TEST_NO_EXEC_HEAP
#define MALLOC_CAP_EXEC (1U << 4)
#endif

inline void* fake_native_allocate(std::size_t size) {
#ifdef _MSC_VER
    return _aligned_malloc(size, alignof(std::max_align_t));
#else
    return std::malloc(size);
#endif
}
inline void* fake_native_calloc(std::size_t count, std::size_t size) {
#ifdef _MSC_VER
    if (size && count > std::numeric_limits<std::size_t>::max() / size) return nullptr;
    auto* ptr = fake_native_allocate(count * size);
    if (ptr) std::memset(ptr, 0, count * size);
    return ptr;
#else
    return std::calloc(count, size);
#endif
}

inline bool fake_heap_caps_fail_external = false;
inline bool fake_heap_caps_fail_internal = false;
inline std::uint32_t fake_heap_caps_last_caps = 0;
inline std::size_t fake_heap_caps_external_attempts = 0;
inline std::size_t fake_heap_caps_internal_attempts = 0;
inline std::size_t fake_heap_caps_aligned_attempts = 0;
inline std::size_t fake_heap_caps_attempts = 0;
inline std::size_t fake_heap_caps_fail_at_attempt = 0;
inline std::size_t fake_heap_caps_internal_total = 128 * 1024;
inline std::size_t fake_heap_caps_internal_free = 96 * 1024;
inline std::size_t fake_heap_caps_internal_minimum_free = 80 * 1024;
inline std::size_t fake_heap_caps_internal_largest = 64 * 1024;
inline std::size_t fake_heap_caps_external_total = 512 * 1024;
inline std::size_t fake_heap_caps_external_free = 448 * 1024;
inline std::size_t fake_heap_caps_external_minimum_free = 400 * 1024;
inline std::size_t fake_heap_caps_external_largest = 256 * 1024;
inline std::unordered_map<const void *, std::uint32_t> fake_heap_caps_allocations{};
inline std::unordered_map<const void *, std::size_t> fake_heap_caps_sizes{};

inline void fake_heap_caps_reset() {
    fake_heap_caps_fail_external = false;
    fake_heap_caps_fail_internal = false;
    fake_heap_caps_last_caps = 0;
    fake_heap_caps_external_attempts = 0;
    fake_heap_caps_internal_attempts = 0;
    fake_heap_caps_aligned_attempts = 0;
    fake_heap_caps_attempts = 0;
    fake_heap_caps_fail_at_attempt = 0;
    fake_heap_caps_internal_total = 128 * 1024;
    fake_heap_caps_internal_free = 96 * 1024;
    fake_heap_caps_internal_minimum_free = 80 * 1024;
    fake_heap_caps_internal_largest = 64 * 1024;
    fake_heap_caps_external_total = 512 * 1024;
    fake_heap_caps_external_free = 448 * 1024;
    fake_heap_caps_external_minimum_free = 400 * 1024;
    fake_heap_caps_external_largest = 256 * 1024;
    // Keep metadata for live buffers across counter resets.
}

inline bool fake_heap_caps_is_external(std::uint32_t caps) {
    return (caps & MALLOC_CAP_SPIRAM) != 0;
}

inline bool fake_heap_caps_is_internal(std::uint32_t caps) {
    return (caps & MALLOC_CAP_INTERNAL) != 0 || !fake_heap_caps_is_external(caps);
}

inline bool fake_heap_caps_incompatible(std::uint32_t caps) {
    const bool external = fake_heap_caps_is_external(caps);
    const bool dma = (caps & MALLOC_CAP_DMA) != 0;
#ifdef MALLOC_CAP_EXEC
    const bool executable = (caps & MALLOC_CAP_EXEC) != 0;
#else
    const bool executable = false;
#endif
    return (external && (dma || executable)) || (dma && executable);
}

inline bool fake_heap_caps_should_fail(std::uint32_t caps) {
    fake_heap_caps_last_caps = caps;
    ++fake_heap_caps_attempts;
    if (fake_heap_caps_fail_at_attempt != 0 && fake_heap_caps_attempts == fake_heap_caps_fail_at_attempt) return true;
    if (fake_heap_caps_is_external(caps)) {
        ++fake_heap_caps_external_attempts;
        if (fake_heap_caps_fail_external || fake_heap_caps_external_total == 0) {
            return true;
        }
    }
    if ((caps & MALLOC_CAP_INTERNAL) != 0) {
        ++fake_heap_caps_internal_attempts;
        if (fake_heap_caps_fail_internal) {
            return true;
        }
    }
    return fake_heap_caps_incompatible(caps);
}

inline void fake_heap_caps_record(void *ptr, std::uint32_t caps, std::size_t size) {
    if (ptr != nullptr) {
        fake_heap_caps_allocations[ptr] = caps;
        fake_heap_caps_sizes[ptr] = size;
    }
}

inline void *heap_caps_malloc(std::size_t size, std::uint32_t caps) {
    if (fake_heap_caps_should_fail(caps)) return nullptr;
    auto *ptr = fake_native_allocate(size);
    fake_heap_caps_record(ptr, caps, size);
    return ptr;
}

inline void *heap_caps_calloc(std::size_t count, std::size_t size, std::uint32_t caps) {
    if (fake_heap_caps_should_fail(caps)) return nullptr;
    auto *ptr = fake_native_calloc(count, size);
    fake_heap_caps_record(ptr, caps, count * size);
    return ptr;
}

inline void *heap_caps_realloc(void *ptr, std::size_t size, std::uint32_t caps) {
    if (fake_heap_caps_should_fail(caps)) return nullptr;
    const auto existing = fake_heap_caps_allocations.find(ptr);
#ifdef _MSC_VER
    auto *resized = _aligned_realloc(ptr, size, alignof(std::max_align_t));
#else
    auto *resized = std::realloc(ptr, size);
#endif
    if (resized != nullptr) {
        if (existing != fake_heap_caps_allocations.end()) fake_heap_caps_allocations.erase(existing);
        fake_heap_caps_sizes.erase(ptr);
        fake_heap_caps_record(resized, caps, size);
    }
    return resized;
}

inline void *heap_caps_aligned_alloc(std::size_t alignment, std::size_t size, std::uint32_t caps) {
    ++fake_heap_caps_aligned_attempts;
    if (fake_heap_caps_should_fail(caps)) return nullptr;
    const auto padding = alignment - 1;
    if (size > std::numeric_limits<std::size_t>::max() - padding) return nullptr;
    const auto roundedSize = (size + padding) & ~padding;
#ifdef _MSC_VER
    auto *ptr = _aligned_malloc(roundedSize, alignment);
#else
    auto *ptr = std::aligned_alloc(alignment, roundedSize);
#endif
    fake_heap_caps_record(ptr, caps, size);
    return ptr;
}

inline void heap_caps_free(void *ptr) {
    fake_heap_caps_allocations.erase(ptr);
    fake_heap_caps_sizes.erase(ptr);
#ifdef _MSC_VER
    _aligned_free(ptr);
#else
    std::free(ptr);
#endif
}

inline std::size_t heap_caps_get_allocated_size(const void *ptr) {
    const auto found = fake_heap_caps_sizes.find(ptr);
    return found == fake_heap_caps_sizes.end() ? 0 : found->second;
}

inline std::size_t heap_caps_get_total_size(std::uint32_t caps) {
    if (fake_heap_caps_incompatible(caps)) return 0;
    if (fake_heap_caps_is_external(caps)) return fake_heap_caps_external_total;
    return fake_heap_caps_internal_total;
}

inline std::size_t heap_caps_get_free_size(std::uint32_t caps) {
    if (fake_heap_caps_incompatible(caps)) return 0;
    return fake_heap_caps_is_external(caps) ? fake_heap_caps_external_free : fake_heap_caps_internal_free;
}

inline std::size_t heap_caps_get_minimum_free_size(std::uint32_t caps) {
    if (fake_heap_caps_incompatible(caps)) return 0;
    return fake_heap_caps_is_external(caps) ? fake_heap_caps_external_minimum_free : fake_heap_caps_internal_minimum_free;
}

inline std::size_t heap_caps_get_largest_free_block(std::uint32_t caps) {
    if (fake_heap_caps_incompatible(caps)) return 0;
    return fake_heap_caps_is_external(caps) ? fake_heap_caps_external_largest : fake_heap_caps_internal_largest;
}

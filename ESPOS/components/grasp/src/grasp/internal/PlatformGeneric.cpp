#include "Platform.h"

#if !defined(ESP32) && !defined(ESP_PLATFORM)

#include <cstdlib>
#include <cstring>
#include <limits>
#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace grasp::Internal {
namespace {

[[nodiscard]] void *allocateAligned(std::size_t sizeBytes, std::size_t alignment) noexcept {
    if (sizeBytes == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0) {
        return nullptr;
    }
#if defined(_MSC_VER)
    // Use one allocation family for every owned block. _aligned_free cannot
    // release a malloc block, and free/realloc cannot consume _aligned_malloc.
    const auto actualAlignment = alignment < alignof(std::max_align_t)
        ? alignof(std::max_align_t) : alignment;
    const auto overhead = actualAlignment - 1 + sizeof(void *);
    if (sizeBytes > std::numeric_limits<std::size_t>::max() - overhead) return nullptr;
    return _aligned_malloc(sizeBytes, actualAlignment);
#else
    if (alignment <= alignof(std::max_align_t)) {
        return std::malloc(sizeBytes);
    }

    const auto padding = alignment - 1;
    if (sizeBytes > std::numeric_limits<std::size_t>::max() - padding) {
        return nullptr;
    }

    const auto roundedSize = (sizeBytes + padding) & ~padding;
    return std::aligned_alloc(alignment, roundedSize);
#endif
}

} // namespace

PlatformKind platformKind() noexcept {
    return PlatformKind::Generic;
}

const char *platformName() noexcept {
    return "generic";
}

void *allocate(
    std::size_t sizeBytes,
    std::size_t alignment,
    Placement placement,
    Capability capabilities) noexcept {
    if (!validPlacement(placement) ||
        placement == Placement::RequireExternal ||
        capabilities != Capability::None) {
        return nullptr;
    }

    return allocateAligned(sizeBytes, alignment);
}

void *calloc(std::size_t count, std::size_t sizeBytes, Placement placement) noexcept {
    if (!validPlacement(placement) || placement == Placement::RequireExternal ||
        count == 0 || sizeBytes == 0 || count > std::numeric_limits<std::size_t>::max() / sizeBytes) {
        return nullptr;
    }
#if defined(_MSC_VER)
    const auto bytes = count * sizeBytes;
    auto *ptr = allocateAligned(bytes, alignof(std::max_align_t));
    if (ptr != nullptr) std::memset(ptr, 0, bytes);
    return ptr;
#else
    return std::calloc(count, sizeBytes);
#endif
}

void *reallocate(void *ptr, std::size_t newSizeBytes, Placement placement) noexcept {
    if (!validPlacement(placement) || placement == Placement::RequireExternal) {
        return nullptr;
    }

#if defined(_MSC_VER)
    constexpr auto overhead = alignof(std::max_align_t) - 1 + sizeof(void *);
    if (newSizeBytes > std::numeric_limits<std::size_t>::max() - overhead) return nullptr;
    return _aligned_realloc(ptr, newSizeBytes, alignof(std::max_align_t));
#else
    return std::realloc(ptr, newSizeBytes);
#endif
}

void free(void *ptr) noexcept {
#if defined(_MSC_VER)
    _aligned_free(ptr);
#else
    std::free(ptr);
#endif
}

Region regionOf(const void *) noexcept {
    return Region::Unknown;
}

bool supports(Placement placement) noexcept {
    switch (placement) {
        case Placement::Default:
        case Placement::Internal:
        case Placement::PreferExternal:
            return true;
        case Placement::RequireExternal:
            return false;
    }
    return false;
}

bool supports(Region region) noexcept {
    switch (region) {
        case Region::Internal:
            return true;
        case Region::Unknown:
        case Region::External:
            return false;
    }
    return false;
}

bool supports(Capability capabilities) noexcept {
    return capabilities == Capability::None;
}

MemoryStats memoryStats(Region) noexcept {
    return {};
}

} // namespace grasp::Internal

#endif

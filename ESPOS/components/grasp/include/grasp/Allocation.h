#pragma once

#include "Capability.h"
#include "Placement.h"

#include <cstddef>

namespace grasp {

// Allocator operations can take backend locks. Placement does not by itself
// make allocation safe in an ISR or while caches are disabled; preallocate
// storage before entering such contexts.
inline constexpr std::size_t DefaultAlignment = alignof(std::max_align_t);

struct AllocationRequest {
    /// Number of usable bytes; zero is rejected.
    std::size_t sizeBytes{0};
    /// Internal/RequireExternal are requirements; PreferExternal may fall back.
    Placement placement{Placement::Default};
    /// Nonzero power-of-two alignment. Stronger alignment may be supplied.
    std::size_t alignment{DefaultAlignment};
    /// Required hardware properties, retained on every fallback attempt.
    Capability capabilities{Capability::None};
};

/// Allocate raw, default-aligned storage. Failure/zero/invalid placement returns
/// nullptr without throwing. Only grasp::free/reallocate may release this block.
[[nodiscard]] void *allocate(std::size_t sizeBytes, Placement placement = Placement::Default) noexcept;
/// Allocate with explicit alignment/capabilities. Unsupported hardware
/// capabilities fail; RequireExternal never falls back to internal memory.
[[nodiscard]] void *allocate(const AllocationRequest &request) noexcept;
/// Allocate zero-filled default-aligned bytes. Zero operands and multiplication
/// overflow return nullptr. This creates storage, not C++ object lifetimes.
[[nodiscard]] void *calloc(
    std::size_t count,
    std::size_t sizeBytes,
    Placement placement = Placement::Default) noexcept;
/// Resize default-aligned grasp storage, preserving min(old,new) bytes. Failure
/// leaves the original allocation valid. A null pointer allocates; size zero
/// frees and returns nullptr (even if placement is invalid). A changed placement
/// may migrate the allocation. The new request has no DMA/executable guarantee.
/// A backend may need both the old and new blocks simultaneously to preserve
/// alignment and failure ownership; enough free space for just the size delta
/// does not guarantee success.
/// Do not pass an over-aligned/capability-sensitive block here: allocate a new
/// AllocationRequest, copy with access appropriate to its capabilities, and free
/// the old block after successful migration. Do not resize live C++ objects.
[[nodiscard]] void *reallocate(
    void *ptr,
    std::size_t newSizeBytes,
    Placement placement = Placement::Default) noexcept;
/// Release only a block returned by grasp. nullptr is a no-op. This does not run
/// C++ destructors; typed ownership adapters handle object lifetime separately.
void free(void *ptr) noexcept;

} // namespace grasp

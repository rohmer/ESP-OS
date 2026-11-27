#pragma once

#include "Capability.h"
#include "Placement.h"

#include <cstddef>
#include <optional>

#ifndef GRASP_ENABLE_ADVANCED_DIAGNOSTICS
#define GRASP_ENABLE_ADVANCED_DIAGNOSTICS 0
#endif

#if GRASP_ENABLE_ADVANCED_DIAGNOSTICS != 0 && GRASP_ENABLE_ADVANCED_DIAGNOSTICS != 1
#error "GRASP_ENABLE_ADVANCED_DIAGNOSTICS must be 0 or 1"
#endif

namespace grasp {

struct MemoryStats {
    // An empty optional means the backend cannot report that quantity. In
    // particular, generic process heaps do not fabricate ESP-style heap totals.
	std::optional<std::size_t> totalBytes{};
	std::optional<std::size_t> freeBytes{};
	std::optional<std::size_t> minimumFreeBytes{};
	std::optional<std::size_t> largestFreeBlockBytes{};
	std::optional<std::size_t> usedBytes{};
	std::optional<std::size_t> peakUsedBytes{};
};

struct AllocationDiagnostics {
    // Cumulative request counters, not live allocations or leak accounting.
    // Successful reallocations count as allocation requests; free/zero-size
    // reallocation does not. size_t counters can wrap on long-running systems.
	std::size_t attempts{0};
	std::size_t successes{0};
	std::size_t failures{0};
	std::size_t invalidRequests{0};
	std::size_t preferredExternalFallbacks{0};
	std::size_t requestedBytes{0};
	std::size_t successfulBytes{0};
	std::size_t failedBytes{0};
};

inline constexpr bool AdvancedDiagnosticsEnabled = GRASP_ENABLE_ADVANCED_DIAGNOSTICS != 0;

[[nodiscard]] constexpr bool advancedDiagnosticsEnabled() noexcept {
	return AdvancedDiagnosticsEnabled;
}

/// Classify an address when the backend can do so. Generic builds return Unknown
/// for arbitrary/owned pointers; ESP address classification does not prove that
/// the pointer is a live grasp allocation or safe to free/dereference.
[[nodiscard]] Region regionOf(const void *ptr) noexcept;
/// Test backend availability, not whether a future allocation can succeed.
[[nodiscard]] bool supports(Placement placement) noexcept;
[[nodiscard]] bool supports(Region region) noexcept;
[[nodiscard]] bool supports(Capability capabilities) noexcept;
/// Read backend heap statistics. Concurrent allocator activity can change the
/// individual observations between reads; this is not a transactional snapshot.
[[nodiscard]] MemoryStats memoryStats(Region region) noexcept;
/// Optional relaxed atomic counters. Each counter is race-free, but fields may
/// represent slightly different instants during concurrent allocations.
[[nodiscard]] AllocationDiagnostics allocationDiagnostics() noexcept;
[[nodiscard]] AllocationDiagnostics allocationDiagnostics(Placement placement) noexcept;
/// Reset optional counters. Quiesce allocating tasks first for a coherent reset;
/// concurrent updates are permitted but may straddle the reset boundary.
void resetAllocationDiagnostics() noexcept;

} // namespace grasp

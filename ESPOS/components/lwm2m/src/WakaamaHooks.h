#pragma once

#include <grasp/Placement.h>
#include <cstddef>
#include <cstdint>

namespace lwm2m::detail {

// Stable owner for every allocation made under its EngineScope. Includes the
// aligned integration header in its byte budget; Grasp's provider overhead is
// additional. Keep this owner alive until all allocations have been released.
struct AllocationBudget {
    std::size_t limitBytes{0};
    std::size_t limitBlocks{1024};
    grasp::Placement placement{grasp::Placement::Internal};
    std::size_t usedBytes{0};
    std::size_t peakBytes{0};
    std::size_t usedBlocks{0};
    std::size_t peakBlocks{0};
    std::size_t failures{0};
    std::uint32_t randomState{0};
};

// Wakaama has process-global CoAP parser state. Calls across all instances are
// therefore serialized by a nonblocking process-wide gate. Nested use fails.
// Waiting is reserved for destruction by an external actor; destroying clients
// inside any engine callback is forbidden and would deadlock a waiting scope.
class EngineScope final {
    bool acquired_{false};
public:
    explicit EngineScope(AllocationBudget& budget, bool wait = false) noexcept;
    ~EngineScope() noexcept;
    EngineScope(const EngineScope&) = delete;
    EngineScope& operator=(const EngineScope&) = delete;
    [[nodiscard]] bool acquired() const noexcept { return acquired_; }
};

[[nodiscard]] std::uint64_t monotonicMs() noexcept;

} // namespace lwm2m::detail

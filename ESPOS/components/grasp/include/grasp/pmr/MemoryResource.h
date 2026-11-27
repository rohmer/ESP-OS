#pragma once

#include "../Allocator.h"

#if !__has_include(<memory_resource>)
#error "grasp PMR integration requires standard-library <memory_resource> support"
#endif

#include <cstddef>
#include <memory_resource>

namespace grasp {

// Opt-in adapter. Allocation failure throws std::bad_alloc when exceptions are
// enabled and aborts otherwise, matching grasp::Allocator's container contract.
class MemoryResource final : public std::pmr::memory_resource {
public:
    explicit MemoryResource(Placement placement = Placement::Default) noexcept : placement_(placement) {}

    [[nodiscard]] Placement placement() const noexcept {
        return placement_;
    }

protected:
    [[nodiscard]] void *do_allocate(std::size_t bytes, std::size_t alignment) override {
        auto *ptr = grasp::allocate(AllocationRequest{
            .sizeBytes = bytes == 0 ? 1 : bytes,
            .placement = placement_,
            .alignment = alignment,
            .capabilities = Capability::None,
        });
        if (ptr != nullptr) {
            return ptr;
        }

        return Internal::allocatorFailure<void>();
    }

    void do_deallocate(void *ptr, std::size_t, std::size_t) override {
        grasp::free(ptr);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource &other) const noexcept override {
        return this == &other;
    }

private:
    Placement placement_{Placement::Default};
};

} // namespace grasp

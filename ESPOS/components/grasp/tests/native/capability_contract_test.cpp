#include <Grasp.h>

#include <cassert>
#include <cstdint>

int main() {
    using grasp::Capability;

    constexpr auto combined = Capability::Dma | Capability::Executable;
    static_assert(grasp::hasCapability(combined, Capability::Dma));
    static_assert(grasp::hasCapability(combined, Capability::Executable));
    static_assert(grasp::validCapabilities(combined));

    assert(grasp::supports(Capability::None));
    assert(!grasp::supports(Capability::Dma));
    assert(!grasp::supports(Capability::Executable));
    assert(!grasp::supports(combined));

    auto *dma = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 128,
        .placement = grasp::Placement::Internal,
        .alignment = grasp::DefaultAlignment,
        .capabilities = Capability::Dma,
    });
    assert(dma == nullptr);

    const auto unknown = static_cast<Capability>(std::uint8_t{0x80});
    assert(!grasp::supports(unknown));
    auto *invalid = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 64,
        .capabilities = unknown,
    });
    assert(invalid == nullptr);
}

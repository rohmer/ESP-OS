#include <Grasp.h>
#include <esp_heap_caps.h>

#include <cassert>

int main() {
    using grasp::Capability;
    using grasp::Placement;
    using grasp::Region;

    fake_heap_caps_reset();

    assert(grasp::supports(Capability::Dma));
    assert(grasp::supports(Capability::Executable));
    assert(!grasp::supports(Capability::Dma | Capability::Executable));

    auto *dma = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 256,
        .placement = Placement::Internal,
        .alignment = grasp::DefaultAlignment,
        .capabilities = Capability::Dma,
    });
    assert(dma != nullptr);
    assert((fake_heap_caps_last_caps & MALLOC_CAP_DMA) != 0);
    assert((fake_heap_caps_last_caps & MALLOC_CAP_INTERNAL) != 0);
    assert(grasp::regionOf(dma) == Region::Internal);
    grasp::free(dma);

    fake_heap_caps_external_attempts = 0;
    fake_heap_caps_internal_attempts = 0;

    auto *fallback = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 256,
        .placement = Placement::PreferExternal,
        .alignment = grasp::DefaultAlignment,
        .capabilities = Capability::Dma,
    });
    assert(fallback != nullptr);
    assert(fake_heap_caps_external_attempts == 1);
    assert(fake_heap_caps_internal_attempts == 1);
    assert(grasp::regionOf(fallback) == Region::Internal);
    grasp::free(fallback);

    auto *strictExternal = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 128,
        .placement = Placement::RequireExternal,
        .alignment = grasp::DefaultAlignment,
        .capabilities = Capability::Dma,
    });
    assert(strictExternal == nullptr);

    auto *executable = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 128,
        .placement = Placement::Internal,
        .alignment = grasp::DefaultAlignment,
        .capabilities = Capability::Executable,
    });
    assert(executable != nullptr);
    assert((fake_heap_caps_last_caps & MALLOC_CAP_EXEC) != 0);
    assert((fake_heap_caps_last_caps & MALLOC_CAP_8BIT) == 0);
    grasp::free(executable);

    auto *incompatible = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 128,
        .placement = Placement::Internal,
        .alignment = grasp::DefaultAlignment,
        .capabilities = Capability::Dma | Capability::Executable,
    });
    assert(incompatible == nullptr);
}

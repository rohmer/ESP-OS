#include <Grasp.h>
#include <esp_heap_caps.h>
#include <cassert>

#ifdef MALLOC_CAP_EXEC
#error "This test models an ESP-IDF target without an executable heap"
#endif

int main() {
    fake_heap_caps_reset();
    assert(!grasp::supports(grasp::Capability::Executable));
    auto* executable = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 64, .placement = grasp::Placement::Internal,
        .capabilities = grasp::Capability::Executable});
    assert(executable == nullptr);
    assert(fake_heap_caps_internal_attempts == 0);
    auto* dma = grasp::allocate(grasp::AllocationRequest{
        .sizeBytes = 64, .placement = grasp::Placement::Internal,
        .capabilities = grasp::Capability::Dma});
    assert(dma != nullptr);
    assert((fake_heap_caps_last_caps & MALLOC_CAP_DMA) != 0);
    grasp::free(dma);
}

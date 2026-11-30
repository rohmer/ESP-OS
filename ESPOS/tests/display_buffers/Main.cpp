#include "espos_keyboard/detail/DisplayDrawBuffer.h"

#include <grasp/Diagnostics.h>
#include <esp_heap_caps.h>

#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>

namespace policy = espos::keyboard::detail;

int main()
{
    constexpr std::size_t bytes = 800 * 16 * 2;
    constexpr auto request = policy::cpu_draw_buffer_request(bytes);
    static_assert(request.sizeBytes == bytes);
    static_assert(request.alignment == 64);
    // These draw buffers feed synchronous CPU copies, not peripheral DMA.
    // The fake target deliberately cannot DMA from PSRAM (like classic ESP32).
    static_assert(request.capabilities == grasp::Capability::None);
    static_assert(request.placement == (policy::draw_buffers_in_psram
        ? grasp::Placement::RequireExternal : grasp::Placement::Internal));

    fake_heap_caps_reset();
    auto* first = grasp::allocate(request);
    auto* second = grasp::allocate(request);
    assert(first && second && first != second);
    for (auto* buffer : {first, second}) {
        assert(reinterpret_cast<std::uintptr_t>(buffer) % request.alignment == 0);
        assert(grasp::regionOf(buffer) == (policy::draw_buffers_in_psram
            ? grasp::Region::External : grasp::Region::Internal));
        std::memset(buffer, 0xa5, bytes);
    }
    grasp::free(first);
    grasp::free(second);
    assert(fake_heap_caps_allocations.empty());
    if constexpr (policy::draw_buffers_in_psram) {
        assert(fake_heap_caps_internal_attempts == 0);
        fake_heap_caps_reset();
        fake_heap_caps_fail_external = true; // Internal memory is still free.
        assert(!grasp::allocate(request));
        assert(fake_heap_caps_internal_attempts == 0);
        fake_heap_caps_reset();
        fake_heap_caps_external_total = 0; // PSRAM missing/not initialized.
        assert(!grasp::allocate(request));
        assert(fake_heap_caps_internal_attempts == 0);
    } else {
        assert(fake_heap_caps_external_attempts == 0);
        fake_heap_caps_reset();
        fake_heap_caps_fail_internal = true; // PSRAM is still free.
        assert(!grasp::allocate(request));
        assert(fake_heap_caps_external_attempts == 0);
    }
    assert(fake_heap_caps_allocations.empty());
    std::cout << "LVGL draw-buffer policy: " << policy::draw_buffer_memory_name
              << ", two aligned buffers, strict placement, no fallback\n";
}

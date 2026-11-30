#pragma once

#include <grasp/Allocation.h>

#if __has_include("espos_lvgl_config.h")
#include "espos_lvgl_config.h"
#endif

// Older generated projects retain internal LVGL draw buffers until the new
// configuration is explicitly enabled.
#ifndef ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM
#define ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM 0
#endif

namespace espos::keyboard::detail {

static_assert(ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM == 0 || ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM == 1,
              "ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM must be 0 or 1");

inline constexpr bool draw_buffers_in_psram = ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM != 0;
inline constexpr const char* draw_buffer_memory_name = draw_buffers_in_psram ? "PSRAM" : "internal RAM";

// For CPU-rendered staging buffers only. The shipped ports synchronously copy
// pixels into separate hardware/virtual framebuffers before flush_ready().
// Neither placement permits fallback. DMA source buffers need a separate
// peripheral-specific request, cache synchronization and completion handling.
[[nodiscard]] constexpr grasp::AllocationRequest cpu_draw_buffer_request(std::size_t bytes) noexcept
{
    return {.sizeBytes = bytes,
            .placement = draw_buffers_in_psram ? grasp::Placement::RequireExternal : grasp::Placement::Internal,
            .alignment = 64,
            .capabilities = grasp::Capability::None};
}

} // namespace espos::keyboard::detail

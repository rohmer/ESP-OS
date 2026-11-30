# ESP32-P4 caller-owned DPI framebuffers

The `p4_framebuffer` component adds a caller-buffer API for MIPI-DPI panels.
Include `espos_lcd_dpi.h` and declare `REQUIRES p4_framebuffer` in the consuming
ESP-IDF component. A Grasp-based caller also declares `REQUIRES grasp` and uses
C++20. Project Creator includes this component automatically for the CrowPanel
P4 LVGL display preset.

The component contains a scoped adaptation of ESP-IDF **6.1.1**'s DPI driver.
Its exported names begin with `espos_lcd_`; SDK bus creation and generic
`esp_lcd_panel_*` operations retain their usual APIs. The installed SDK remains
unchanged. The component checks the SDK version and the pinned native DSI bus
layout before building, because its driver shares that bus with ESP-IDF.

## Allocation and creation

1. Configure a native `esp_lcd_dpi_panel_config_t` and create the DSI bus.
2. Call `espos_lcd_dpi_get_buffer_requirements()` to obtain the active image
   bytes, padded allocation size, alignment and framebuffer count.
3. Allocate each framebuffer in DMA-accessible PSRAM. With Grasp, request
   `Placement::RequireExternal`, the reported alignment and `Capability::Dma`.
   Allocate `allocation_bytes`, including padding, and initialize the contents.
4. Supply one `espos_lcd_dpi_buffer_t {data, size_bytes}` descriptor for each
   configured framebuffer to `espos_lcd_new_panel_dpi_with_buffers()`.
5. Initialize the physical panel controller through DBI, then call
   `esp_lcd_panel_init()` to begin scanout.

The factory accepts one to three disjoint caller buffers. A native `num_fbs`
of zero means one. Validation rejects insufficient capacity, misalignment,
overlapping allocations, incompatible memory, unsupported formats and unsafe
geometry before starting hardware. Pixel data is preserved; zero the storage
before creation when a black initial frame is desired.

The [complete Grasp example](../components/p4_framebuffer/examples/grasp_framebuffer.cpp)
demonstrates creation, partial-failure cleanup and destruction. The public header
and [component guide](../components/p4_framebuffer/README.md) document every API.

## Ownership and failure handling

The driver borrows the pixel storage. It never frees caller buffers. Keep their
addresses and capacities stable until `esp_lcd_panel_del()` succeeds, then
release Grasp allocations with `grasp::free()`. The DSI bus, DBI interface and
panel power resources must also remain alive until deletion succeeds.

Creation errors normally return a null panel handle. If cleanup itself fails,
the factory returns a recovery handle along with the error. Retain every buffer
and bus resource and retry deletion through that handle; do not initialize or
draw through it. Deletion errors likewise require retaining the storage.

Use the prefixed `espos_lcd_dpi_panel_*` functions for DPI-specific getters,
callbacks, hooks and DMA2D operations on an extension handle. Generic
`esp_lcd_panel_init`, `esp_lcd_panel_draw_bitmap[_2d]` and `esp_lcd_panel_del`
dispatch through its driver vtable. Native SDK DPI helpers belong to native
SDK handles.

## CrowPanel integration

The P4 port allocates its 1024 x 600 RGB565 hardware framebuffer through Grasp:
1,228,800 active bytes (1,200 KiB), plus any required padding. The separate LVGL
draw-buffer checkbox continues to choose internal RAM or PSRAM for the staging
buffers. Hardware scanout storage remains DMA-capable PSRAM in both cases.

The port retains its existing display timings, two DSI lanes, controller reset
and vendor register initialization. A failed shutdown retains the complete
panel/bus/power graph for a later retry. One physical display is active at a time.

The CrowPanel P4 display needs RGB565 bytes swapped for transfer, matching
Elecrow's LVGL 9 `swap_bytes=true` configuration. Its flush callback applies
this board-specific conversion after rotation, row by row without touching
stride padding, and restores LVGL's native pixels after the synchronous copy.
This preserves editor colors and draw-buffer reuse. The generic DPI API accepts
the caller's bytes as supplied; custom panels must apply their own transfer
format. See the [board example](https://github.com/Elecrow-RD/CrowPanel-Advanced-9inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen/blob/master/example/V1.2/idf-code/Lesson07-Turn_on_the_screen/peripheral/bsp_illuminate/bsp_illuminate.c).

Regenerate an existing P4 project after updating Project Creator. Owned framework
files are upgraded with backups; application files and customized framework code
retain the generator's normal preservation checks.

## Verification

[Native contracts](../tests/p4_framebuffer/README.md) exercise the production
requirements/validation implementation, Grasp ownership, failure cleanup and
SDK ABI checks. Actual ESP32-P4 SDK compilation and linking are separate from
these simulated capability and lifecycle tests. Display timing and PSRAM
bandwidth must be checked on the physical board.

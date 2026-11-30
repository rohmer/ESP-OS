# LVGL display setup

Open **LVGL > Board preset** in Project Creator, or select **Setup** beside the
LVGL display checkbox. Enable graphics to select the Full services profile.
Choose the panel, rotation, draw-buffer height and whether to use two buffers.
Draw buffers use internal RAM by default. Enable **Draw buffers in PSRAM** to
place the LVGL staging buffers in external RAM on a supported processor/module.
Settings are saved with the project and remembered between application launches.

On ESP targets using LVGL's builtin allocator, startup adds a bounded 512 KiB
widget memory budget when initialized PSRAM is available. Grasp owns one allocation
with `RequireExternal` and keeps it alive until after `lv_deinit()`, without an
internal RAM fallback. LVGL receives pools of 64 KiB or smaller to respect its
configured TLSF size limit. This memory is shared by the boot screen, application UI and
Wi-Fi setup widgets, independently of the draw-buffer checkbox and hardware
framebuffer. Targets without available PSRAM retain LVGL's existing allocator
capacity; if PSRAM is available but the pool allocation fails, startup reports
`ESP_ERR_NO_MEM`.

The presets are:

| Preset | Processor | Physical resolution | Rendering |
| --- | --- | --- | --- |
| Automatic | Selected processor | 1024 x 600 by default | Existing P4 port on ESP32-P4; custom callbacks on other processors |
| Custom display and touch port | Selected processor | Configurable | Application-provided DisplayPort callbacks |
| Elecrow CrowPanel Advanced 9-inch | ESP32-P4 | 1024 x 600 | Native MIPI DSI display and touch |
| Elecrow CrowPanel Advance 7-inch V1.3-V1.5 | ESP32-S3 | 800 x 480 | LovyanGFX RGB drawing with native ESP-IDF RGB scanout and GT911 touch |

Selecting an explicit Elecrow preset selects its processor and physical panel
size. Rotation changes the logical display area; a 90-degree rotation on the
7-inch panel gives an application area of 480 x 800. Panel timings continue to
use the physical 800 x 480 geometry.

## CrowPanel Advance 7-inch

This preset targets **ESP32-S3-WROOM-1-N16R8**, hardware revisions V1.3, V1.4 and
V1.5. Generated projects include the board port, pinned LovyanGFX 1.3.0 rendering
sources, 16 MiB flash layout, and 8 MiB octal PSRAM settings. The factory
application partition is 8 MiB. Native ESP-IDF builds use these settings.

Native Advance 7 builds use a 240 MHz CPU and performance optimization so the
initial LVGL refresh does not monopolize a core at debug-build speed. Normal
allocations above 1 KiB prefer PSRAM, with 32 KiB reserved for internal/DMA
requests. When Wi-Fi is enabled in YAML, SDK Wi-Fi/lwIP allocations prefer
PSRAM; its hardware buffers retain SDK placement requirements. The preset
keeps ten static RX buffers, six static TX buffers, and an RX Block Ack window
of six rather than increasing them to the SDK's larger PSRAM throughput
defaults. It preserves the selected trace history size. These memory settings
do not enable Wi-Fi in a project that has it disabled.

```yaml
lvgl:
  enabled: true
  board: crowpanel_advance_7_s3
  width: 800
  height: 480
  rotation: 0
  buffer_lines: 40
  double_buffer: true
  draw_buffers_in_psram: false
```

The selected board has a 768,000-byte (750 KiB) PSRAM RGB framebuffer allocated
through Grasp with DMA capability and at least 64-byte alignment. ESP-IDF borrows that
buffer through its public `user_fbs` API and manages scanout, cache synchronization
and internal DMA bounce buffers. The framework deletes the SDK panel before
releasing the framebuffer through Grasp; if panel deletion fails, the allocation
is retained while hardware may still use it.

The S3 adapter configures LovyanGFX's framebuffer destination as
`rgb565_nonswapped` for ESP-IDF's native RGB scanout. LovyanGFX's original
RGB bus instead compensates for its swapped framebuffer by exchanging the
eight-bit GPIO signal groups. Keep the native pin mapping and framebuffer
format together; input-only `setSwapBytes()` cannot fix typed RGB565 images
written to a destination with the wrong byte order.

By default its two 40-line RGB565 LVGL
draw buffers use 128,000 bytes (125 KiB) of internal RAM. Draw-buffer
memory is also allocated through Grasp. Smaller buffers or one buffer can reduce
internal RAM use.
With `draw_buffers_in_psram: true`, the same staging buffers are allocated through
Grasp from PSRAM instead. The RGB framebuffer, internal DMA bounce buffers,
hardware alignment and scanout policy remain separate from this draw-buffer
choice. PSRAM placement does not reduce draw-buffer size or silently fall back to
internal RAM when external allocation fails.

This caller-owned hardware-framebuffer integration applies to the CrowPanel
Advance 7 ESP32-S3 RGB port. The P4 port uses the ESP-OS
[caller-buffer DPI extension](p4-framebuffer.md) to allocate its hardware
framebuffer through Grasp with DMA capability and the driver's required alignment.
QEMU's fixed framebuffer is an emulated device memory window, rather than a
Grasp heap allocation.

Generated projects enable PSRAM initialization when this option is active.
Existing board presets retain their PSRAM mode, speed and wiring; custom ports
must supply SDK settings appropriate for their actual module. ESP-IDF 6.1
supports PSRAM on ESP32, ESP32-S2/S3/S31, ESP32-P4, ESP32-C5/C61 and ESP32-H4.
Selecting this option on other processors produces a configuration error.
The selection is saved while LVGL is disabled, without enabling PSRAM hardware.

For an authored UI with Wi-Fi and tracing, start with `buffer_lines: 16` and
`double_buffer: false`: the LVGL draw buffer then uses 25,600 internal bytes.
The native RGB driver also owns two internal 16,000-byte bounce buffers.
When also enabling SNTP and its daily sync worker, start with a 256-event trace
history to leave internal RAM for networking and task stacks:

```yaml
trace:
  enabled: true
  stream: true
  buffer_events: 256
```

Trace records must stay in internal RAM because scheduler/interrupt hooks use
them. Each record occupies 64 bytes: 256 events use 16 KiB, while 1,024 events
use 64 KiB. This project setting keeps tracing available and frees 48 KiB for
the display, Wi-Fi, SNTP, and application; the global trace default stays
unchanged. Increase history after measuring available internal RAM under load.

To check the board defaults with the installed SDK's actual Kconfig solver,
use its Python environment after configuring a native ESP32-S3 project:

```powershell
$env:ESPOS_KCONFIG_ENV = 'my_project/build/config.env'
python tests/python/test_crowpanel_sdk_defaults.py -v
```

Run from the ESPOS firmware directory. The checks cover builds with and without
the Wi-Fi component and preserve the selected 1,024-event trace capacity.

The wiring and timing come from Elecrow's revision-specific example:

| Signal | GPIOs / value |
| --- | --- |
| RGB blue, bits 0-4 | 21, 47, 48, 45, 38 |
| RGB green, bits 0-5 | 9, 10, 11, 12, 13, 14 |
| RGB red, bits 0-4 | 7, 17, 18, 3, 46 |
| DE / VSYNC / HSYNC / PCLK | 42 / 41 / 40 / 39 |
| Pixel clock | 16 MHz |
| Horizontal and vertical front porch / pulse / back porch | 8 / 4 / 8 |
| I2C0 SDA / SCL | 15 / 16, 400 kHz |
| Board controller / GT911 | 0x30 / 0x5D or 0x14 |
| Touch wake/reset GPIO | 1 |

Board startup probes both GT911 addresses before recovery, as the address
depends on the interrupt line at reset. If neither replies, it sends the board
controller's touch activation command, holds GPIO1 low for 120 ms, releases it,
waits 100 ms, then scans again. Three recovery attempts bound missing-device
startup; a detected controller is left running. The selected address is logged
as `GT911 touch ready at I2C address ...`. Backlight commands and I2C transactions
also have bounded retries/timeouts. The reserved display/touch pins cannot also be selected for
configured YAML I2C buses or FAT SD-card pins. One additional configured I2C bus
can use the remaining controller. Board control and touch use the ESP-IDF
I2C master API alongside the existing configured drivers.

## Generated initialization and callbacks

Application screens automatically fit the actual LVGL display in both Protobuf
and compiled C exports. The entire authored canvas scales uniformly, including
fonts, images, controls, keyboards and their touch targets. A 1024 x 600 design
on the 800 x 480 CrowPanel uses a 0.78125 scale, producing an approximately
800 x 469 canvas centered vertically. The remaining border uses the screen's
background color. The original design files and display driver resolution stay
unchanged.

The runtime recomputes the fit after screen changes, rotation and resolution
changes. It always uses the original dimensions, so repeated changes do not
accumulate scaling. Project-managed keyboards fit within that viewport and keep
the focused field visible. Manually placed keyboards scale with their screen.
The native boot and Wi-Fi setup screens already use the physical resolution.
Use display rotation for portrait/landscape orientation. Fitting measures the
untransformed canvas; put decorative rotation and scaling on child widgets
rather than the screen root. Custom root transform matrices are rejected.

Scaled rendering needs temporary pixel layers in addition to staging draw
buffers and widget storage. On ESP targets with initialized PSRAM, Grasp owns
these layers in PSRAM with `RequireExternal`; they are released when LVGL frees
them. This allocation is independent of **Draw buffers in PSRAM**. Renderer
tests with a 64 KiB LVGL allocator limit measured peak live layer storage of
268,568 bytes in landscape and 636,672 bytes in portrait, with no allocations
left after shutdown. Actual usage depends on screen contents and buffer height.

The exported build includes an audited LVGL 9.6 compatibility step for transformed
input coordinates and Unicode popup positioning. It generates source copies
inside the build directory, preserving the installed dependencies and recording
their hashes in `scaling-input-compat/manifest.json`. Upgrading LVGL requires
reviewing these version-checked adapters.

The implementation is in `Keyboard/CrowPanelAdvance7DisplayEsp.cpp`:

- `configure_boot_display()` allocates draw buffers, starts the controller and
  panel, and registers the RGB565 partial display with LVGL.
- `my_display_flush()` transfers the requested rectangle using LovyanGFX and
  calls `lv_display_flush_ready()` when the transfer is complete.
- `configure_display_input()` attaches the GT911 pointer input after the early
  boot display is available.
- `my_touchpad_read()` reports pressed/released state and physical coordinates.
  LVGL applies the selected display rotation to pointer input.
- `configure_board_display()` provides the combined display/input setup hook.

The shared ESP-OS UI runtime calls `lv_init()`, installs the millisecond tick
callback, creates the display with the generated geometry, and runs
`lv_timer_handler()` on its existing UI task. This also preserves the live boot
screen and the handoff to an authored UI or the keyboard. Application code does
not need a second initialization loop.

## Custom ports

Use `Keyboard/include/espos_keyboard/DisplayPort.h` as the application interface.
`Keyboard/CustomDisplayEsp.cpp` supplies weak defaults; custom code can provide
strong implementations of `configure_boot_display()` and
`configure_display_input()`, or the combined `configure_board_display()` hook.
Register your buffers, flush and touch callbacks on the supplied display.

`generated/espos_lvgl_config.h` contains the selected geometry, rotation,
buffer height, buffering mode and effective board. Keep custom panel timings
in the board driver and use these settings for its LVGL buffers. The shared UI
runtime manages the LVGL task and tick callback.

QEMU uses a separate virtual display configuration. Physical Elecrow pins,
controller initialization and LovyanGFX are excluded from the derived QEMU
display path; the hardware project settings remain intact.

## Sources

- [Elecrow V1.3-V1.5 LVGL example](https://github.com/Elecrow-RD/CrowPanel-Advance-7-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480/blob/85a6f878843aaf18f7c00df2af95876867b4cb38/example/V1.3_and_V1.4_and_V1.5/Arduino/lesson-03/BigInch_LVGL/BigInch_LVGL.ino)
- [Elecrow panel and touch configuration](https://github.com/Elecrow-RD/CrowPanel-Advance-7-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480/blob/85a6f878843aaf18f7c00df2af95876867b4cb38/example/V1.3_and_V1.4_and_V1.5/Arduino/lesson-03/BigInch_LVGL/LovyanGFX_Driver.h)
- [Pinned LovyanGFX source and license](https://github.com/lovyan03/LovyanGFX/tree/dd228d15a03900ce658fd62e120dc7cc489915dd)
- [Bundled component and provenance](../components/lovyangfx/README.md)

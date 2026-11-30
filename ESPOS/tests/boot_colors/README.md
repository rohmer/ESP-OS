# Boot color rendering contract

This regression generates `espos_boot_screen.h` through the production YAML
boot-settings parser/header generator, then renders the production boot overlay
using the existing desktop LVGL 9.6 software renderer and an RGB565 offscreen
display. It captures the actual flushed pixels; LVGL and its drawing API are
not mocked. The native scheduling headers are compile-time stubs only.

It checks the default background `#091722` becomes RGB565 word `0x08A4`, with
little-endian bytes `A4 08`. Pure red, green and blue must render as `F800`,
`07E0` and `001F`. The complete screen is checked for each solid fill, and
`boot-rgb565.bmp` captures the rendered default boot overlay in the build
directory.

The production P4 `ScopedRgb565ByteSwap` helper then converts those actual
rendered pixels to the board's transfer order: default background bytes
`08 A4`, red `F8 00`, green `07 E0` and blue `00 1F`. It must restore every
source byte when the synchronous copy scope ends. Additional cases cover odd
addresses/widths, padded rows, untouched guard bytes, invalid dimensions and
overflow, all four software rotations using real `lv_draw_rotate`, and source
restoration when a simulated synchronous copy reports an error.

```powershell
cmake -S tests/boot_colors -B build-boot-color-tests
cmake --build build-boot-color-tests --config Release
ctest --test-dir build-boot-color-tests -C Release --output-on-failure
```

The test reuses the existing MSVC desktop LVGL/SDL3 build produced by the UI
Creator bundle workflow. It opens no window and accesses no hardware or running
QEMU session. It exercises the P4 port's actual conversion helper but does not
drive the MIPI bridge. Physical colors and panel wire order still require a
check on the actual display.

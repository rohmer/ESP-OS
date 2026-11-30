# LVGL draw-buffer placement contracts

These native tests exercise the firmware's shared allocation request against
the actual Grasp ESP32 backend and its instrumented heap-capability fake. They
cover the missing-setting default, explicit internal RAM and explicit PSRAM;
both buffers must be 64-byte aligned in the requested region. Exhausted internal
RAM, exhausted PSRAM and uninitialized/missing PSRAM fail without crossing to
the other region. The fake deliberately rejects DMA from external memory.

```powershell
cmake -S tests/display_buffers -B build-display-buffer-tests
cmake --build build-display-buffer-tests --config Release
ctest --test-dir build-display-buffer-tests -C Release --output-on-failure
```

This does not initialize a physical panel, alter a running application, or
measure PSRAM bandwidth/refresh performance. Hardware timing remains a separate
board check.

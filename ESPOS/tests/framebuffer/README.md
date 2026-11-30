# RGB framebuffer ownership contracts

These native tests compile the production `RgbFramebuffer` lifecycle helper
and the real Grasp ESP32 allocation backend. The instrumented SDK fake models
ESP-IDF 6.1.1's RGB `user_fbs` borrowing contract and an ESP32-S3 heap that
supports DMA from PSRAM. Existing Grasp test instrumentation supplies the heap
records; the local adapter adds external DMA and lifecycle ordering checks.

The suite checks strict external/DMA placement, 64-byte alignment, cleared
pixels, one-framebuffer registration, idempotent startup/release, independent
owners, allocation failure, missing PSRAM, invalid caller configuration,
RGB565 geometry/size validation and overflow,
constructor/getter/reset/init failures and mismatched driver registration.
It verifies successful SDK deletion precedes Grasp release. Failed SDK deletion
must preserve the handle and allocation, mark the owner unready, reject restart
and permit later cleanup; destruction cannot free memory still borrowed by DMA.

```powershell
cmake -S tests/framebuffer -B build-framebuffer-tests
cmake --build build-framebuffer-tests --config Release
ctest --test-dir build-framebuffer-tests -C Release --output-on-failure
```

This suite does not emulate pixel timing, cache coherency, interrupt scheduling
or physical PSRAM throughput. ESP-IDF owns its RGB panel handle, internal DMA
bounce buffers and descriptors; Grasp owns only the supplied framebuffer. P4's
DPI driver uses a different ownership contract and is outside this RGB suite.

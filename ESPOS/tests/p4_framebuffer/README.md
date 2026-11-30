# ESP32-P4 borrowed framebuffer tests

The native suite compiles the production `BorrowedBuffers.c` validator as C11,
the production `DpiFramebuffer` owner as C++20 and Grasp's real ESP32 allocation
backend. SDK fakes model DMA-accessible PSRAM, allocation failures, panel
borrowing and fallible teardown. The actual hardware DPI driver is not replaced
with a fake copy or claimed to execute in these tests.

Coverage includes:

- Geometry, pixel depth, 64-bit transfer length and bridge-register limits;
  padded allocation requirements; cache/MSPI alignment and query errors.
- Null, short, unaligned, non-DMA, internal, overflowing, overlapping and
  out-of-region buffers; one to three disjoint caller buffers.
- Grasp allocation and zeroing, strict external DMA placement, missing/exhausted
  PSRAM, production validation before SDK creation, framebuffer identity and
  board reset/setup before DPI initialization. The raw DPI panel has no reset
  operation; board setup provides it through the owner's callback.
- Factory/getter/board setup/init errors, failed creation with a recovery
  handle, deletion failure, retained lifetimes, retry and idempotence. Successful
  SDK deletion must precede Grasp release; failed deletion cannot free borrowed
  storage or make a retry appear ready.
- The production component's CMake registration and private SDK ABI guard:
  accept the pinned LF/CRLF header, reject changed contents with the expected
  diagnostic, and register an empty component during non-P4 discovery.

```powershell
cmake -S tests/p4_framebuffer -B build-p4-framebuffer-tests
cmake --build build-p4-framebuffer-tests --config Release
ctest --test-dir build-p4-framebuffer-tests -C Release --output-on-failure
```

Assertions remain enabled in Release. SDK fixtures and build outputs stay in
the chosen build directory; tests do not edit an installed SDK or contact a
board, serial port or running QEMU session.

The full `espos_lcd_panel_dpi.c` hardware fork must also be compiled and linked
against the pinned ESP-IDF 6.1.1 for ESP32-P4. Native ownership tests and CMake
guard checks do not substitute for that build. Physical refresh timing, DMA
interrupt races, cache coherency and PSRAM bandwidth require a board test.

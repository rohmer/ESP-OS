# nlohmann/json migration validation — 2026-11-26

The optional ArduinoJson adapter and fake parser tests were replaced with the
pinned, unmodified **nlohmann/json 3.12.0** header and real parser/serializer
workloads. Grasp's core does not include the optional JSON header.

| Final run | Completed result |
| --- | --- |
| Windows x64 MSVC 14.44, C++20 Release, assertions enabled | **47/47 native CTests passed** |
| Linux GCC 15, C++20 with ASan and UBSan | **47/47 native CTests passed**, no sanitizer failures |
| Desktop consumer using only public `grasp::grasp` CMake dependency | **1/1 CTest passed**, real JSON parse/dump round trip |
| ESP-IDF 6.1.0, ESP32-S3 QEMU, PSRAM enabled | **1,796 firmware checks passed**, `GRASP_JSON_OK external=1` |
| ESP-IDF 6.1.0, ESP32-S3 QEMU, PSRAM disabled | **1,785 firmware checks passed**, `GRASP_JSON_OK external=0` |

The final native builds were configured afresh. The SDK runs used the local
PlatformIO `framework-espidf` 6.1.0 source with Espressif's installed Python and
GCC toolchain. The S3 test-board preset explicitly selects quad PSRAM at 40 MHz;
the negative run applies the no-PSRAM overlay last. Every QEMU child was stopped
by its owning runner. Physical PSRAM timing, DMA and cache-disabled safety are
outside this emulator validation.

## JSON behavior and allocation policy

Real JSON tests cover nested objects/arrays, Unicode escapes, booleans, nulls,
numeric boundaries, ordinary `std::string` object keys, copies/moves, binary
storage, dump output and syntax rejection. Controlled ESP heap tests inspect
DOM/key/string/array/binary/output placement for Internal, PreferExternal,
RequireExternal and internal fallback policies. Every Grasp allocation in a
representative parse is failed in turn to check cleanup.

A focused regression reproduced nlohmann 3.12's foreign-binary conversion as an
array. The adapter's ADL overload preserves binary bytes and optional subtype
while copying into destination storage; the vendor header remains unchanged.
Tests cover **24 source/destination pairs**: all 16 placement-policy pairs plus
native `nlohmann::json` in both directions for all four policies. Each pair
exercises copy/move construction and assignment, including nested binary,
absent subtype, empty data and the UINT64_MAX subtype. They verify destination
placement, independent ownership and cleanup. Conversion failure is injected
at each destination allocation; the source and an existing destination remain
unchanged and no partial allocation survives. The SDK workload also exercises
Internal/PreferExternal/native JSON binary conversions and region checks.

Exception-enabled allocator failure throws `std::bad_alloc`. The
exceptions-disabled build verifies valid parsing, syntax rejection through
`parse(..., nullptr, false)`, and the required abort on unavailable storage.
OOM cleanup checks cover parsing and conversion; other upstream APIs retain
their upstream exception and ownership contracts. Vendor parser scratch
buffers and exception text use nlohmann's standard allocations. The adapter
controls JSON-owned DOM, strings, binary and dump output.

The existing raw-allocation, ownership, FreeRTOS, diagnostics and stress cases
remain part of the 47-test suites. Two intentional older test operations were
made GCC-15-compatible: exact self-move statements have narrow diagnostic
annotations, and the PMR SIZE_MAX death test supplies runtime input rather than
violating a compiler allocation-size attribute at compile time.

## Retained evidence

Paths below are relative to the workspace root:

- `build/grasp-json-final-msvc.log` and `build/grasp-json-final-msvc/results.xml`
- `build/grasp-json-final-linux.log` and `build/grasp-json-final-linux/results.xml`
- `build/grasp-json-final-example.log` and `build/grasp-json-final-example/results.xml`
- `build/grasp-json-final-sdk.log` and `build/grasp-json-final-sdk/qemu.log`
- `build/grasp-json-final-sdk-no-psram.log` and `build/grasp-json-final-sdk-no-psram/qemu.log`

See [README.md](README.md) for native/sanitizer commands and
[firmware/README.md](firmware/README.md) for SDK/QEMU commands.

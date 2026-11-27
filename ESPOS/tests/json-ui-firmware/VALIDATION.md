# Grasp JSON firmware integration validation

Observed on Windows on 2026-11-26 with ESP-IDF 6.1.0, the installed
Xtensa ESP GCC 15.2.0 toolchain, C++20 and the bundled ESP32-S3 QEMU runtime.
The SDK source came from `.platformio/packages/framework-espidf`; no deleted
`C:/esp` SDK installation was required.

Both final firmware images compiled and linked all 28 actual shared UI
serializer `.cpp` files, including XML support, plus `Runtime.cpp` and
`Validation.cpp`. They linked the real Grasp, LVGL 9.6 and active
AdvancedKeyboard components. The standalone ESP32 UI wrapper
`Runtime/esp32/src/lvgl_pb_esp32.cpp` also passed a syntax check with the actual
SDK compiler and the device specialization.

| Final QEMU image | Checks | Actual SDK address checks | Result |
| --- | ---: | ---: | --- |
| PSRAM enabled | 35,444 | 11,784 | Pass; JSON storage is external |
| PSRAM disabled | 4,720 | 1,545 | Pass; internal RAM fallback, no external heap |

The address checks cover object and array storage, map nodes and keys, Unicode
text, binary storage, serialized JSON strings, and string variable values.
Parsing, mutation, deep copies and serialization all retain the selected
placement. Syntax rejection and truncated Protobuf input are also checked.

Both images round-trip keyboard records for English, Spanish, French, German
and Greek without changing Unicode data. Both reproduce byte-identical compact
and legacy Protobuf, XML and JSON output from the ordinary desktop
nlohmann/json reference, including compressed defaults, escaped property paths,
signed and unsigned integer limits and binary values. Each image loads a small
generated UI, updates string variables and history, and destroys the runtime
three times. Final SDK heap-integrity checks pass.

The PSRAM image additionally decodes, loads and destroys the existing
`my_espos/components/GeneratedUI/project.pb`: 88,706 bytes, one screen and 29
objects. Its SHA-256 remains
`85525115f97f212c861dc3ede14bf1900f32daf64c14ff5a2954081ef481aa5b`.
The compatibility test reads that payload without changing the user project,
editable design or application. A separate earlier successful run used full
style records in the small fixture and passed 36,899 checks and 12,269 address
checks; its transcript is retained separately.

Retained evidence, relative to the workspace root:

- `build/json-ui-sdk-contract-build.log`
- `build/json-ui-sdk-contract/qemu.log`
- `build/json-ui-sdk-contract/qemu-full-style.log`
- `build/json-ui-sdk-contract-no-psram-build.log`
- `build/json-ui-sdk-contract-no-psram/qemu.log`
- `build/json-ui-sdk-contract-standalone-wrapper.log`
- `build/json-ui-sdk-contract/results.json`

The comprehensive images use the test-only 3 MiB application partition from
`partitions.csv`. This is unrelated to a generated application's partition
layout. The final SDK size checks pass for both images.

Reproduction instructions and the native wire-fixture source are described in
[README.md](README.md). These are emulated SDK integration results, not physical
board latency or RAM benchmarks. The tests create LVGL objects without a
physical display or touch driver. Grasp controls the JSON DOM and its owned
buffers; nlohmann/json private work areas, exception text, LVGL allocations and
unrelated runtime storage retain their existing allocator contracts.

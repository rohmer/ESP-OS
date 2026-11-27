# Validation record — 2026-11-25

This records completed runs. See [README.md](README.md) for commands and the
difference between the host kernel model and actual ESP-IDF execution.

| Run | Result |
| --- | --- |
| Windows x64 MSVC 14.44, Release with assertions active | **11/11 CTest cases passed** |
| Ubuntu/WSL, GCC 15.2, ASan + UBSan | **11/11 CTest cases passed**, no sanitizer findings |
| Generated dependency DAGs | **48 branched/shuffled graphs**, two complete boot/shutdown cycles each, exact reverse cleanup and no new Grasp allocation attempts during execution |
| Concurrent controls | **40 instances**, each with four control threads racing shutdown; all tasks joined, no retired-handle notifications |
| Fault injection | **8 initial allocation stages**, registration/observer failures, exact empty live-allocation maps |
| Expected termination | **3 cases passed**: worker destruction and exceptions-disabled init/registration OOM |
| ESP32-S3 QEMU, ESP-IDF 6.1 | **412 firmware checks passed**, actual FreeRTOS/timers/Grasp backend |
| Real firmware ownership stress | **20 cycles passed**, heap guard and integrity checks |
| ESP32-P4 firmware | **Compiled and linked successfully** |
| Canonical ESP-IDF example | Full S3/P4 builds and S3 QEMU passed; two boots, successful end, 6,160-byte saved stack margin in the recorded run |
| Normal Project Creator generated minimal S3 application | Export/hash checks, SDK build and QEMU graph/control/cron/application-ready smoke passed; Vault remained unlinked |

Native reports are under `ESPOS/build/aspect-native`, including `results.xml`
and `Testing/Temporary/LastTest.log`. The native runner log is
`ESPOS/build/aspect-native-final.log`. Firmware reports are under
`ESPOS/build/aspect-qa-esp32s3` and `ESPOS/build/aspect-qa-esp32p4`.

Linux reports are `ESPOS/build/aspect-linux-asan/results.xml` and
`runner-fixed.log` there. The strict GCC build caught two misleading-indentation
warnings in test-port code; those statements were split without changing their
behavior or disabling warnings, then the full instrumented suite passed.
Canonical-example logs are under `ESPOS/build/aspect-example-esp32s3` and
`ESPOS/build/aspect-example-esp32p4`. Generated-project logs are under workspace
`build/aspect-generation-qa`.

The owned S3 emulator was stopped after its completion sentinel. Its 100 Hz
tick validates that sub-tick configured waits block rather than busy-spin.
P4 compilation is not a physical-board runtime claim. Physical timing,
peripheral behavior and PSRAM electrical properties remain outside this record.

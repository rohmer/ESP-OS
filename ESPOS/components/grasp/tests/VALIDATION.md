# Validation record — 2026-11-25

This records completed runs, rather than treating available test options as
evidence that they were executed. See [README.md](README.md) to reproduce them.

| Run | Result |
| --- | --- |
| Native C++20, Windows x64 MSVC 14.44, Release with assertions active | **44/44 CTest cases passed** |
| Raw allocation adversarial, fake ESP with executable heap | **2,270,253 checks passed** |
| Raw allocation adversarial, fake ESP without executable heap | **2,270,249 checks passed** |
| Generic FreeRTOS adversarial | **42,171 checks passed** |
| Fake ESP FreeRTOS adversarial | **46,416 checks passed** |
| Concurrent buffer/diagnostics stress | **8 threads; 20,000 lifecycle steps; 60,000 exactly accounted allocation attempts** |
| Desktop consumer example using `grasp::grasp` CMake target | **1/1 CTest passed** |
| ESP-IDF 6.1, ESP32-S3 QEMU, PSRAM enabled | **1,753 firmware checks passed**, external placement verified |
| ESP-IDF 6.1, ESP32-S3 QEMU, PSRAM disabled | **1,753 firmware checks passed**, internal fallback verified |
| ESP32-P4 firmware | **Compiled and linked successfully** |
| Migrated CrowPanel P4 and QEMU S3 display sources | **Syntax compilation passed** against SDK/LVGL headers |
| Project Creator export and QEMU preparation policy tests | **2/2 CTest passed** |
| Fresh Project Creator minimal export, ESP32-S3 build and QEMU boot | **Passed**: core-0 priority-20 cron startup, Grasp allocation/write/free and application-ready marker |

The native runner itself was executed through `tests/run_native.ps1`, including
configure/build/CTest. The six death-test cases require the expected call-site
marker and an abort exit code. Each S3 firmware run includes 500 buffer cycles,
10 actual task creation/deletion cycles, pinned and unpinned task creation,
queues/synchronization objects, heap-integrity checks and rejection of a
one-byte task stack before kernel creation. The full native suite was rerun
after this final stack-safety fix and passed 44/44 again; the native runner's
`results.xml` records the final JUnit result. QEMU child processes
were stopped by their owning runner.

Local logs/build output are under `ESPOS/build/grasp-native`,
`ESPOS/build/grasp-example-native`, `ESPOS/build/grasp-qa-s3`,
`ESPOS/build/grasp-qa-esp32s3-no-psram` and
`ESPOS/build/grasp-qa-esp32p4`. These directories are not source-package content.
Generated-project logs are under workspace `build/grasp-generation-qa`.

ASan/UBSan modes are provided for GCC/Clang; they were not run in this Windows
MSVC validation. Physical-board DMA transfers, cache-off ISR behavior and PSRAM
electrical/timing behavior have not been validated by these emulator runs.

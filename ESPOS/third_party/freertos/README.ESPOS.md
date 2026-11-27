# Bundled FreeRTOS for ESPOS

This directory contains the unmodified FreeRTOS component from Espressif
ESP-IDF **v6.1**, commit
`fff9895c82d744c7237be8847347bdd1b07c6643`. ESPOS registers this directory as
its `freertos` component, overriding the SDK copy. Only one kernel is linked.

## Local source baseline

The complete buildable component is stored here as regular source files in
the ESPOS firmware tree. It is part of the package and can be copied with the
project to another machine. The kernel files, headers and ports are available
directly at these paths:

```text
ESPOS/third_party/freertos/
  FreeRTOS-Kernel/
    tasks.c, queue.c, list.c, timers.c, event_groups.c, stream_buffer.c
    include/freertos/              Public kernel headers
    portable/xtensa/               ESP32-S3 port
    portable/riscv/                ESP32-P4 port
  config/                         IDF kernel configuration integration
  esp_additions/                  ESP-IDF additions
  heap_idf.c, app_startup.c        Heap/startup integration
  FreeRTOS-Kernel-SMP/             Optional alternative supplied by IDF
  UPSTREAM.json                   Original source hashes and version
```

The outer workspace also contains a folder named `ESPOS`: the path above is
relative to that workspace. In `CorpusWorkbench.sln`, browse **Firmware →
FreeRTOS** to open these same files. Firmware compilation continues through
ESP-IDF/CMake.

This is the standard baseline for ESPOS kernel development. Intentional source
changes here are compiled by the firmware build. Keep `UPSTREAM.json` as the
original-source record and document local patches when making them.
`vendor.py --check` reports differences from the original baseline; it is a
manual integrity check, not a restriction on building edited kernel code.
`--fetch` refuses to overwrite local changes. Use `sdkconfig` for ordinary
configuration options before changing kernel implementation code.

The normal implementation is **FreeRTOS 10.5.1 with ESP-IDF modifications**.
It includes the matching Xtensa and RISC-V ports, ESP startup/heap integration,
configuration, and linker fragments needed by ESP32-S3 and ESP32-P4. The
optional upstream-SMP implementation supplied by that same SDK is retained
for source completeness; it is not selected by the minimal ESPOS profile.

These sources depend on ESP-IDF's HAL, heap, startup and other internal APIs.
Use them with ESP-IDF **6.1.x**, rather than as a standalone desktop kernel or
with an arbitrary SDK version. The application must not start a second kernel
or call `vTaskStartScheduler()`; ESP-IDF starts the scheduler before `app_main`.
Kernel settings continue to use ESP-IDF's `sdkconfig`/`menuconfig` mechanism.

Source origin:

- [Pinned ESP-IDF component](https://github.com/espressif/esp-idf/tree/fff9895c82d744c7237be8847347bdd1b07c6643/components/freertos)
- [ESP-IDF FreeRTOS documentation](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/system/freertos.html)

`UPSTREAM.json` records the exact Git tree and Git blob IDs, SHA-256 hashes,
and byte sizes of every bundled upstream file. Upstream source bytes are not
modified. Only `test_apps/` is omitted; examples and test applications are not
needed to build this component.

Verify the packaged source offline from the ESPOS firmware directory:

```powershell
python -B third_party/freertos/vendor.py --check
```

To reproduce this same pinned download, use `--fetch`. It downloads directly
from the official `espressif/esp-idf` repository, checks Git blob hashes before
writing files, and refuses to overwrite changed local source. Normal firmware
builds use the already bundled source and do not need a network connection.

The kernel's MIT license is in `FreeRTOS-Kernel/LICENSE.md` and in the source
headers. ESP-IDF-specific source retains its original SPDX notices. The SDK's
Apache 2.0 license is included as `LICENSE.IDF-APACHE-2.0.txt`.

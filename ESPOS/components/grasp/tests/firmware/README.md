# ESP-IDF firmware contracts

This isolated firmware uses the actual ESP heap and FreeRTOS APIs. It checks
default and 64-byte alignment, calloc, grow/failure preservation, DMA-compatible
internal storage, PSRAM placement, Buffer ownership, STL/PMR storage, 500 buffer
lifecycles, queues/semaphores/mutexes, rejection of an undersized task stack,
and 10 task creation/deletion cycles including unpinned execution and core 1
when the target has two cores. Assertions remain active regardless of
the SDK's assertion setting. The real nlohmann/json parser also checks nested
object/array/string/binary and serialization placement, Unicode and malformed
syntax, copying and moving, strict PSRAM when present and internal fallback
when absent. It emits `GRASP_JSON_OK` after those checks. Advanced allocation
counters and heap integrity
are checked before the completion sentinel `GRASP_FIRMWARE_DONE` is printed.

Activate ESP-IDF 6.1's environment first. From the ESPOS repository root:

```powershell
python ESPOS/components/grasp/tests/run_firmware.py
python ESPOS/components/grasp/tests/run_firmware.py --no-psram
python ESPOS/components/grasp/tests/run_firmware.py --target esp32p4 --build-only
```

Build products and QEMU logs go to separate directories under `ESPOS/build`.
Use `--build-dir <path>` to choose another directory. The target-specific
`sdkconfig.defaults.esp32s3` explicitly enables quad PSRAM at 40 MHz, so a fresh
build does not depend on an old cached setting. The second command loads
`CONFIG_SPIRAM=n` last and requires the
internal fallback behavior. The bundled Windows ESP32 QEMU must be installed
under `ESPOS/tools/qemu/windows-x64/qemu`. Runtime verification is bounded to
45 seconds (change with `--timeout`) and stops only the process it started.

The ordinary SDK command is also supported from this directory:

```powershell
idf.py -DIDF_TARGET=esp32s3 build
```

For hardware, build with the board's actual PSRAM settings before flashing.
These QEMU checks exercise capability selection and SDK bookkeeping; they do
not validate peripheral DMA transfers, cache-off/ISR execution, physical RAM
timing, or electrical behavior. P4 is compile checked and has no QEMU runtime
claim here. Native JSON tests additionally inject individual allocation
failures and check no-exceptions OOM termination against the real vendor header.

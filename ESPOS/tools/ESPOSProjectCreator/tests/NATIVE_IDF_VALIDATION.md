# Native ESP-IDF validation

Validated on Windows on 2026-11-27 with official ESP-IDF **6.1.1** at
`E:/esp/v6.1.1/esp-idf`, its native Python environment, GCC 15.2, CMake and
Ninja. No PlatformIO or pioarduino executable, package directory or environment
was used by the native SDK checks.

- Ten host suites passed for settings, native build/upload command planning,
  SDK discovery, QEMU routing/preparation, the UI Designer and display/storage
  configuration. SDK discovery also covers nested installer paths and EIM
  Python environments for 6.1 patch releases.
- Ten generator suites passed for native-only exports, migration, locked IDE
  directories, rollback, LVGL, FAT, startup, boot branding, SNTP, native drivers
  and Grasp JSON. Legacy fixtures are inert `.fixture` data. Migration backs up
  exact owned/stock integration files and the complete old build cache while
  preserving authored code, custom rules and QEMU state.
- The normal Project Creator executable passed its headless UI interaction and
  generation checks. Generated metadata declares `build_system: "esp-idf"`;
  obsolete backend files and controls are absent.
- The normal GUI built a Full ESP32-S3/LVGL project through native CMake and
  Ninja, then booted it in QEMU. The guest reported
  `ESP_QEMU_KEYBOARD_READY: 800x480`, the viewer reported `QEMU_VIEWER_READY`,
  and Aspect completed startup. The independent AdvancedKeyboard checkout
  stayed at its pinned revision with no hardlinks or local edits.
- ESP32-P4 Minimal and Full builds also passed through the normal GUI with
  the native RISC-V toolchain and ESP-IDF 6.1.1. The Full check disabled LVGL
  and Wi-Fi and compiled the prediction/ngram libraries with the pinned
  AdvancedKeyboard dependency. Existing CrowPanel flash/revision defaults
  were retained. No firmware source or SDK overrides were required.
- A separate native Creator export linked firmware and generated a **524288
  byte** FAT image at **0x110000**. Both `flasher_args.json` and `flash_args`
  included it. Editing a host file and running an ordinary second build
  regenerated the image with the new payload and without the old payload.
  The host directory and nested filename include spaces.

The QEMU check used a private offline LVGL 9.6 source copy. That copy omits
optional examples/demos, so those features were disabled only in its derived
test SDK configuration. Production exports retain the normal full-release LVGL
dependency. These baseline checks used isolated projects, performed no hardware
upload and did not control any user QEMU session.

Local evidence is recorded under `build/native-idf-only-20261127143947`,
`build/native-idf-fat-6.1.1-20261127`, and the Creator build directory's
`native-idf-focused-results.xml` / `native-idf-generator-results.xml`.

Run host checks with CTest in the Project Creator build directory. The
[native FAT export harness](fat_storage_sdk/README.md) documents the real SDK
image/build check. See the [Project Creator guide](../README.md) for native
build, upload, SDK selection and migration instructions.

## CrowPanel hardware deployment

On 2026-11-27, built and flashed the existing `my_espos` authored UI to the
attached ESP32-S3 CrowPanel on COM3 with native ESP-IDF 6.1.1. The board reported
16 MiB flash and 8 MiB octal PSRAM. The working configuration uses the Advance
7-inch port at 800 x 480, 240 MHz, compiler performance optimization, one 16-line
draw buffer, PSRAM-first networking, and a 256-event internal trace history.
Wi-Fi, tracing, SNTP and daily synchronization scheduling remain enabled.

The firmware reached full startup at 8.655 seconds and completed the boot-screen
handoff at 8.865 seconds. RGB, GT911 at address 0x5D, the authored UI, setup AP,
HTTP portal, cron and SNTP worker all initialized. Time synchronization was
explicitly deferred because the setup AP did not provide an internet connection.
The 90-second serial capture contained 20,754 trace event lines and no errors,
panics, watchdog warnings or software resets. Display appearance and actual
finger interaction still require physical observation.

The deployment also verified the SDK 6.1.1 Wi-Fi linker-fragment compatibility
fix, bounded GT911 discovery/wake recovery, and the optimized Aspect container
reset. Six linker tests, two real SDK Kconfig tests, the touch packet/discovery
suite and all eleven Aspect native suites passed. Authored UI files and QEMU
state were unchanged, and the original complete 16 MiB flash was backed up.

Local deployment evidence and the backup are under
`build/crowpanel-com3-20261127-161815`; `result.json` records firmware hashes,
startup markers and preservation checks. Project Creator remembers the working
hardware settings, including COM3 and the smaller trace history.

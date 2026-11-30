# Startup validation

The subsequent graphical boot feature has a separate
[validation record](BOOT_SCREEN_VALIDATION.md). Results below describe the initial
Aspect integration, before the early display/progress phase was added.

Observed on Windows on 2026-11-26 (America/New_York), using ESP-IDF 6.1.0,
Espressif GCC 15.2.0, MSVC and the bundled Espressif ESP32-S3 emulator.

| Check | Observed result |
| --- | --- |
| Production startup graph + actual Aspect host port | 10/10 cases pass, including 64 profile/feature selections, pending/error gates, pause, timeout, restart, extension nodes and retained-resource cleanup |
| Production hardware/QEMU/authored-UI adapters | 4/4 pass |
| Production Wi-Fi adapter with explicit SDK events | 7/7 pass |
| Generated sensor code + production configuration runtime | 8/8 pass |
| Managed benchmark lifecycle | 5/5 pass |
| Combined startup native suite | **34/34 pass** |
| Additional cron boot, trace wrapper/recorder and generated FAT contracts | 4/4, 4/4 and 3/3 pass respectively |
| Python configuration tests | 35 configuration tests and 24 FAT tests run successfully; one FAT symlink case skipped on Windows |
| Normal Project Creator regression | **4/4 pass**, including startup exports, pristine/owned upgrades, preserved application/UI assets and rejected incompatible custom wiring |
| Real SDK production applications | **10/10 builds pass**: eight feature cases plus two default-main-stack variants |
| Real SDK benchmark feature branches | Production benchmark and main startup compile to SDK objects; zero-hash fixture is compile-only |
| Owned QEMU runtime cases | **8/8 expected outcomes**: seven ready boots and one required-storage failure |

The native graph tests run the real Aspect implementation and production
`main/StartupPlan.cpp`. UI/Wi-Fi tests compile their real adapter sources, while
sensor tests generate and compile the actual configuration source. Explicit
fakes model hardware events and failures; they are not physical-board tests.

The QEMU application runs cover:

- Minimal: SDK â†’ core-0 cron â†’ application readiness.
- Full headless: SDK â†’ cron â†’ configured drivers â†’ external-trie policy â†’ application.
- Full graphical: real LVGL and virtual keyboard become ready before application.
- Tracing: capture and console streaming become ready before application.
- FAT: a native host-built content image mounts before application readiness.
- Unformatted FAT: startup fails, media is not formatted, and application readiness
  is never emitted. This negative outcome is the passing test expectation.

The remaining SDK cases build the actual S3 Wi-Fi stack/adapter and the P4
CrowPanel LVGL/display/touch path. No physical device was flashed. Radio
association, LCD/touch wiring and selected sensor hardware remain board checks.

## Scope and configuration

[The firmware runner guide](FIRMWARE.md) records commands, isolated configuration,
SDK dependency-lock handling, the byte-identical local LVGL source copy and its
empty example/demo directory scaffolding. The test flash layout has an 8 MiB
flash and 5 MiB application slot. Full graphical binaries are 1,117,552 bytes
(S3) and 1,209,616 bytes (P4): both fit a 2 MiB slot, exceeding the legacy 1 MiB
NGTR-only slot. The standard CrowPanel layout has a 2 MiB application slot;
Project Creator's private graphical QEMU layout has a 4 MiB slot. Tests do not
claim that graphical images fit a custom 1 MiB application partition.

The original eight SDK fixtures used an explicit 8 KiB SDK-main stack. Two fresh
Minimal and Full graphical builds then passed QEMU with the unmodified SDK
**3,584-byte default main stack**, no explicit override, and stack canary checking
enabled. Both reached readiness without overflow/panic. The Aspect worker has
its own internal 8/16 KiB stack. No production stack default was changed. Root
application YAML and the pre-test dependency lock are unchanged. Source/header/object
freshness checks found no stale critical production objects. Every emulator
launched for these checks was stopped by its owning runner.

The normal Project Creator executable was rebuilt at
`ESPOS/build/project-creator/bin/ESPOSProjectCreator.exe`. User projects,
settings and running user processes were preserved. New startup sources and
known pristine/owned integration files are upgraded with backups; custom
application entry points retain their explicit legacy/managed behavior.

## Evidence

Paths are relative to the workspace root:

- `build/peripherals-native` belongs to the earlier peripheral-driver suite;
  the startup results are `build/startup-native/results.xml` and
  `build/startup-native.log`.
- `build/startup-services-{native,python,sdk,qemu}.log` and
  `build/startup-trace-sdk/qemu-startup-lifecycle.log`.
- `build/startup-sdk-validation.json`, `build/startup-sdk-default-stack-validation.json` and
  `build/startup-sdk-CASE/startup-results.json` / `qemu.log`.
- `build/startup-benchmark-sdk/results.json` and SDK object files.
- `build/startup-creator-ui-proof.json`, `build/startup-creator-ui-build.log`
  and `ESPOS/build/project-creator/startup-results.xml`.

These records separate native failure contracts, SDK compilation, emulator
execution and physical-board limitations. See [README.md](README.md) for native
reproduction and [startup.md](../../docs/startup.md) for runtime contracts.

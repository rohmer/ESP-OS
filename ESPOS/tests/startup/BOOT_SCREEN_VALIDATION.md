# Graphical boot validation

The later [appearance configuration](BOOT_SCREEN_CONFIGURATION_VALIDATION.md)
adds branding. Its validation archives the original default/failure SDK evidence
under `build/boot-branding-evidence/prior-default` and `prior-fat-error` before
reusing build caches. The observations below describe the original boot screen.

Validated on Windows on 2026-11-26 (America/New_York). This extends the
[initial Aspect startup validation](VALIDATION.md) with an early LVGL display,
live service progress and application handover.

## Native contracts and project generation

- Combined production startup suite: **36/36 cases pass**. The graph runs the
  actual Aspect implementation, including 64 profile/feature combinations, an
  early first-frame dependency gate, failures, cleanup and progress snapshots.
- All four production UI adapters (hardware, QEMU, authored hardware and authored
  QEMU) pass **144 assertions each** with compiler warnings treated as errors.
  They check deferred input/application setup, UI-thread ownership, copied bounded
  text, a painted completion frame, modal foreground behavior, optional-error
  completion and application cleanup while retaining the error display.
- Normal Project Creator regression: **4/4 focused suites pass**, covering Grasp
  JSON, native peripherals, startup exports/upgrades and FAT configuration.
- The normal Creator executable successfully creates and regenerates a real
  project. Seventeen startup/UI source files match production bytes and have
  ownership records; compiled boot font defaults are exported; an application
  file survives regeneration. Prior pristine Aspect adapters are recognized in
  both LF and CRLF forms, and incompatible custom wiring is rejected before
  mutation.

The normal executable is `ESPOS/build/project-creator/bin/ESPOSProjectCreator.exe`.
No new checkbox or YAML setting is needed for the boot screen.

## Real firmware and visual checks

ESP-IDF 6.1.0 and Espressif GCC 15.2.0 build the actual production application.
The S3 runtime cases use the SDK main-task stack's unmodified **3,584-byte
default**, with stack canary checking enabled.

- Minimal headless reaches SDK, core-0 cron and application readiness, with no
  display or graphical boot markers.
- Full graphical QEMU paints the first boot frame before later-service startup,
  reports live service percentages, reaches whole-graph readiness and exposes the
  typing view/keyboard. The actual framebuffer captures were visually inspected.
  An isolated final readiness gate holds a real 94% progress frame for capture;
  its visual report and binary are saved separately from ordinary firmware.
  The ordinary image also boots successfully without that fixture, reaches
  handover, and contains no artificial readiness delay (1,161,792 bytes).
- Full graphical with an erased required FAT volume paints the early boot screen
  and leaves a red `Filesystem failed: ESP_FAIL` status at 37% after rollback.
  Formatting stays disabled, application/UI readiness never occurs, and no
  successful handover marker is emitted.
- Native CrowPanel P4 display/touch and graphical startup compile and link
  successfully (1,255,152 bytes). This compile-only fixture retains its existing
  8,192-byte SDK main-task stack; it is not a hardware runtime test.

Captures are lossless PNG packaging of the QEMU framebuffer, not mockups.
The S3 virtual port uses 800x480; the native CrowPanel port uses 1024x600.
See the firmware guide for the isolated screenshot-only readiness hold. Normal
firmware and exported projects contain no artificial delay.

These checks do not flash a physical board or measure panel startup latency.
Actual LCD/touch wiring and first-frame timing remain hardware checks.
All four owned QEMU runs reached their expected outcomes and their processes
were stopped. Source snapshots match the final checkout. ELF symbol inspection
confirms that only the saved visual build contains the strong test hook and
fixture anchor; the ordinary image retains the weak application hook.

## Evidence and reproduction

Paths below are relative to the workspace root:

- `build/boot-screen-native.log` and `build/boot-screen-native-results.xml`.
- `build/boot-ui-native/results.xml` for the four isolated UI variants.
- `build/boot-screen-creator-ui-proof.json` and
  `build/boot-screen-creator-export-proof.json` for the normal executable and
  actual source/ownership checks.
- `ESPOS/build/project-creator/startup-results.xml` for Creator regression.
- `build/boot-screen-sdk-validation.json` aggregates all four emulator runs,
  the P4 build, source hashes and visual-fixture exclusion proof.
- `build/startup-sdk-minimal-default-stack/startup-results.json` and `qemu.log`.
- `build/boot-screen-sdk-full-ui/startup-results.json` and
  `boot-screenshots/{boot,progress,application}.png`.
- `build/boot-screen-sdk-full-ui/startup-results.visual.json`, `qemu.visual.log`
  and `ESPOS.visual.{bin,elf}` preserve the screenshot-only readiness-hold run.
- `build/boot-screen-sdk-full-ui-fat-empty/startup-results.json` and
  `boot-screenshots/failed.png`.
- `build/startup-sdk-p4-ui/startup-results.json` and
  `build/boot-screen-p4-ui-final.log` record the native panel build.
- `build/boot-screen-lvgl-copy-validation.json` verifies that all 1,482 vendor
  source files in the build-only LVGL copy match the local source snapshot;
  only empty examples/demos directory scaffolding is added.

See [FIRMWARE.md](FIRMWARE.md) for SDK/QEMU commands and screenshot capture,
[README.md](README.md) for the native suite, and
[startup.md](../../docs/startup.md) for production behavior and lifecycle APIs.

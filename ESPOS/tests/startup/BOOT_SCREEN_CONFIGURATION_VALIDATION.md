# Configurable boot-screen validation

Validated on Windows on 2026-11-27 (America/New_York). This extends the
[initial graphical boot feature](BOOT_SCREEN_VALIDATION.md) with configurable
title, colors and a flash-resident logo. It preserves startup dependencies,
live status, completion handover and failure behavior.

## Configuration and native tests

- Python configuration/import runs 20 new tests for defaults, titles, colors,
  relative assets, all five supported 8-bit PNG color types, row filters,
  transparency, CRC/chunk ordering, bounds, invalid compressed streams and
  generated headers.
- Existing Python configuration and FAT suites run 35 and 24 cases respectively;
  one FAT symlink case is skipped on Windows.
- Seven production UI adapter variants pass 1,205 native assertions. Four cover
  existing hardware/QEMU/authored startup paths; three add branded, tall-logo and
  wide-logo cases. They check color/title binding, single-line title bounds,
  flash pixel identity, all four orientation geometries, allocation cleanup,
  live progress/status and failure colors.
- The combined production startup suite passes **39/39 cases**, including the
  seven UI variants plus real Aspect graph, progress, Wi-Fi, sensors and managed
  benchmark contracts.
- Creator backend contracts check persistent preferences/project settings,
  PNG validation, portable copies, source upgrades, owned asset backups/removal,
  custom asset preservation and rejection before mutation. Build/request checks
  require regeneration after title/color/logo changes and compare logo content
  independently of external versus project-local path spelling.
- The normal Project Creator executable is rebuilt with MSVC 14.51 and passes
  **8/8 focused suites**: boot configuration/generation, preferences, build
  requests, startup generation, Grasp JSON, native peripherals and FAT generation.
- The real executable passes headless control/focus/preview interactions, creates
  and regenerates a production project with a logo, preserves an application-owned
  note, and exports matching firmware/configuration sources. Its exported Python
  generator still produces the branded header after the original host logo is
  made unavailable. YAML/metadata use `assets/boot/logo.png`.

The UI provides a bounded PNG preview loaded through a filesystem-aware C++ path
and an in-memory LVGL descriptor. Selected logo/title/colors bind to generation
options; the preview failure toggle is a local illustration.
The desktop decoder limits inflated data as well as input size. A negative
preview case declares one pixel but contains a 256 MiB expanded stream; the
normal executable rejects it without crashing. The Windows memory probe records
an 18 MiB peak working set for this case, below its 192 MiB regression ceiling.

## Real firmware and framebuffer checks

The real S3 QEMU image displays the configured `ORBIT SYSTEMS` title, seven
distinct theme colors and a reproducible 384x96 RGBA logo. Framebuffer checks
verify colors at RGB565 precision, transformed logo bounds, opaque regions,
fully transparent pixels and half-alpha compositing. The displayed logo occupies
approximately 319x80 pixels and retains its 4:1 aspect ratio.

The configured failure color also appears during a real required-FAT failure.
Status remains live, rollback leaves the error screen visible, and application
readiness/handover are blocked. An ordinary successful custom image reaches 100%
and hands over with no screenshot-only readiness hold. S3 runtime cases retain
the SDK's **3,584-byte** default main stack.
The current default theme also passes a real no-logo fallback boot and pixel
check, with no logo symbol in its ELF. All four QEMU runs reach the expected
outcome and stop their owned child processes.

ELF inspection places the 147,456-byte raw logo in `.flash.rodata`; firmware PNG
decoders are disabled and unlinked. The native CrowPanel P4 branded path compiles
and links (1,402,896 bytes); that compile-only fixture keeps its cached 8,192-byte
SDK main stack. Physical panel/touch behavior is not tested here.

## Evidence

Paths are relative to the workspace root:

- `build/boot-branding-native.log` and `build/boot-branding-native-results.xml`.
- `ESPOS/build/project-creator/boot-branding-results.xml` and
  `build/boot-branding-creator-build.log`.
- `build/boot-branding-creator-proof.json` records the real executable, project,
  screenshot, source identity and portable-logo checks.
- `build/boot-preview-limits/results.json` records the over-expanded PNG preview
  check and Windows peak working set.
- `build/creator-boot-custom.bmp` and `build/creator-boot-smoke.bmp` show Creator.
- `build/boot-branding-evidence/custom-visual/` preserves real boot/progress/
  application screenshots and the isolated visual-hold build/report.
- `build/boot-branding-evidence/custom-error/` preserves the failure screenshot
  and required-FAT failure report.
- `build/boot-branding-sdk-validation.json` aggregates all five firmware cases,
  pixel checks, ELF placement/fixture/decoder checks and source/binary hashes.
- `build/boot-branding-evidence/default-fallback/` preserves the current standard
  appearance and no-logo runtime check.

The normal custom image has no screenshot-fixture anchor. Runtime PNG decoders
are disabled in each firmware configuration. All 1,482 files in the build-only
LVGL source copy remain byte-identical to the vendor snapshot; only empty
example/demo directory scaffolding is supplied by the isolated runner.

## Reproduction

```sh
python -m unittest discover -s ESPOS/tests/python -p test_boot_screen_config.py
python ESPOS/tools/ESPOSProjectCreator/tests/verify_boot_preview.py
cmake -S ESPOS/tests/startup -B build/startup-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-native --parallel 4
ctest --test-dir build/startup-native --output-on-failure
```

Creator CTest cases include `ESPOSBootScreenConfiguration`,
`ESPOSBootScreenGeneration`, `ESPOSSettings`, `ESPOSProjectBuild` and
`ESPOSStartupGeneration`. The [firmware guide](FIRMWARE.md) documents SDK/QEMU
reproduction and screenshot capture. Tests never upload a physical board.

See [appearance documentation](../../docs/boot-screen.md) for product behavior.

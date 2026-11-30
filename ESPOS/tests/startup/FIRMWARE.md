# Real ESP-IDF and emulator startup checks

`run_firmware.py` builds the current production ESP-OS application, including
its real `main`, Aspect graph, service adapters, kernel and selected components.
It does not replace services with host fakes. Activate ESP-IDF 6.1 first:

```sh
python ESPOS/tests/startup/run_firmware.py --case minimal --qemu
python ESPOS/tests/startup/run_firmware.py --case full --qemu
python ESPOS/tests/startup/run_firmware.py --case full-ui --qemu
python ESPOS/tests/startup/run_firmware.py --case trace --qemu
python ESPOS/tests/startup/run_firmware.py --case fat --qemu
python ESPOS/tests/startup/run_firmware.py --case fat-empty --qemu
python ESPOS/tests/startup/run_firmware.py --case wifi
python ESPOS/tests/startup/run_firmware.py --case p4-ui
python ESPOS/tests/startup/run_firmware.py --case full-ui --qemu --capture-boot
python ESPOS/tests/startup/run_firmware.py --case full-ui-fat-empty --qemu --capture-boot
python ESPOS/tests/startup/run_firmware.py --case full-ui-branded --qemu --capture-boot
python ESPOS/tests/startup/run_firmware.py --case full-ui-branded-fat-empty --qemu --capture-boot
python ESPOS/tests/startup/run_firmware.py --case p4-ui-branded
```

Use `--jobs`, `--build-dir`, `--timeout`, or `--qemu-executable` as needed.
The SDK main-task stack uses its actual default; the runner does not enlarge
it silently. `--main-stack-bytes N` explicitly selects a positive byte count.
Each result records the built `CONFIG_ESP_MAIN_TASK_STACK_SIZE` value. Use a
fresh build directory when checking defaults, since an existing sdkconfig keeps
its previously selected values.
`--no-build --qemu` reruns an existing image; rebuilding is necessary after
changing production firmware sources. On Windows the repository's bundled
Espressif S3 QEMU is used. Other hosts need Espressif's S3 QEMU on PATH or an
explicit executable path.

| Case | Actual startup checked |
| --- | --- |
| `minimal` | SDK and core-0 cron ready before the minimal application |
| `full` | SDK, cron, configured drivers and optional external-trie policy before application readiness |
| `full-ui` | Real LVGL initialization, virtual display and keyboard readiness before application readiness |
| `trace` | Recorder and UART-stream task readiness before application readiness |
| `fat` | Native FAT image from `fixtures/fat-content` mounts before application readiness |
| `fat-empty` | Erased/unformatted FAT causes startup failure and blocks application readiness; this failure is the expected test result |
| `wifi` | Compile/link the actual Wi-Fi adapter and bundled network stack; radio behavior is not emulated |
| `p4-ui` | Compile/link native CrowPanel display/touch and LVGL with Aspect; no physical upload |
| `full-ui-fat-empty` | Early graphical boot becomes visible before the required FAT failure; the error screen remains instead of loading the application |
| `full-ui-branded` | Configured title, seven theme colors and compiled RGBA logo, followed by live progress and application handover |
| `full-ui-branded-fat-empty` | The configured logo/title remain visible with the selected error color after required FAT startup fails |
| `p4-ui-branded` | Compile/link the configured logo and theme with the native CrowPanel display/touch port |

For graphical cases the runner also requires `display.ready` before cron,
storage, sensors or trie startup, `ESP_OS_BOOT_SCREEN_READY` after the first boot
frame, and `ESP_OS_BOOT_SCREEN_DONE` after a successful handover frame. A failed
startup must not dismiss its graphical error screen.

`--capture-boot` opens a loopback-only QMP control connection and saves actual
guest-framebuffer screenshots below `boot-screenshots/` in the chosen build.
QEMU writes PPM; the runner losslessly packages the same RGB bytes as PNG using
Python's standard library. `boot.png`, `progress.png` and `application.png` show
the initial overlay, an in-progress status, and successful handover; negative
cases save `failed.png`. No AI rendering or replacement screen is involved.

To make the intermediate frame reproducible, this option adds the isolated
`fixtures/boot_visual_hold.cpp` source to the test main target. Its three-second
final readiness gate keeps the production boot overlay visible long enough to
capture it; it does not change firmware source, service behavior or normal boot
timing. The bad-storage case fails before this extra gate can run. Other runs
and generated application projects contain no artificial delay.

The fixtures select no physical sensor pins. Runtime cases wait for real
`ESP_OS_SERVICE_READY` events, check prerequisite ordering, then require
`ESP_OS_READY` or the intended storage failure. Each emulator belongs to the
runner and is stopped in `finally`, including timeout/panic paths. Results,
SDK configuration, image hashes and UART transcripts are retained below
`build/startup-sdk-CASE/` as `startup-results.json`, `sdkconfig` and `qemu.log`.
The isolated fixtures use 8 MiB flash with a 5 MiB application slot, plus
separate optional-trie and FAT partitions. This avoids conflating startup checks
with a project's chosen application partition limit; the LVGL images exceed
the older 1 MiB application slot and fit a 2 MiB slot.

Each generated wrapper includes the current root `ESPOS/CMakeLists.txt`, and
passes an external YAML fixture and separate sdkconfig. The SDK's project
macro still identifies its production source directory as the project root;
a `CMAKE_PROJECT_ESPOS_INCLUDE` hook redirects `DEPENDENCIES_LOCK` to the test
build before dependency solving. SDK managed components use the SDK's normal
ignored download cache. The runner does not edit application YAML or sdkconfig.
Runs of this runner serialize SDK configuration and compilation using the
checkout's `build/.startup-sdk.lock`. The SDK component manager shares its
managed-component cache and removes packages absent from the current target;
the lock keeps another startup build from consuming a package being removed.
Independent QEMU runs can proceed concurrently after their builds finish.
Other direct SDK build commands do not participate in this test-runner lock.

The local UI Creator LVGL snapshot omits upstream example/demo directories,
while LVGL's ESP-IDF CMake requires both include directories even when disabled.
For these checks the runner copies that snapshot byte-for-byte into the ignored
`build/startup-lvgl-source/lvgl` directory and adds only empty directory
scaffolding. Examples/demos stay disabled and vendor source files are unchanged.
Full UI emulation uses quad PSRAM; the P4 build uses its native hex PSRAM option.

These are application startup checks. They do not measure physical-board
latency/RAM or validate real radio association, LCD signals, touch wiring or
sensor accuracy. The FAT test verifies successful native mount; it does not
claim to exercise every filesystem operation or read every fixture file.

The branded fixture uses `fixtures/branding-logo.png`, a deterministic 384x96
RGBA test pattern generated by `fixtures/generate_branding_logo.py`. Its white
border exposes transformed image bounds; the four panels test opaque cyan and
yellow, half-alpha pink, and fully transparent green. It is test data rather
than an application logo. Its pixels compile into a 147,456-byte mapped-flash
ARGB8888 array; no PNG file or PNG decoder is needed at runtime.

After a graphical capture, use the SDK Python environment to check actual
framebuffer pixels and ELF storage:

```sh
python ESPOS/tests/startup/verify_branding.py build/startup-sdk-full-ui-branded/startup-results.json
python ESPOS/tests/startup/verify_branding.py build/startup-sdk-full-ui-branded-fat-empty/startup-results.json
python ESPOS/tests/startup/verify_branding.py build/startup-sdk-full-ui/startup-results.json --default
```

The checker verifies generated title/color definitions, opaque and alpha
compositing pixels, centered logo geometry and aspect ratio, RGB565 theme
colors, `.flash.rodata` logo placement, and disabled/unlinked PNG decoders.
Literal title glyphs are also reviewed in the saved screenshots; no OCR result
is claimed. Use `--output` to choose a separate JSON evidence file. A normal
run without `--capture-boot` verifies the same production boot path without
the screenshot-only readiness hold.

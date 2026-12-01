# Bundled Espressif QEMU

For live task tracing, enable the application recorder in Project Creator's
**Trace** tab and leave **Open live trace with QEMU** selected. **Upload to
QEMU** opens the emulated application and its live trace viewer together.
QEMU enables trace streaming in its own build settings. See the
[tracing guide](../../docs/tracing.md#live-tracing-in-qemu) for connection,
reconnection, capture saving and command-line options.

Live tracing defaults to **127.0.0.1:45678**. Project Creator's **QEMU trace
port** field changes and remembers the port for both QEMU and its viewer.
For direct launches use `--trace-port PORT`; an occupied port is reported
instead of silently choosing another.

The ESPOS tree includes Espressif's Windows x64 Xtensa QEMU runtime in
`windows-x64/qemu`. It is the ESP-IDF 6.1 recommended release
`esp_develop_9.2.2_20260417`. `UPSTREAM.json` records its official download,
SHA-256, size, corresponding source URL and other supported host packages.
The Windows archive was downloaded from Espressif and verified against this pin.

The Windows x64 VS Code installer includes this pinned emulator and a separate
ESP-OS framebuffer viewer. It runs from the extension's own runtime directory;
it does not replace a system QEMU installation. Updates preserve already
running sessions. Firmware, generated flash images and session state remain in
the selected project's `.creator/qemu` directory.

To prepare the offline installer payload from the existing local package:

```powershell
python tools/qemu/stage_runtime.py --viewer-build build/project-creator-vscode --crt-source tools/ESPOSTrace/runtime/windows-x64
python tools/qemu/stage_runtime_tests.py
python tools/qemu/runtime_smoke.py
```

`--package DIR` selects an installed `windows-x64` directory containing
`FILES.json` and `qemu/`; `--runtime DIR` overrides the staging destination
`tools/qemu/runtime/windows-x64`. Staging downloads nothing and starts no
emulator. It verifies every upstream file against `FILES.json`, preserves the
complete package and ROM layout, and publishes `runtime-manifest.json` last.
The optional viewer needs its matching native build and CRT source. Only its
imported non-system DLLs are included, together with LVGL and Microsoft notices.

Installers must copy only manifest-listed payloads and the manifest, verifying
each listed size and SHA-256. This excludes local captures, previous executable
versions and user state. Identical staging preserves file timestamps; failed
updates restore the earlier payload. A mapped Windows executable can be retained
under a previous name without stopping its owner. The emulator entry point is
`qemu/bin/qemu-system-xtensa.exe`; the framebuffer viewer is
`viewer/ESPOSProjectCreator.exe`. Launch each with its executable directory as
the working directory. `licenses/COPYING`, `licenses/COPYING.LIB`,
`licenses/SOURCE.txt` and `UPSTREAM.json` retain licensing and exact source
provenance; `viewer/licenses` contains the separate viewer dependency notices.

QEMU supports ESP32 and ESP32-S3. Project Creator's upload workflow currently
uses **ESP32-S3** as its emulation target.
The bundled emulator does not implement ESP32-P4 or the CrowPanel display and
touch controller. Its emulation covers the CPU, memory and selected peripherals;
physical Wi-Fi/radio behaviour is not emulated by this UART workflow.

Select **Upload to QEMU** in Project Creator to build the selected S3 project,
load its bootloader, partition table and application into a flash image, and
run it using the native ESP-IDF CMake build. ESP-OS boot and UART
messages appear in **Output**. **Stop** terminates the emulator and its process
tree. A physical board and serial port are unnecessary. Hardware Upload remains
separate and keeps its serial-monitor behaviour.

Upload to QEMU prepares a separate **Full + LVGL** configuration and opens the
project's exported UI, including for hardware projects using Minimal. When a UI
is defined in `components/GeneratedUI`, only that UI is started; ESPOS does not
add its default text editor and keyboard. A missing or incomplete startup hook
reports an error instead of silently opening the default keyboard. Existing
older QEMU startup ordering is repaired with a backup during preparation.

Projects without an exported UI show the default keyboard and text editor.
Their pixels come from LVGL running inside the emulated ESP32-S3 firmware.
Use the left mouse button as a finger. On the default keyboard, hold a key to
open variants, drag onto a variant, and release to select it. Suggestions also
run inside the guest. Closing the display window ends the QEMU session; **Stop**
in Project Creator closes the emulator and its viewer.

The pinned emulator provides a virtual RGB panel without a touch controller.
ESPOS uses that panel for the guest-rendered framebuffer and a separate local
UART1 connection for pointer coordinates. The viewer displays the actual QEMU
framebuffer and scales the guest's 800x480 image into a 1024x600 desktop window.
Temporary PPM frames stay in the system temporary directory. QMP and touch
sockets bind only to loopback. The hardware CrowPanel display/touch driver is
not used for this virtual panel.

Graphical uploads use a separate QEMU build and configuration beneath
`.creator/qemu/`, so the virtual panel does not change hardware build settings.
The native ESP-IDF workflow uses `.creator/qemu/build-native` and its separate
`sdkconfig-native`; the normal hardware build stays independent.
The overlay disables Wi-Fi and automatic SNTP startup because this UART-based
emulator has no usable Wi-Fi station. The SNTP library selection, server,
timeout and schedule preferences remain available for application-managed use;
the original hardware YAML and its daily time-sync policy are unchanged.

The QEMU overlay uses UART0 as its only console and disables the USB
Serial/JTAG connection monitor. That monitor can wait indefinitely for a USB
PHY clock calibration in the bundled emulator, including when
tracing links the USB driver. An exported UI with conflicting console
requirements is rejected before project files change; its requirements file is
preserved. Preparation backs up and recreates an older QEMU SDK configuration
when the overlay changes; hardware console settings stay
in the original SDK configuration.

Protobuf UIs enable the emulator's 16 MiB of quad-mode PSRAM in the QEMU-only
SDK defaults, including standard `malloc`/C++ allocations. Decoding the UI's
property tree can exceed the ESP32-S3's internal heap. The emulator memory test
is skipped to reduce startup time. This leaves data MMU space available for
flash partition mapping. Compiled-C UIs retain the existing memory
configuration; physical-board PSRAM settings are never changed by this overlay.

Each upload replaces `.creator/qemu/flash.bin` and `efuse.bin` in the generated
project. Flash has the configured size and includes every image in
`flasher_args.json`, so additional data partitions are retained. The eFuse defaults
match ESP-IDF's ESP32-S3 revision 0.3 defaults. Build output is read without
modifying its firmware binaries or hardware SDK configuration.

The `ngram` data partition is optional. With no external `ESPOS_NGRAM_MODEL`
configured, its emulated flash remains erased and the keyboard uses its compiled
bundled prediction model. Startup reports this as informational, rather than a
corrupt-trie warning. Configured models are packed as `NGPK` and included from
the native build's flash manifest; raw `.ngtr`
files must first be packed by the normal model build step. Nonempty malformed
partition data still reports an error.

QEMU preparation also updates the known, unmodified older trie runtime in
existing generated projects, saving its original source beneath
`.creator/qemu/upgrades`. Customized runtime sources are preserved. This update
does not regenerate the project or replace an exported UI.

After building, the runner can also be used directly:

```powershell
python tools/qemu/run.py --project C:/path/to/project
python tools/qemu/run.py --project C:/path/to/project --build-dir .creator/qemu/build-native --sdkconfig .creator/qemu/sdkconfig-native --graphics --viewer-executable C:/path/to/ESPOSProjectCreator.exe
```

Use `--prepare-only` to create flash/eFuse images without launching QEMU.
`python tools/qemu/tests.py` runs synthetic flash-image and display-bridge tests.
`--headless` keeps the framebuffer pump running without launching a viewer.
For automation through the real viewer, use `--viewer-headless`,
`--viewer-input-script FILE`, and `--viewer-screenshot FILE.bmp`. Input-script
rows contain `delay_ms host_x host_y down`, measured from the first visible guest
frame; desktop coordinates are mapped into the guest viewport.

Other hosts can install the same pinned release with:

```sh
python tools/qemu/install.py
python tools/qemu/install.py --verify
```

The installer supports x64 Windows, x64/arm64 Linux and x64/arm64 macOS. It
verifies the official size and SHA-256 before extracting; `--archive FILE`
supports an already downloaded archive. Existing runtime directories are
preserved. On Linux install system dependencies `libgcrypt`, `glib2`, `pixman`,
SDL2 and `libslirp`; the corresponding distribution package names vary. On macOS
Espressif documents Homebrew packages `libgcrypt glib pixman sdl2 libslirp`.

QEMU is GPL-2.0 licensed with component-specific licenses. `COPYING` and
`COPYING.LIB` preserve upstream notices. Corresponding source for this exact
release is linked in `UPSTREAM.json`; build instructions and further component
licenses are in that source tree. The runtime ROM images are distributed
unchanged as part of Espressif's official package.

Sources:

- [ESP-IDF QEMU guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/tools/qemu.html)
- [Espressif QEMU release](https://github.com/espressif/qemu/releases/tag/esp-develop-9.2.2-20260417)
- [Espressif supported features](https://github.com/espressif/esp-toolchain-docs/blob/main/qemu/README.md)
- [Corresponding source](https://github.com/espressif/qemu/tree/esp-develop-9.2.2-20260417)
- [Virtual RGB panel protocol](https://github.com/espressif/qemu/blob/esp-develop-9.2.2-20260417/hw/display/esp_rgb.c)

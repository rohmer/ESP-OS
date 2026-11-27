# ESPOS Project Creator

An LVGL 9.6 desktop application for generating standalone ESPOS firmware
projects from the local ESPOS source tree. The same UI source builds on
Windows, Linux, and macOS. Windows uses LVGL's native Win32 display/input
driver; Linux and macOS use LVGL's upstream SDL2 driver.

The **Trace** tab enables the optional task/event recorder, its internal-RAM
buffer and startup console streaming. Generate or regenerate after changes.
**Open ESPOS Trace** launches the [desktop viewer](../ESPOSTrace/README.md)
with the selected port and baud rate prefilled. Build that tool once with
`../ESPOSTrace/scripts/build.ps1`. See [application tracing](../../docs/tracing.md)
for capture setup, markers, the file format and measurement limits.

With the recorder enabled, **Open live trace with QEMU** automatically opens
the connected trace viewer alongside the emulated application. QEMU enables
streaming in its own build overlay. The checkbox is remembered, and **Open
ESPOS Trace** reconnects to the running QEMU instance. Physical-board settings
and the existing QEMU display/touch controls are preserved.

**QEMU trace port** defaults to **45678**. Enter a different port (1–65535) in
the Trace tab; Project Creator remembers it and passes it to QEMU and the trace
viewer automatically. Restart QEMU after changing it; firmware regeneration
is unnecessary. The CLI equivalent is `--qemu-trace-port 45679`.

## Build and run on Windows

Install CMake 3.24+, Ninja, and Visual Studio's **Desktop development with C++**
workload. From this directory:

```powershell
./scripts/build.ps1
./scripts/run.ps1
```

The build script initializes the x64 MSVC environment, builds the application,
and runs the generator tests. Its default output is
`ESPOS/build/project-creator/bin/ESPOSProjectCreator.exe`. The script builds the
desktop tool; firmware builds and uploads are separate actions in its UI.

The first GUI build downloads the pinned LVGL v9.6.0 archive and checks its
SHA-256 hash. To build offline with an existing LVGL 9.6 source checkout:

```powershell
./scripts/build.ps1 -LvglDirectory C:/path/to/lvgl-9.6.0
```

Use `-Configuration Debug`, `-Jobs 4`, or `-BuildDirectory <path>` when needed.
Use separate build directories for different compilers and configurations.

## Build on Linux and macOS

Install a C++17 compiler, CMake 3.24+, and SDL2 development headers/libraries.
For example, Debian/Ubuntu use `libsdl2-dev` and macOS/Homebrew uses `sdl2`.
Ninja is optional with these commands:

```sh
cmake -S . -B ../../build/project-creator -DCMAKE_BUILD_TYPE=Release
cmake --build ../../build/project-creator --parallel 4
ctest --test-dir ../../build/project-creator --output-on-failure
../../build/project-creator/bin/ESPOSProjectCreator
```

Add `-DESPOS_CREATOR_LVGL_DIR=/path/to/lvgl-9.6.0` to use local source.
SDL2 is resolved through its CMake package or `pkg-config`; the application
does not substitute SDL3. The CMake presets provide equivalent Ninja-based
Release, Debug, and core-only test builds.

## Source and generated projects

Choose the ESPOS firmware source directory containing `CMakeLists.txt`,
`main`, `components`, and `third_party`, then choose the output parent and
project name. **ESP32-S3 is the default** for new settings. The processor selector
includes ESP32, ESP32-S2, ESP32-S3, ESP32-C2, ESP32-C3, ESP32-C5, ESP32-C6,
ESP32-C61, ESP32-H2, and ESP32-P4, plus ESP-IDF 6.1 preview targets ESP32-H21,
ESP32-H4, and ESP32-S31. Preview entries are marked in the selector. ESP32-P4
retains the CrowPanel 9-inch board defaults; other entries use generic board
defaults. Existing saved processor choices are preserved.

Choose minimal or full ESP-OS firmware and the Wi-Fi/LVGL options. **LVGL is
available on every processor with the full profile**. Automatic display and
keyboard startup uses the CrowPanel P4 driver; other boards need their own
display and touch port. The existing bundled FreeRTOS and optional networking
code are used as the project baseline. Generated firmware requires ESP-IDF 6.1.x
and the selected processor's matching toolchain. H-series processors have no
Wi-Fi radio; ESP32-P4 Wi-Fi requires an external radio/backend.

Click **Choose libraries...** beside **Hardware and features** to open the
**Libraries** tab. It includes checkboxes for **Task Scheduler**, **grasp**,
**Vault**, **AMQP**, **CoAP**, **DDS-XRCE**, **LwM2M**, **WebSocket**, **FAT filesystem**, coreMQTT, coreMQTT Agent, coreSNTP, coreJSON and corePKCS11.
Grasp defaults to enabled; the others default to disabled in minimal projects.
The full profile requires Task Scheduler. Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket and LVGL automatically
include Grasp, and the MQTT Agent includes coreMQTT. Required checkboxes stay
checked while their dependent features are enabled. All selections are saved
and applied by **Generate** or **Regenerate project**. The built-in cron service
continues to start at boot. Wi-Fi remains a separate selection; the application
supplies transports and starts its network services. See the
[core library guide](../../docs/core-libraries.md) for YAML and command-line flags.

Grasp's optional JSON integration uses locally bundled **nlohmann/json 3.12.0**.
Include `grasp/json/Json.h` and use `grasp::json::Json` or `Document<Placement>`;
no ArduinoJson dependency is selected. **Regenerate project** upgrades untouched
Grasp integration files with backups and removes the pristine old adapter.
Customized application code is retained; incompatible custom JSON build/header
changes need a merge before regeneration. See the
[JSON memory guide](../../docs/memory-management.md#json-with-nlohmannjson).

DDS-XRCE connects to a separate DDS agent; it does not start an agent or a
direct DDS/RTPS participant on the device. The application supplies networking,
creates its DDS entities and polls the client. See the [DDS-XRCE guide](../../docs/dds.md).

LwM2M selects the embedded device-management client and its bundled protocol
engine; it does not require selecting the independent CoAP library. Applications
provide networking, server settings and object/resource data. See the
[LwM2M guide](../../docs/lwm2m.md). It can also be selected with `--lwm2m` or
`libraries.lwm2m: true` and is disabled by default.

LwM2M also enables the SDK's DTLS/PSK/CCM defaults. **Regenerate project** upgrades
untouched integration files, guides and examples with backups while preserving
application source. Local guide/example edits are retained; customized component
code needs an explicit merge before its security API can be upgraded. The
application or factory-owned NVS supplies credentials, so the checkbox adds no
credential entry flow or separate security checkbox. See the
[DTLS/bootstrap guide](../../docs/lwm2m-security.md).

WebSocket selects the RFC 6455 client and server in `components/websocket` and its Grasp
dependency. Use the **WebSocket** checkbox, `--websocket`, or
`libraries.websocket: true`; it is disabled by default and works in either
profile. The application supplies networking and explicitly connects a client
or listens/accepts server connections, then polls each connection. Selecting it
does not enable Wi-Fi or create a background task. SDK defaults enable TLS client
and server roles; applications supply the server certificate and private key
through their own provisioning/storage. No key is entered or generated by this
checkbox. The export includes the [WebSocket guide](../../docs/websocket.md),
[browser server guide](../../docs/websocket-server.md) and `examples/websocket`;
independent component test/build workspaces and private-key files are excluded.
Regeneration upgrades untouched client-only integration files with backups.
Customized guides/examples are preserved, and customized component code requires
an explicit merge before its API can be upgraded.

**FAT filesystem** adds the SDK-native `fat_filesystem` adapter and its storage
dependencies. Use `--fat-filesystem` or `libraries.fat_filesystem: true` for the
same selection. It remains independent of Grasp, Wi-Fi and the protocol libraries.
Open the **FAT FS** tab to select **Internal flash**, **SDMMC** or **SDSPI** and
set the mount path. Internal flash exposes a partition label and size in KiB;
SDMMC exposes its slot, 1-bit/4-bit bus width and GPIOs; SDSPI exposes its SPI
host and GPIOs. Enter the actual wiring for your board. Unsupported hosts,
invalid pins, signal conflicts and default flash-pin conflicts are rejected.
The **Library only** choice retains manual application configuration.

Internal flash generates `partitions.fat.csv`, appending the FAT partition
without moving the existing application/data partitions. The selected size must
fit the configured flash capacity (2 MiB generic defaults, 16 MiB CrowPanel P4).
Both native ESP-IDF and PlatformIO builds use that table. Configured storage is
mounted automatically before application `app_main`, with formatting disabled.
Failures are logged and the application still starts; inspect the generated
`espos_fat_storage.h` helper's `volume().mounted()` before file access.
**Library only** keeps mounting manual. SDK allocations keep their SDK allocator contract.
See the [FAT filesystem guide](../../docs/fat-filesystem.md) for the helper,
YAML and command-line examples.

For **Internal flash**, select an optional **Host content directory** with
**Browse**. Every build recursively packs its files into a native wear-leveled
FAT image; **Upload** includes that image with the firmware, replacing the
selected FAT partition's contents. Native ESP-IDF, PlatformIO and QEMU use the
same image. Clear the directory to keep uploads from replacing device files.
The host directory remains outside the export and must be available on the
machine doing the build. Copying content to a physical SD card requires a
separate transfer; this image option is for internal flash.

Uploaded FAT files are available under the selected mount path when application
code starts after a successful boot mount. Existing projects must be regenerated,
rebuilt and uploaded to receive the startup change; custom application source
is preserved. FAT startup also works with the tracing option enabled.

FAT settings, including the host directory and pins for inactive backends, are remembered across
launches. For an existing project, select its output parent and name and click
**Load project FAT settings** in the FAT FS tab. Change the settings and choose
**Regenerate project** to apply them. Regeneration backs up managed partition
tables and refuses to replace a table you edited manually.

The generator creates a new directory for a new project. An existing project
created by this tool can be updated with **Regenerate project**. Its export
includes selected firmware source, YAML, CMake presets,
board defaults, and build instructions. Desktop tools, corpora, build output,
and the source checkout's existing `sdkconfig` are excluded.

Select an existing destination parent separate from the ESPOS source. The YAML
preview updates as choices change. Generation can be cancelled; a completed
project is published to the destination only after its files have been copied.
From an activated ESP-IDF 6.1 terminal in that folder, run `cmake --preset espos`
and `cmake --build --preset espos`. Install the included Python requirements
first if the IDF environment lacks PyYAML. Sensor buses and drivers can be
configured in the generated YAML using the included configuration guide.

Select **Create PlatformIO project** to also generate `platformio.ini` and its
support files. Open the generated folder in PlatformIO or run `pio run` from
that folder. The original ESP-IDF CMake presets are included as well. The
checkbox is remembered with the other project settings; command-line generation
supports `--platformio` and `--no-platformio`.

To change an existing project, select the same output parent and project name,
adjust its board, profile, Wi-Fi, LVGL, libraries, or PlatformIO settings, and select
**Regenerate project**. Regeneration refreshes the generated configuration and
build support, preserves existing application source and custom files, and adds
missing source files needed by newly enabled features. Unrelated YAML settings,
such as configured sensor buses and drivers, are preserved. Source files for a
disabled feature can remain in the project; its configuration controls whether
they are built.

Keep the generated plain block structure for the managed `espos`, `wifi`,
`lvgl`, `libraries`, and `fat_filesystem` sections. Unsupported YAML layouts are reported before any project files
are changed.

Replaced configuration files and previous build/SDK configuration are kept under
`.creator/regeneration-backups/` inside the project. The next build starts with
fresh settings, so changing boards or profiles does not reuse an incompatible
build cache. Regeneration prepares its files before updating the project and
rolls back changes if it fails or is cancelled. Directories without this tool's
project metadata are not overwritten.

For command-line updates, use `--regenerate` with the same `--source`, `--output`,
and `--name` arguments and the desired feature options. `--generate` continues
to create new projects only.

PlatformIO export requires **PlatformIO Core 6.2 or newer**. The generated
configuration pins the [pioarduino 61.04.00 platform](https://github.com/pioarduino/platform-espressif32/tree/61.04.00),
overrides its framework to exact ESP-IDF 6.1.0, and pins the matching GCC 15.2
compiler. These versions match ESPOS's bundled kernel and network baseline.
The first build installs the required packages. The generated dependency
helper supplies PyYAML 6.0.3 when it is missing
from PlatformIO's dedicated ESP-IDF Python environment. Native CMake builds
continue to use their activated environment. PlatformIO uses `.pio`
and `sdkconfig.espos`; native CMake builds keep their separate build/configuration.
The CrowPanel export includes `boards/espos-crowpanel-p4.json`. Generic S3
uses the DevKitC-1 tool definitions with a conservative 2 MiB flash setting;
adjust flash options for your board. PlatformIO's ESP-IDF builder requires
project and package paths without spaces; the creator checks the destination
when this option is selected.

PlatformIO exports select the matching processor's board and Xtensa or RISC-V
toolchain. The pinned platform has no ESP32-H21 or ESP32-H4 board definitions;
use native ESP-IDF builds for those preview targets.

## Build and upload generated firmware

1. Choose the board, firmware options, output parent, and project name, then
   select **Generate**.
2. Select **Build** to compile the generated project. Build and upload run on
   a worker thread, with live messages in the **Output** tab.
3. Connect the board, select **Refresh** beside the serial-port dropdown,
   and choose its port.
4. Select **Upload** to build and flash through that port.

To reopen an existing generated project, select its output parent and project
name. Before building or uploading, either use its current settings or change
the settings and select **Regenerate project**. Its `project.json` must match
the selected board, profile, Wi-Fi, and LVGL settings before building or uploading.

With **Create PlatformIO project** selected, Build uses PlatformIO Core 6.2+
and the generated `espos` environment; Upload uses PlatformIO's upload target
and the selected port. With the checkbox cleared, Build configures and builds
the native CMake `espos` presets using ESP-IDF 6.1.x, and Upload runs ESP-IDF's
flash command after a successful build. A PlatformIO export retains its native
CMake presets, so it can also be built with the checkbox cleared. Selecting
PlatformIO for a project exported without it is rejected.

Open **Tools...** to inspect or change the PlatformIO executable, ESP-IDF 6.1
directory, ESP-IDF Python executable, and CMake executable. **Auto-detect**
searches the environment and local installations; custom installations can be
entered explicitly. Tool paths and the selected serial port are remembered
with the project settings. Refresh enumerates ports without opening them.

The Output tab keeps a bounded view of recent messages. Full output is saved
inside the generated project as `.creator/last-build.log` or
`.creator/last-upload.log`; the corresponding log is replaced on the next run.
**Cancel** stops the current operation and its own child processes. The UI
shows tool failures and nonzero exit codes, with the saved log available for
diagnosis. Upload requires the actual board, correct port, and any required
USB/serial drivers; the desktop tool's automated process and command-routing
tests do not flash hardware.

## Design and attach a UI

The **UI Designer** tab opens the copied LVGL UI Creator in
`tools/LVGL_UI_Creator`. Its source, dependencies and Windows desktop runtime
belong to the ESPOS package. Build or refresh that runtime from the workspace
root with:

```powershell
./ESPOS/tools/LVGL_UI_Creator/ESPOSBundle/Build.ps1
```

1. Generate a project, or select an existing project's output parent and name.
2. Open **UI Designer**, choose **Compiled C** or **Protobuf with runtime
   libraries**, then select **Open UI Designer**.
3. Create the screens in the editor and choose **File > Send UI to ESP-OS**.
   The editor's **File > ESP-OS output format** menu can change the output mode
   for that session.
4. Return to Project Creator. For hardware, select **Apply UI settings and
   regenerate** to enable Full-profile LVGL and apply the UI's required features,
   then **Build** or **Upload**. **Upload to QEMU** displays the returned screens
   through its separate Full/LVGL build.

| Output | Firmware integration |
| --- | --- |
| Compiled C | Generated source and static assets; avoids the runtime document decoder and uses less startup RAM. Advanced Keyboard widgets still use ESPOS's shared C++ keyboard component. |
| Protobuf with runtime libraries | A real `project.pb` payload, nanopb codec and LVGL device renderer; adds runtime libraries, decoded document memory, C++ exceptions and RTTI. Expect higher flash and RAM use. |

Both choices currently link the UI into firmware flash and rebuild the firmware
after UI changes. Protobuf output does not provide a separate hot-reload or
file-upload operation.

The returned component is `components/GeneratedUI`; it starts after LVGL's
display initialization and replaces the default keyboard screen. Opening the
designer again restores its editable `project.json`, including embedded images,
fonts and selected prediction models. Sending again keeps the previous export
under `.creator/ui/backups/`, preserves handwritten additions and leaves
application source and hardware YAML intact. Regeneration keeps the returned
component. Minimal or LVGL-disabled hardware builds leave it inactive.

The output choice is remembered with Project Creator's settings. The editor is
bound to the selected project for its current session. See the
[bundled UI Creator integration guide](../LVGL_UI_Creator/ESPOS-INTEGRATION.md)
for the runtime location, export contract and command-line examples.

## Run a project in QEMU

Select **Generic ESP32-S3**, generate or regenerate the project, then select
**Upload to QEMU**. The app builds with the selected ESP-IDF or PlatformIO
backend, writes an emulated flash image, and starts the bundled Espressif QEMU.
It opens a separate window showing the attached UI, or the default LVGL keyboard,
rendered by the emulated firmware. Click, hold, drag and release the left mouse button to simulate touch,
including selecting Unicode variants and suggestions. Closing the keyboard
window or selecting **Stop** ends the session. Its virtual UART appears in
**Output**. No serial port or physical board is required. Full output is saved in
the project's `.creator/last-qemu.log`.

Graphical QEMU uses a separate Full-profile build with LVGL under
`.creator/qemu/`, even when the hardware project uses Minimal. Hardware YAML,
SDK configuration, and build output are preserved. Older generated projects
receive a conditional startup adapter with previous CMake files backed up under
`.creator/qemu/upgrades/`. The virtual panel renders at 800x480, the pinned
emulator's supported size, and scales into a 1024x600 desktop window.

The downloaded Windows runtime is in `ESPOS/tools/qemu/windows-x64/qemu`.
It is shared by Project Creator projects rather than copied into each firmware
export. Other desktop hosts can install their pinned runtime with
`python ESPOS/tools/qemu/install.py`. See that folder's README and UPSTREAM.json
for release checksums, upstream source, licenses, and supported peripherals.

This release emulates ESP32-S3; **ESP32-P4 and the CrowPanel display/touch are
not supported**. Emulation does not replace hardware testing of displays, radios,
or external peripherals.

For automated verification, `--headless --smoke-qemu` builds and runs the
selected S3 project until the guest keyboard and viewer are ready, then stops
QEMU. Add `--qemu-input-script FILE` and `--qemu-screenshot FILE.bmp` to exercise
the viewer's pointer path and capture the resulting guest screen. `--smoke-regenerate`
checks regeneration through the UI for an existing selected project.

## Serial monitor

The **Monitor** tab displays ESP-OS output from the serial port selected at
the top of the build panel. Monitoring works independently of project generation,
Build, and PlatformIO; it uses the operating system's serial interface directly.

1. Connect the board, select **Refresh**, and choose its serial port.
2. Open **Monitor** and choose a baud rate. The default is **115200**.
3. Select **Connect** to begin receiving output, then **Disconnect** to release
   the port when finished.

The selected port and baud rate are remembered. **Clear** clears the displayed
text; **Auto-scroll** keeps the latest output visible. The view keeps a bounded
amount of recent text, handles UTF-8 across reads, and removes ANSI colour codes
used by ESP-OS logs. Port removal or read errors are shown in the monitor status.
Connect does not send application commands to the board.

Upload automatically disconnects the monitor and waits for its port to close
before flashing. After a successful upload, the app opens **Monitor** and
connects to the upload port at the selected baud rate, even if the monitor was
previously disconnected. It tries immediately and retries for up to 15 seconds
if USB restart temporarily makes the port unavailable. **Disconnect** cancels
these retries. Failed or cancelled uploads leave the monitor disconnected.

Once connected, port removal or read errors are reported without further
automatic retries. Reconnecting does not reset the board, so startup messages
sent before the port reopens may not appear. Closing the desktop app also
disconnects its monitor.

Use `--baud RATE` to choose the monitor speed or `--show-monitor` to open that
tab at startup. Neither option connects automatically. `--smoke-monitor` checks
the controls and sample rendering without opening a serial port.

Paths and generation settings are remembered in `ESPOSProjectCreator/settings.conf`
under `%APPDATA%` on Windows, `~/Library/Application Support` on macOS, or
`$XDG_CONFIG_HOME`/`~/.config` on Linux. `--no-settings` skips saved preferences.
Set `ESPOS_PROJECT_CREATOR_SETTINGS` to choose a different settings file.

Project generation runs on a worker thread. Progress is delivered to the
LVGL UI on its main loop. The native Windows backend has a window-message
thread; application accesses to LVGL objects use `lv_lock`/`lv_unlock`.
Project generation itself does not call LVGL.

The app supports a core generation mode and UI smoke-test options; run
`ESPOSProjectCreator --help` for the available arguments. Screenshots are
written as 32-bit BMP files by LVGL's snapshot renderer and can also be taken
with a headless LVGL display.

## Test the generator without GUI dependencies

```sh
cmake -S . -B ../../build/project-creator-core -DESPOS_CREATOR_BUILD_UI=OFF
cmake --build ../../build/project-creator-core --parallel 4
ctest --test-dir ../../build/project-creator-core --output-on-failure
```

On Windows, `./scripts/build.ps1 -CoreOnly -BuildDirectory <separate-path>`
does the same. The core-only build requires no LVGL or SDL download.

LVGL is MIT-licensed; its release includes the license. SDL2 is zlib-licensed
and supplied by the platform's development package on Linux/macOS. The
generated ESPOS tree preserves its bundled upstream license files.

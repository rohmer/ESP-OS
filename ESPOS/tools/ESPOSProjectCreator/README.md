# ESPOS Project Creator

The **Libraries** tab includes optional OTA, runtime settings, diagnostics,
application state, mDNS, HTTP/HTTPS, and persistent MQTT outbox components.
Use the **Services** tab to configure their independent startup options,
storage bounds, HTTPS trust, private administrator credentials, and OTA flash
layout. All seven library flags default off. HTTP and outbox automatic startup
remain off until explicitly configured. See
[the service setup guide](../../docs/services-setup.md) for the YAML schema,
private-file retention, partition capacity checks, and regeneration ownership.

An LVGL 9.6 desktop application for generating standalone ESPOS firmware
projects from the local ESPOS source tree. The same UI source builds on
Windows, Linux, and macOS. Windows uses LVGL's native Win32 display/input
driver; Linux and macOS use LVGL's upstream SDL2 driver.

The application uses its ESP-OS chip-and-creation icon in the executable and
desktop window. Its editable source is
[`assets/espos-project-creator.svg`](assets/espos-project-creator.svg); PNG, a
multi-resolution Windows ICO and embedded SDL RGBA pixels are checked in.
Run `assets/GenerateIcon.ps1` on Windows after editing the SVG to regenerate
those assets. Normal builds need no image conversion tools or runtime icon files.

The **Project setup** panel groups project locations, target, profile and feature
choices. The wider **Workspace** keeps Overview, Build log, Monitor, Designer,
Libraries, Trace, Storage, Boot, Time, LVGL and Network pages together. Its toolbar provides
the serial-port selector, refresh, Build, Upload, Run in QEMU and Cancel; build
tool paths are available through **Build tools** in the header. The bottom bar
keeps generation status, progress and Generate/Regenerate visible while settings
pages scroll. Overview summarizes the selected target and features before the
generated YAML preview.

For MQTT, select **Libraries → MQTTAgent**, then configure **Network → MQTT**.
Set the broker/port, optional client ID and username, masked password, verified
TLS CA and optional server name. Automatic TLS can include SNTP startup sync;
changing TLS selects its default port while preserving custom ports. Generate
or regenerate to apply the connection settings. Nonsecret fields are remembered;
passwords stay in the ignored project-local `.espos/secrets/mqtt-password.txt`,
never in global preferences, project metadata or the YAML preview. Public CA
certificates are bundled as `config/mqtt-ca.pem`. Existing manual Agents retain
their lifecycle behavior. See [MQTT setup](../../docs/mqtt-setup.md) for YAML,
CLI password-file input, clock dependencies and credential handling.

Generic **Full** projects require at least 4 MiB of flash. Their default layout
reserves a 3 MiB factory application at `0x10000` and a 128 KiB read-only n-gram
partition at `0x310000`. Internal FAT storage is appended after those regions,
within the same 4 MiB capacity. Minimal profiles and the 16 MiB CrowPanel presets
retain their existing defaults. Regeneration upgrades only unchanged generated
or exact stock legacy generic layouts, with byte-for-byte backups of the old
files and SDK build state; customized tables and existing FAT layouts require a
manual merge. Rebuild and upload the matching partition table and n-gram image
after changing layouts. Generation itself never programs a device.

Both firmware profiles use the built-in **Aspect** startup graph. Enabled boot
services wait for prerequisite readiness before starting; a created UI/network
task alone does not mean that service is ready. Aspect and its Grasp dependency
are included for boot independently of application-library checkbox selections.
Library-only mode exposes protocol APIs without opening connections; configured
automatic network services start through Aspect. See the [startup guide](../../docs/startup.md) for each profile's graph,
readiness, failure reporting and cooperative rollback.

With LVGL and a supported display port enabled, firmware opens an **ESP-OS**
boot screen before storage, sensors, prediction and networking initialize. Its
progress bar and status text follow Aspect readiness; the screen stays above
the authored UI or keyboard until all required startup nodes are ready. Startup
errors remain visible. It starts automatically when the display is enabled.

Choose **Boot screen** below the feature controls, or open the
**Boot** tab, to set the title, PNG logo and seven colors. The preview includes
sample startup and failure states; device progress and status remain live.
Settings are remembered and included in generated/regenerated projects, with a
portable bundled logo. **Load project settings** and **Restore defaults** are
available. Regenerate after changing branding or logo contents. See
[boot-screen configuration](../../docs/boot-screen.md) for supported PNGs,
color fields, YAML and CLI examples.

**Time sync** opens the **Time** tab. Enable **SNTP time
synchronization**, set the server (default `pool.ntp.org`), and choose startup
sync, daily resync and the attempt timeout. Automatic mode includes Wi-Fi,
Task Scheduler and Grasp, and works in both profiles. The daily job runs every
24 hours. Network/server unavailability is reported and retried without blocking
boot indefinitely. Clear both automatic options for library-only use, including
application-managed Ethernet. Preferences and project settings are saved; load,
reset, generate and regenerate work like the other feature controls.
The existing coreSNTP option remains protocol-only. See the
[SNTP guide](../../docs/sntp.md) for APIs and examples.

Fresh exports contain the startup plan and service adapters. Regeneration
updates owned integration files and exact pristine older boot files with
backups, including the separate generated-UI startup adapter.
Old pristine adapters are upgraded together with the progress source and
UI helpers, including earlier trie/main build files. Known versions are
recognized with LF, CRLF or mixed line endings; exact ownership and concurrent
edit checks still use the original bytes. Content customizations remain
protected, and every replaced file is backed up.

Enabling LVGL on an older project upgrades the keyboard build rules, board/QEMU
display adapters and AdvancedKeyboard component wrapper together. The wrapper
selects runtime sources and headers from the pinned checkout. This also applies
when an earlier regeneration was performed with LVGL disabled.

Known older serializer headers also receive an include-only update to the
existing Grasp-backed `Json.h`, with exact backups. Headers already using the
shared provider are preserved. Custom headers that still use the obsolete
vendor include require a merge before regeneration.

Authored UI documents/assets and customized application entry points remain application
owned. Incompatible custom CMake, trace or UI startup wiring must be merged
before regeneration; rejection occurs before changing project files.

Generated projects include the AdvancedKeyboard dependency lock, CMake bridge
and setup script. Full profiles need the pinned checkout even with LVGL off.
Native Build preparation runs `tools/setup_advanced_keyboard.py --init` to clone
a missing checkout or update a clean one to the exact locked revision. Missing
commits are fetched from the locked repository; this requires network access.
Updates detach HEAD and preserve existing branches. Local edits, untracked
files, ignored files that would be overwritten and a different origin block
updates; no reset or forced checkout is used. `--check` only verifies and never
updates. For direct CMake builds,
run `python tools/setup_advanced_keyboard.py --project-root . --kind espos --init`
first. Regeneration backs up owned bootstrap-file updates and rejects unknown
custom locks/helpers. Portable source copies are not restored.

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
is listed directly after ESP32-S3 in **Target processor** and retains the
CrowPanel 9-inch board defaults; other entries use generic board
defaults. Existing saved processor choices are preserved.

Choose minimal or full ESP-OS firmware and the Wi-Fi/LVGL options. **LVGL is
available on every processor with the full profile**. Automatic display and
keyboard startup uses the CrowPanel P4 driver; other boards need their own
display and touch port. The existing bundled FreeRTOS and optional networking
code are used as the project baseline. Generated firmware requires ESP-IDF 6.1.x
and the selected processor's matching toolchain. H-series processors have no
Wi-Fi radio; ESP32-P4 Wi-Fi requires an external radio/backend.

Click **Libraries** under **Target and features** to open the
**Libraries** tab. It includes checkboxes for **Task Scheduler**, **Grasp**,
**Vault**, **AMQP**, **CoAP**, **DDS-XRCE**, **LwM2M**, **WebSocket**, **DDNS**, **UPnP**, **FAT filesystem**,
**SNTP (system time)**, **MQTT** and **MQTTAgent**.
The old FreeRTOS library group is removed; saved MQTT selections migrate to the
new APIs. Legacy coreSNTP/JSON/PKCS11 backend flags remain compatible.
Grasp defaults to enabled; the others default to disabled in minimal projects.
The full profile requires Task Scheduler. Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket, UPnP and LVGL automatically
include Grasp. MQTT includes Grasp; MQTTAgent also includes MQTT and Task Scheduler. Required checkboxes stay
checked while their dependent features are enabled. All selections are saved
and applied by **Generate** or **Regenerate project**. The built-in cron service
continues to start at boot. SNTP includes Task Scheduler and Grasp, and its
automatic sync options also require Wi-Fi. Other protocol libraries leave the
application to supply transports and start its network services. See the
[core library guide](../../docs/core-libraries.md) for YAML and command-line flags.

DDNS and UPnP default to off. DDNS uses bounded storage without requiring Grasp;
UPnP includes Grasp for its HTTP callback lifetime. Configure their automatic
startup in **Network**: DDNS server/zone/hostname, timing and explicit trusted-LAN
unsigned-update permission; UPnP device name, HTTP port and advertisement lifetime.
Automatic mode includes Wi-Fi and waits for IP readiness. Clear automatic startup
for application-managed Wi-Fi/Ethernet; old library-only projects retain this
behavior. Settings are remembered and loadable from generated projects.
See [network services](../../docs/network-services.md) for YAML/CLI examples.
Regeneration backs up owned updates and unchanged files retired by deselection,
preserving private code and authored UI assets.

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

**ESPHome API (Home Assistant)** selects `components/esphome_api` and Grasp.
Use its Libraries checkbox, `--esphome-api`, or `libraries.esphome_api: true`.
It is disabled by default in both profiles. The application configures the
native API server and establishes networking; the selection does not start
Wi-Fi or a server. Generation includes its pinned protocol/crypto sources,
licenses, [guide](../../docs/esphome-api.md) and `examples/esphome_api`.
Owned component updates are backed up during regeneration; custom component
edits require a merge and custom guides/examples are preserved.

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
fit the configured flash capacity (2 MiB generic Minimal, 4 MiB generic Full,
16 MiB CrowPanel presets).
ESP-IDF builds use that table. Configured storage is
mounted by Aspect before dependent application services, with formatting disabled.
A failed required mount blocks those services and reports the failing startup
node. The generated `espos_fat_storage.h` helper exposes `volume().mounted()`
for inspection and explicit retry. Custom entry points that do not opt into
Aspect retain the legacy pre-application mount wrapper.
**Library only** keeps mounting manual. SDK allocations keep their SDK allocator contract.
See the [FAT filesystem guide](../../docs/fat-filesystem.md) for the helper,
YAML and command-line examples.

For **Internal flash**, select an optional **Host content directory** with
**Browse**. Every build recursively packs its files into a native wear-leveled
FAT image; **Upload** includes that image with the firmware, replacing the
selected FAT partition's contents. ESP-IDF and QEMU use the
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

All generated projects use ESP-IDF directly. Existing projects generated with
PlatformIO or pioarduino are migrated during regeneration: recognized generated
integration files are removed into `.creator/regeneration-backups/`, and the
native CMake presets become the only build entry point. Customized obsolete
integration files must be merged before migration; application sources and
running QEMU state remain preserved.

To change an existing project, select the same output parent and project name,
adjust its board, profile, Wi-Fi, LVGL, or libraries, and select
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

On Windows, regeneration also works when Visual Studio or another editor keeps
a build directory open. It backs up the cached files and unlocked subdirectories,
leaving only empty directories held open by the editor. A running QEMU session
is left untouched. If an ordinary cache file is locked, regeneration stops and
restores the previous settings and moved build state; the error identifies the
file that could not be moved.

For command-line updates, use `--regenerate` with the same `--source`, `--output`,
and `--name` arguments and the desired feature options. `--generate` continues
to create new projects only.

Use `--load-project DIR` to restore an existing project's settings before
opening the GUI or regenerating it. For example, `ESPOSProjectCreator
--source C:/src/ESPOS --load-project C:/projects/my_espos --show-libraries`
opens that project's library selections. Add `--regenerate` for a command-line
update. Explicit feature options override the loaded settings regardless of
their position in the command. Loading itself does not modify project files,
credentials, build state, or running QEMU sessions. The source directory and
local SDK/tool preferences remain host settings; portable selections come from
the generated `project.json`.

## ESP-IDF toolchain

Install the official ESP-IDF **6.1.x** SDK (including **6.1.1**) and the tools for your processor,
using Espressif's installation instructions. Activate its exported environment
before using a terminal build. Project Creator can also discover the installed
SDK, Python environment, CMake, Ninja and cross-compiler without a shell.
Use **Build tools** to inspect those paths or select a custom SDK installation.
For an installation under `E:/esp`, select its SDK source directory containing
`tools/idf.py`; Auto-detect also checks nested installer version directories.
Install the exported `tools/python/requirements.txt` in the SDK Python environment
if PyYAML is missing.

Creating or regenerating a project also configures its `.vscode/settings.json`
from the selected **Build tools**. This sets the ESP-IDF installation, SDK Python,
CMake, Ninja and compiler search paths for CMake Tools, uses the `espos` preset,
and disables automatic Visual Studio compiler environment activation. An older
`IDF_PATH` inherited from VS Code's process is overridden for this workspace.
The ESP-IDF extension's selected installation is updated as well. These host
paths stay in workspace settings; the generated CMake preset remains portable.

Regeneration preserves unrelated editor settings, environment variables and
configure arguments. Existing JSON with comments or trailing commas is accepted
and saved as formatted JSON; changed files are backed up beside `settings.json`
as `settings.json.espos-backup-*`. If tools are unavailable or the settings cannot be
updated safely, generation still completes and reports a VS Code settings warning.
Select the tools and regenerate to retry. If VS Code is already open, run
**Developer: Reload Window** after changing installations.

The generated `espos` CMake preset selects the processor, firmware profile and
board defaults. Build with:

```sh
cmake --preset espos
cmake --build --preset espos
```

Once configured, `idf.py build` and
`idf.py -p PORT flash` use the same `build/` directory.
The selected SDK must support the processor; preview targets need the matching
SDK/compiler. See the [official idf.py reference](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/tools/idf-py.html).

Recorded host, SDK 6.1.1, QEMU and FAT-image results are in
[native ESP-IDF validation](tests/NATIVE_IDF_VALIDATION.md).

To generate for P4 from the command line, use `--target esp32p4`. Both Minimal
and Full profiles use the native RISC-V ESP-IDF toolchain. For the Elecrow
9-inch display, choose its preset in **LVGL > Board preset**.

## LVGL display setup

Select **Setup** beside **LVGL display**, or open the **LVGL** tab. Choose
Automatic, Custom callbacks, the existing Elecrow 9-inch ESP32-P4 preset, or
**Elecrow CrowPanel Advance 7-inch ESP32-S3 (V1.3-V1.5)**. The fixed presets
select their processor and panel dimensions. Rotation, draw-buffer lines and
single/double buffering are configurable and are saved with the project.

**Put draw buffers in PSRAM** places both LVGL draw buffers in external RAM.
It is unchecked by default, which keeps the draw buffers in internal RAM.
Project Creator remembers the selection and writes `lvgl.draw_buffers_in_psram`
to the project YAML. Generate or regenerate to apply it; the generated build
defaults enable PSRAM initialization while retaining the board's memory wiring
and mode. A checked option requires working PSRAM and reports allocation errors
instead of silently using internal RAM. Hardware framebuffers and DMA buffers
retain their board-specific placement.

On hardware with initialized PSRAM, the shared UI runtime also adds a bounded
512 KiB LVGL object-memory pool through Grasp. This supports the boot screen,
authored UI and Wi-Fi setup controls without exhausting LVGL's small built-in
pool. It requires external memory and never substitutes internal RAM for this
extra pool. Its lifetime extends through LVGL shutdown. This object pool is
separate from the draw-buffer checkbox and hardware framebuffers.

The 7-inch preset generates the native ESP-IDF LovyanGFX port, GT911 input,
controller wake/backlight setup, 16 MiB flash layout and octal PSRAM defaults.
It includes `my_display_flush`, `my_touchpad_read` and the shared LVGL startup
integration. Its 800x480 panel defaults to two 40-line RGB565 draw buffers;
the existing P4 defaults remain 16 lines and one buffer.

See [LVGL setup and board wiring](../../docs/lvgl-setup.md) for YAML, generated
initialization functions, custom display ports and the official example links.
CLI generation accepts `--lvgl-board crowpanel_advance_7_s3`,
`--lvgl-width`, `--lvgl-height`, `--lvgl-rotation`, `--lvgl-buffer-lines` and
`--lvgl-double-buffer` / `--no-lvgl-double-buffer`. Use `--show-lvgl` to open
this page. Generated display ports build directly with ESP-IDF.
The CrowPanel P4 preset includes the ESP-OS [caller-buffer DPI extension](../../docs/p4-framebuffer.md)
and allocates its hardware framebuffer through Grasp. This scoped port targets
the audited ESP-IDF 6.1.1 driver ABI; the separate draw-buffer option still
controls only the LVGL staging buffers.
The matching placement flags are `--lvgl-draw-buffers-in-psram` and
`--no-lvgl-draw-buffers-in-psram`.

For a custom ESP32-S3 display with PSRAM draw buffers, **ESP32-S3 PSRAM bus
mode** selects **Hardware default**, **Quad**, or **Octal (OPI)** independently
of panel width/height. Match this to the module's physical memory; choosing a
different mode does not identify or resize the panel. Hardware default retains
the SDK's existing mode for older projects. Known board presets select their
own memory mode, so this override is disabled for them and for other CPUs.
The CLI flag is `--lvgl-psram-mode automatic|quad|octal`; YAML stores
`lvgl.psram_mode`. The selection is remembered. Clock speed remains controlled
by the board/SDK configuration. Regenerate after changing the mode to archive
the previous `sdkconfig`; a physical build rejects an active SDK cache whose
Quad/Octal setting conflicts with an explicit selection. QEMU keeps its own
isolated memory configuration.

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

Build configures and builds the native CMake `espos` presets using ESP-IDF
6.1.x. Upload runs ESP-IDF's flash command after a successful build and uses
the selected serial port. FAT content images are part of the SDK's flash manifest.

Open **Build tools** to inspect or change the ESP-IDF 6.1 directory,
ESP-IDF Python executable, and CMake executable. **Auto-detect**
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

The **UI Designer** tab opens the runtime in
`tools/LVGL_UI_Creator/ESPOSBundle/runtime/windows-x64`. Rebuilding updates the
independent `third_party/LVGL_UI_Creator` checkout from
[`rohmer/LVGL_UI_Creator`](https://github.com/rohmer/LVGL_UI_Creator), then compiles
and automatically refreshes this runtime. The branch is configured in
`ESPOSBundle/upstream.json` (default `Master`). Build from the workspace root:

```powershell
./ESPOS/tools/LVGL_UI_Creator/ESPOSBundle/Build.ps1
```

The shipped Visual Studio x64 Build/Rebuild uses the same update/build/staging
workflow. Use `-Offline` for a cached source build. Local Git changes and failed
builds preserve the working runtime. The runtime manifest records its source
commit; no manual binary copy is needed.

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
**Upload to QEMU**. The app builds with ESP-IDF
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
the top of the build panel. Monitoring works independently of project generation
and building; it uses the operating system's serial interface directly.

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

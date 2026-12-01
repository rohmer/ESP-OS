# ESP-OS Tools for Visual Studio Code

Manage ESP-OS projects from a dedicated sidebar in **Visual Studio Code**. Configure features in the built-in Project Creator editor tab, build with native ESP-IDF, flash a device, open a serial monitor, or launch the ESP-OS desktop tools.

## Install locally

Run **ESP-OS-0.9.6.2-windows-x64-setup.exe** to install the extension and Corpus Workbench automatically. Microsoft Visual Studio Code 1.95 or later must already be installed on Windows x64. Setup leaves running editors and QEMU sessions untouched.

## Build the extension payload

The Windows x64 installer includes complete UI Creator, Trace Tools, Espressif QEMU and framebuffer viewer runtimes. Installing the VSIX installs QEMU inside the extension; it needs no separate download or system PATH change. The extension pack also includes Microsoft's C/C++ extension for the VS Code debugger. To build the VSIX payload from this directory, first build/stage UI Creator with `../LVGL_UI_Creator/ESPOSBundle/Build.ps1`, then run:

```powershell
../ESPOSTrace/scripts/build.ps1
python -B ../ESPOSTrace/scripts/stage_runtime.py --build ../../build/espos-trace --crt-source ../LVGL_UI_Creator/ESPOSBundle/runtime/windows-x64
python -B ../qemu/stage_runtime.py --viewer-build ../../build/project-creator-vscode --crt-source ../ESPOSTrace/runtime/windows-x64
npm ci
npm run package
```

In VS Code 1.95 or later on Windows x64, run **Extensions: Install from VSIXâ€¦** and select `dist/esp-os-tools-0.9.6.2-win32-x64.vsix`. Alternatively:

```powershell
code --install-extension .\dist\esp-os-tools-0.9.6.2-win32-x64.vsix
```

This manual VSIX installation does not install Workbench; use the setup EXE for both applications. The build produces a local VSIX; it does not publish to the Visual Studio Marketplace. Node.js 22 is used to develop and test the extension. Installed users need VS Code to edit settings and open UI Creator or Trace Tools; firmware builds also require the ESP-OS toolchain. A separate Node.js installation or desktop-tools build is unnecessary for these installed tools. Other platforms can use the development sources with external matching runtimes; the binary installer currently targets Windows x64.

Packaging copies only each staged runtime's manifest inventory, verifies every file's size and SHA-256, and retains original assets and notices. UI Creator lives under `runtime/ui-creator/windows-x64`; Trace Tools lives under `runtime/trace/windows-x64`; QEMU and its viewer live under `runtime/qemu/windows-x64`. Unlisted logs, sessions, flash images and retained old executables are excluded. Set `ESPOS_UI_RUNTIME_SOURCE`, `ESPOS_TRACE_RUNTIME_SOURCE` or `ESPOS_QEMU_RUNTIME_SOURCE` when packaging from another prepared Windows runtime directory. Packaging fails if a runtime is missing or incomplete.

## Start a project

1. Open the ESP-OS source workspace or a generated project folder. Trust the workspace to enable ESP-OS commands.
2. Click **ESP-OS** in the Activity Bar. Use **Select Project** if several `espos.yaml` files are present, or browse to another project. The selection is remembered for this workspace.
3. Run **ESP-OS: Select ESP-IDF and Python** to select ESP-IDF 6.1.x and its Python environment. Existing generated VS Code ESP-IDF/CMake settings are also recognized.
4. Run **Configure Project** to open the selected project's settings in an editor tab. **Open Project Creator** opens the same embedded editor when a project is selected; **Configure Libraries** and **Open LVGL Setup** jump directly to those pages.
5. Save, then run **Validate Project Configuration**. For the source project, use **Configure Native Build** or **Build** to apply the saved settings. For a generated project, run **Regenerate Project** before building when changing included features or generated setup.
6. Select the serial port before **Build and Flash** or **Open Serial Monitor**.

The canonical ESP-OS project file is `espos.yaml`. The bundled YAML schema also associates with `espos.yml` for editing, but native Project Creator and project discovery use `espos.yaml`.

The project list skips build output, Project Creator's `.creator` backups and staging directories, backup folders, test fixtures and vendor trees. These checks apply to remembered selections as well. Separate live projects may share a name; each is identified by its project directory. An explicitly opened workspace root remains usable even if a parent directory outside the workspace is called `build` or `tests`.

**Create Project** launches the native desktop Project Creator with the chosen parent directory and name for initial generation. **Open Project Creator** starts that creation workflow when no project is selected. **Open Desktop Project Creator** explicitly launches the native application for an existing generated project. Opening or saving the embedded settings editor does not start a build, regeneration, flash or QEMU session.

## Built-in Project Creator editor

The editor provides pages for project identity, hardware information, libraries, LVGL, boot branding, Wi-Fi, MQTT, SNTP, DDNS, UPnP, application services, FAT storage, tracing, I2C and configured sensor drivers. Arrays such as I2C buses and sensor drivers use JSON controls. The **Hardware** page displays the build target read-only; use the existing native project/ESP-IDF workflow to change processors.

Both the ESP-OS source project and generated projects can be edited. Opening the form requires an ESP-IDF project with `espos.yaml` and the extension, without generated project metadata or a desktop Project Creator executable. Omitted values display the applicable defaults, including board-dependent display buffers and MQTT TLS ports, without writing those defaults merely by opening the form.

Form edits update the actual VS Code text document. **Ctrl+S**, Undo and the normal unsaved-file close prompts work with the editor. **Open YAML** opens the same document beside the form; subsequent YAML edits are reflected when the form refreshes. Comments, unknown configuration fields and existing secret-file references are retained. The form checks field types, choices and simple bounds; **Validate Project Configuration** performs authoritative native validation of dependencies, hardware and local files.

For the source project, **Save** writes the YAML; the next native configure/build applies the features. For a generated project, **Save**, then **Regenerate Project** to update included components and generated build/setup files using the saved YAML choices. Regeneration retains Project Creator's ownership checks and backups, so customized generated files can still require a manual merge. The generated project's name is read-only in the form; create a new project to change its identity.

## Commands

All commands are available from the Command Palette under **ESP-OS**.

| Workflow | Commands |
| --- | --- |
| Project | Select Project, Create Project, Configure Project, Open Project Creator, Regenerate Project, Open Project YAML, Validate Project Configuration |
| Embedded settings | Configure Libraries, Open LVGL Setup |
| Toolchain | Select ESP-IDF and Python, Select Serial Port, Select Monitor Baud Rate |
| Native ESP-IDF | Configure Native Build, Build, Build and Flash, Open Serial Monitor, Open ESP-IDF Menuconfig |
| Simulation | Build and Run in QEMU, Open QEMU Debugger, Configure QEMU Debugging (F5), Build and Debug in QEMU, Verify QEMU Installation |
| Desktop tools | Open Desktop Project Creator, Open UI Designer, Open Trace Tools, Connect Trace to QEMU |
| Device management | Open Live Device Dashboard, Deploy OTA Update, Edit Device Runtime Settings, Inspect Tasks and Scheduler, Browse Device FAT and SD Files, Download Device Crash Report |
| Analysis | Analyze Build Size and Memory, Analyze Crash Dump, Preview FAT Filesystem Assets |
| Development | Open Test Explorer, Browse Library Documentation and Examples, Open Corpus Tools, Inspect and Generate Trie Models |
| Status | Refresh Projects, Show Output, Stop ESP-OS Task |

Configure/build/flash/monitor operations run as VS Code tasks, with their output in the terminal. The ESP-OS Output channel reports project discovery and extension errors. **Stop ESP-OS Task** stops an ESP-OS task; the standard terminal controls are also available.

## SDK and tool paths

Install native **ESP-IDF 6.1.x**, its tools and the matching Python environment. The extension does not use PlatformIO or pioarduino. The Python environment must provide the ESP-IDF dependencies and the ESP-OS YAML dependencies from `tools/python/requirements.txt` in the ESP-OS source tree.

Set **ESP-OS: Source Root** to the ESP-OS checkout or its inner `ESPOS` directory containing `tools/python/espos_config.py` when it cannot be found automatically. A standalone generated project may need this path for native Project Creator or QEMU. UI Creator uses its installed runtime independently. Build the other native desktop tools separately, or point the corresponding extension setting at an existing executable.

Explicit ESP-OS path settings override the generated project's ESP-IDF/CMake settings, followed by the environment. Existing `.vscode/settings.json` toolchain values are read without replacing that file. Selecting a different SDK should also select its matching Python environment and tools directory.

The selector saves all three paths together. When ESP-IDF Installation Manager (EIM) has registered the selected SDK, the extension can use that exact installation's Python and tools instead of unrelated global defaults. EIM's package directory is normalized to the root expected by `idf_tools.py`. Explicit `espos.pythonPath` and `espos.toolsPath` selections take priority. Missing SDK/Python paths produce a message directing you to **ESP-OS: Select ESP-IDF and Python**.

Example workspace settings, using forward slashes on Windows:

```json
{
  "espos.sourceRoot": "C:/development/ESP-OS/ESPOS",
  "espos.idfPath": "E:/esp/v6.1.1/esp-idf",
  "espos.pythonPath": "C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe",
  "espos.toolsPath": "C:/Espressif",
  "espos.serialPort": "COM3",
  "espos.monitorBaudRate": 115200,
  "espos.flashBaudRate": 460800
}
```

| Setting | Purpose / default |
| --- | --- |
| `espos.sourceRoot` | ESP-OS source tree used for Project Creator and QEMU helpers |
| `espos.projectCreatorPath` | Optional explicit Project Creator executable |
| `espos.uiDesignerPath` | Optional UI Creator executable override; empty prefers the runtime included in the VSIX |
| `espos.traceViewerPath` | Optional Trace Tools executable override; empty uses the bundled viewer |
| `espos.idfPath` | ESP-IDF installation directory |
| `espos.pythonPath` | Matching ESP-IDF Python executable |
| `espos.toolsPath` | ESP-IDF tools root (`IDF_TOOLS_PATH`) |
| `espos.serialPort` | Device serial port, for example `COM3` or `/dev/ttyUSB0` |
| `espos.monitorBaudRate` | Serial monitor baud rate; `115200` |
| `espos.flashBaudRate` | Flash upload baud rate; `460800` |
| `espos.buildDirectory` | Optional native build directory override, relative to the selected project; empty uses the `espos` CMake preset's `binaryDir`, then `build` |
| `espos.qemuTracePort` | QEMU live trace TCP port; `45678` |
| `espos.qemuGdbPort` | QEMU debugger TCP port; `3333`, distinct from the trace port |
| `espos.qemuPath` | Optional complete Espressif QEMU executable override; empty uses the installed emulator |
| `espos.desktopToolPaths` | Optional executable overrides keyed by `workbench`, `crawler`, `wikipedia`, `generator`, `keyboard`, `fuzzer`, `gbu` |

The embedded editor, UI Creator, Trace Tools, QEMU and its graphics viewer are included in the VSIX. Initial ESP-OS project creation, generated-project regeneration and **Open Desktop Project Creator** require a native Project Creator build; loading existing projects requires its `--load-project` support. The extension prefers its compatible build under `ESPOS/build/project-creator-vscode` when available, then searches the normal tool builds. Firmware builds and debugging use the selected ESP-IDF installation and its toolchain.

**Open UI Designer** launches the installed UI Creator directly for both source and generated projects, with the selected directory as its receiving project. It requires no SDK or separate desktop Project Creator to open. Session state stays under the project's `.creator/ui/`, keeping the installed runtime unchanged. Existing exported designs reopen from `components/GeneratedUI/project.json`; **File â†’ Send UI to ESP-OS** returns the design to that project. To run the returned UI, select the Full profile and enable LVGL in the embedded settings, then configure/build; generated projects also need regeneration to apply those settings. Opening the designer does not change them. The optional `espos.uiDesignerPath` setting overrides the installed executable; development launches can fall back to the source checkout's staged runtime.

## YAML editing and validation

Install [YAML by Red Hat](https://marketplace.visualstudio.com/items?itemName=redhat.vscode-yaml) for completion, hover help and schema diagnostics in `espos.yaml`. ESP-OS contributes its bundled schema using the [YAML extension's `yamlValidation` contribution point](https://github.com/redhat-developer/vscode-yaml#using-the-yamlvalidation-contribution-point); editor completion does not require downloading a schema from a server.

The schema covers profiles, libraries, LVGL, boot branding, tracing, SNTP, MQTT, DDNS, UPnP, optional services, FAT storage, I2C and configured sensor drivers. It permits unknown fields for compatibility with newer ESP-OS versions. **ESP-OS: Validate Project Configuration** invokes the project's native Python validator, which is authoritative for supported fields, processor capabilities, dependencies, pin conflicts, local files and credential requirements. Completion alone does not establish that a hardware configuration is valid.

Keep passwords and private keys in the ignored local files referenced by ESP-OS configuration, not in extension settings. Quoted `"#RRGGBB"` values are required for boot colors because unquoted `#` starts a YAML comment.

## Trace Tools

Run **ESP-OS: Open Trace Tools** or click **Trace tools** in the sidebar to open the bundled LVGL trace viewer in its native window. It works for source projects, generated projects and standalone capture viewing, without an SDK, source checkout or desktop Project Creator. The selected serial port/monitor baud and `espos.qemuTracePort` prefill its controls; opening the viewer does not connect automatically. Use its Open/Save controls for captured `.etrace` files and its serial Connect button for hardware capture.

**ESP-OS: Connect Trace to QEMU** opens the same viewer and connects to `127.0.0.1` on the selected QEMU trace port (default **45678**). This attaches to an existing relay without restarting QEMU. To receive live events, enable both recorder and console streaming in the embedded Tracing page, save/apply those settings, and run a traced application. The viewer's Demo action displays simulated data explicitly. `espos.traceViewerPath` can select a different compatible executable for development; installed runtimes are used by default.

## QEMU and tracing

**Build and Run in QEMU** currently supports **ESP32-S3**. It uses the ESP-OS QEMU helpers and a separate `.creator/qemu` configuration, SDK configuration and native build directory. Hardware `sdkconfig` and the normal hardware build directory remain separate. The desktop graphics viewer provides mouse-driven touch.

The QEMU trace port defaults to **45678** and is configurable through `espos.qemuTracePort`. When recorder and console streaming are enabled, **Build and Run in QEMU** passes the bundled Trace viewer to the runner and opens it connected to the same relay port. An explicit `espos.traceViewerPath` also requests a viewer. QEMU, its ROM images and the graphics viewer are installed with the extension. **Verify QEMU Installation** checks the selected executable/version and ESP32-S3 support without booting a VM. A port already in use must be changed or released before starting another session. Selecting or regenerating a project does not stop an existing QEMU session.

Run **ESP-OS: Build and Debug in QEMU** to build the isolated firmware, start QEMU paused at reset, and connect the Microsoft C/C++ debugger using the GDB from the selected ESP-IDF tools. Set breakpoints, then press **Continue** to boot. Use hardware breakpoints (up to two) for code in mapped flash. The Debug Console, variables, registers, call stack and stepping use the normal VS Code debugger. The framebuffer window appears when the guest initializes its display. Stopping the debug session stops the emulator task created for that session. Cancelling startup also stops only that task.

### QEMU debugger and breakpoints

Open **ESP-OS: Open QEMU Debugger**, or choose **QEMU debugger and breakpoints** in the ESP-OS sidebar. Add a source breakpoint by file and line, use **Add current line** for the last active editor location, or enter a function such as `app_main`. Add conditions to stop only when an expression is true. Each breakpoint has enable/disable, condition, reveal-source and remove controls. The panel shows GDB verification results when connected and explains an unresolved breakpoint when the adapter supplies a reason.

Click **Build and debug** to build and connect, then **Continue** to run to a breakpoint. Use **Pause**, **Step over**, **Step into**, **Step out** and **Stop** in the panel or the standard debug toolbar. **Run and Debug** opens VS Code's variables, watch expressions, call stack and breakpoint view; use the Debug Console for GDB expressions. Execution controls affect only the active ESP-OS QEMU session.

The panel uses the same persisted breakpoint objects as the editor gutter and VS Code Run and Debug view. Click the editor gutter or press **F9** to toggle a breakpoint; it appears in the panel automatically. Existing hit-count and logpoint settings are retained when toggling a breakpoint or editing its condition. Opening the panel and editing breakpoints do not start a build or emulator.

For **F5**, use **ESP-OS: Configure QEMU Debugging (F5)** or the panel's **Configure F5** button. Save the edited `.vscode/launch.json`, select the **ESP-OS: QEMU (GDB)** profile for your project, then press F5. The command adds a project-specific profile while preserving comments, existing configurations and undo history. Profiles resolve the selected SDK, GDB, ELF and ports at launch time, so paths do not become stale when the SDK changes. You can also create a configuration with type `espos-qemu` and request `launch`; omit `project` to follow the selected ESP-OS project. Breakpoints may be created before startup and remain available for later sessions.

The debugger listens on **127.0.0.1:3333** by default; change `espos.qemuGdbPort` when needed. Its port must differ from the live trace port. The debug task checks port availability before its build, and never attaches to an unrelated session on an occupied port. Readiness is recorded for the specific newly launched process/session, rather than inferred from an arbitrary open port. An explicit `qemu-debug` task can also start the paused server for a manually configured GDB client. The source project itself is supported without generated `project.json` metadata; both source and generated projects retain their hardware YAML and SDK configuration.

This uses [Espressif's ESP32-S3 QEMU debugging model](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/tools/qemu.html) and the [VS Code C/C++ remote GDB adapter](https://code.visualstudio.com/docs/cpp/launch-json-reference). The installed emulator is the pinned `esp_develop_9.2.2_20260417` release, with its corresponding source URL, checksum and original licenses included. It does not emulate ESP32-P4 or physical Wi-Fi/radio behavior.

## Device Workbench

The sidebar's **Device management** group opens one native-themed editor with Health, Settings, OTA, Scheduler, Files and Crash tabs. Opening it is offline. Enable the firmware HTTP administration service and its required services in Project Creator, provide the device's bearer-token file, regenerate/build and upload the firmware. Existing firmware needs rebuilding for the new file-management and scheduler routes described in [the administration API](../../docs/services.md).

Enter the device HTTP/HTTPS origin and click **Connect**. **Discover** sends bounded DNS-SD queries for local HTTP/HTTPS services; choosing and connecting to a result remains explicit. The administration token is entered in a masked VS Code prompt and saved in SecretStorage, separately from project settings and webview state. **Change token** and **Forget token** manage it. HTTPS verifies certificates; choose your trusted device CA when using a private CA. HTTP is available for the firmware's configured LAN mode.

- **Health:** uptime, heap/PSRAM, reset reason, application readiness, MQTT outbox counters and OTA state. Start live polling explicitly for two-second samples and bounded charts; Stop, Disconnect or closing the panel stops polling. Reconnecting starts a new history.
- **Settings:** load/save public JSON records, including MQTT overrides. Wi-Fi and MQTT credentials use masked native prompts and write-only secret routes. Wi-Fi changes remain pending until a later reboot verifies the new connection; saving credentials does not reboot immediately.
- **OTA:** submit an HTTPS firmware URL or request the configured default, then poll progress. Image signatures, versions, available partitions and application readiness are checked by the existing firmware service. Reboot is an explicit action. This workflow requests the device to fetch the URL; it does not start an implicit firmware-hosting server.
- **Scheduler:** inspect managed TaskScheduler records and CronScheduler jobs, then pause/resume/cooperatively stop a selected cron job. IDs remain decimal strings without JavaScript integer rounding. Task stack bytes represent the configured stack budget; they are not per-task measured high-water marks. Disabled optional task management appears as an empty task list.
- **Files:** browse the mounted FAT/SD volume, upload/download files and remove individual regular files. Transfers are limited to 64 KiB and paths remain relative to the mount. Listing is bounded to 64 immediate entries and indicates truncation. Overwrites use the firmware's staged backup/restore transaction; see its documented FAT power-loss behavior. Directory creation and recursive deletion are not supported.
- **Crash:** download a stored report without erasing it, then open the analyzer and choose the matching application ELF. Stored crash downloads retain the firmware's 64 KiB limit.

Only explicit controls issue settings, update, reboot, scheduler or filesystem mutations. Missing/disabled firmware routes report their HTTP status rather than claiming an action succeeded. The extension does not automatically connect, discover, update firmware, or open a serial port when activated.

## Build, crash and filesystem analysis

**Analyze Build Size and Memory** reads an existing build's map through the selected ESP-IDF Python `esp_idf_size` package. It shows memory-region usage/capacity, component sizes and source-object sizes. The first report becomes a per-map baseline; later reports show additions, removals and byte changes. **Save baseline** replaces it. Choose another map for an existing QEMU build or another build directory. Analysis never configures or rebuilds firmware. Export saves a local JSON report.

**Analyze Crash Dump** runs the selected SDK's `esp_coredump info_corefile` with an explicit local dump, matching ELF and SDK-pinned GDB. It supports the SDK's automatic raw/ELF/base64 detection, displays decoded output and opens source locations. No serial/flash read is attempted when a file is absent. The core file must match the application ELF; missing SDK tools, invalid dumps and mismatches are reported by the tool. Reports stay local.

**Preview FAT Filesystem Assets** reads `fat_filesystem.content_directory` and partition size from the selected project's YAML. It lists nested files, counts source bytes, and identifies unsupported FAT filenames, links and obvious capacity overflow. Preview totals exclude filesystem metadata and padding; the native image builder validates the final image. **Build filesystem image** uses the existing native build, which already packs configured host content. Normal flashing replaces that data partition. Large directory previews and display lists are bounded and label partial results.

## Tests, libraries and corpus tools

**Open Test Explorer** discovers host-native library contracts, CMake/CTest suites, Python suites, configured CTest cases and available keyboard/corpus .NET tests. Run selected suites in the standard Testing view. Results and process output appear there, with source links. Host suites configure/build into isolated test outputs as needed; discovery never runs tests, flashes devices or starts QEMU. Cancel terminates only the selected run's process tree. Firmware/hardware suites are excluded from automatic host discovery. Native C++ tests need your normal CMake/compiler environment; .NET suites need the .NET SDK.

**Browse Library Documentation and Examples** searches local component documentation and examples. Open documentation or source directly, or copy a known example into the project's `examples` directory. Existing files are preserved and the library/dependency source remains unchanged. Driver setup stays in application code.

**Open Corpus Tools** provides launchers for Corpus Workbench, Corpus Crawler, Wikipedia Corpus, NgramTrie UI, Keyboard Simulator, GBU Fuzzer and GBU Tester/Regression. They use existing saved settings/file selectors. These .NET tools come from the selected ESP-OS checkout and its pinned AdvancedKeyboard dependency; unlike QEMU/UI Creator/Trace, their binaries are not copied into the VSIX. A missing executable can be built from its available project when you explicitly launch it. Configure `espos.desktopToolPaths` for alternate built executables.

The ESP-OS Windows setup installs this extension and **Corpus Workbench**
automatically. The LVGL UI Creator setup also installs the same shared Workbench.
The raw VSIX is the extension payload and has no executable installation hook;
use the ESP-OS setup for automatic Workbench installation. **Open
Corpus Tools â†’ Corpus Workbench** also detects the per-user installation under
`%LOCALAPPDATA%/Programs/CorpusWorkbench`; an available source binary or explicit
executable override retains priority. The installed Workbench needs no .NET SDK
or source build.

**Inspect and Generate Trie Models** validates NGTR v2/v3/v4 files, shows their size/budget, hashes, unigram/bigram/trigram counts and sample entries. Generation selects corpus files/directories, language, workers and byte budget (64 KiB by default), and runs the canonical generator in low-memory mode as a VS Code task. Common/adjacent spelling scoring uses the existing GBU CLI; full fuzzing and threshold regression are available through the desktop launchers. Heavy jobs run only when requested, and their progress appears in task terminals.

**Remove offensive words** is checked by default in trie generation, Corpus
Workbench and UI Creator. It uses the selected language's list and remembers
your choice. Matching words and phrases are excluded from all n-gram orders
before counting; removals reset context and cache identities include the list
contents. Regenerate an existing trie to apply the setting. The lists are curated
starter data, with source and review notes bundled alongside the generation tool.

## Task integration

Use the contributed `espos` task type in `.vscode/tasks.json`. The action runs against the selected project unless `project` specifies another project directory.

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "label": "ESP-OS build",
      "type": "espos",
      "action": "build",
      "group": { "kind": "build", "isDefault": true },
      "problemMatcher": ["$gcc"]
    },
    {
      "label": "ESP-OS flash",
      "type": "espos",
      "action": "flash",
      "serialPort": "COM3",
      "problemMatcher": ["$gcc"]
    }
  ]
}
```

Task actions are `configure`, `build`, `flash`, `monitor`, `menuconfig`, `validate`, `qemu` and `qemu-debug`. Optional `project`, `serialPort` and `buildDirectory` values override the selected project/task defaults.

## Trust and execution

The extension runs in trusted filesystem workspaces. Untrusted and virtual workspaces are unsupported. Activation discovers projects and displays status; it does not automatically build, flash, start QEMU or connect to a serial port. Requested commands run project/SDK tools on the workspace extension host with explicit argument lists. The extension does not collect telemetry.

Building a generated Full project may fetch its pinned AdvancedKeyboard dependency through the existing ESP-OS setup helper. SDK component management may also need network access. Those operations are part of the requested native build rather than extension activation.

## Develop and verify

```powershell
npm ci
npm test
python -B -m unittest discover -s tests -v
npm run test:host
npm run package
```

The host smoke test opens an isolated VS Code instance using the installed executable; set `VSCODE_EXECUTABLE` if it is installed elsewhere. It renders the actual embedded Libraries/LVGL pages, edits and saves a fixture source project, checks generated-project settings, and runs a read-only validation task. It does not flash hardware or start QEMU.

It also renders the QEMU debugger, adds/edits native source and function breakpoints, checks synchronization with external breakpoint changes, and verifies that F5 profile creation preserves an existing commented `launch.json`. The separate `tests/run_debugger_smoke.py` exercises the Microsoft C/C++ debug adapter against a private QEMU instance using copies of existing firmware images. It uses temporary loopback ports and leaves the original firmware and running sessions untouched.

The workbench host checks render all device/analysis/tool views, exercise authenticated requests against an owned loopback mock, verify SecretStorage isolation, discover real library tests/examples, copy an example into a fixture, and inspect an existing trie. Device client tests verify real HTTPS certificate handling. Firmware administration tests cover auth, paths, uploads, scheduler IDs/actions and existing service behavior; ESP-IDF object checks compile both HTTP-only and all-service configurations. These checks do not update a physical device.

Open this extension directory in VS Code and use its extension development launch configuration to debug it. Node tests exercise project/path handling, task construction, the YAML schema and the comment-preserving configuration model; Python runner tests cover native command preparation. Hardware flashing, panel behavior and a live QEMU session require separate integration checks with the selected tools and device.

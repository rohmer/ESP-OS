# LVGL UI Creator in ESPOS

ESPOS builds the editor from
[`rohmer/LVGL_UI_Creator`](https://github.com/rohmer/LVGL_UI_Creator), using the
`Master` branch configured in `ESPOSBundle/upstream.json`. Each normal build
fetches and fast-forwards its independent Git checkout before compiling. Local
edits, unexpected origins, divergent history and conflicting files stop the
update without resetting, cleaning or stashing user data.

Paths relative to the ESPOS firmware directory:

| Purpose | Location |
| --- | --- |
| GitHub source checkout | `third_party/LVGL_UI_Creator` |
| Build adapter | `tools/LVGL_UI_Creator/ESPOSBundle` |
| Native build | `build/ui-creator-github/native` |
| Built executables | `build/ui-creator-github/bin` |
| Runtime used by Project Creator | `tools/LVGL_UI_Creator/ESPOSBundle/runtime/windows-x64` |

The historical source snapshot in this directory is preserved, including its
unpublished changes. `ESPOS-SOURCE.json` describes that original snapshot; it is
not the current build revision. The Git checkout stays separate and clean.

`ESPOSBundle/Adapter` adds the ESP-OS project binding and export actions at build
time. It checks the upstream source anchors before generating its three editor
overlays; it never patches the checkout. The editor, code generators, tools and
assets come from GitHub. ESPOS maintains the export glue and Grasp-aware firmware
deployment resources locally so generated UIs retain PSRAM-capable JSON
allocations. AdvancedKeyboard remains an independently pinned dependency; export
compatibility headers are generated snapshots, not another maintained copy.
The startup adapter and CMake hooks come directly from ESPOS's current
`Keyboard/GeneratedUIStartup.cpp` and `Keyboard/CMakeLists.txt`. Resource generation
checks their boot-screen and readiness entry points before packaging the editor.

The Windows editor is staged at `ESPOSBundle/runtime/windows-x64/UICreator.exe`. It includes
SDL3, required native tools and DLLs, fonts, language models, firmware-project
helper assets, and third-party license notices. Project Creator launches this
copy for its selected ESPOS project; use the editor's ESP-OS export action to
send the design back to that project.

Project Creator opens the editor with the selected project and output format.
In the editor, **File > ESP-OS output format** selects **Compiled C** or
**Protobuf + libraries**; **File > Send UI to ESP-OS** exports to
`components/GeneratedUI` in that project. Both modes preserve the editable
`project.json` with embedded assets. Previous generated exports are backed up
under `.creator/ui/backups`; handwritten additions are preserved, and name
collisions are rejected.

Compiled C emits native LVGL initialization code. Protobuf emits a real
flash-linked `project.pb`, the document decoder, and the required runtime
libraries. The Protobuf mode requires C++ exceptions, RTTI, and more RAM than
the compiled C mode. The export adds the build configuration required by the
chosen mode.

Both modes fit the complete application to the actual display, preserving its
aspect ratio and centering unused space with the canvas background color. A
1024x600 design fits an 800x480 panel without rewriting the authored canvas,
fonts, images, widget coordinates or model assets. Resize and rotation always
recompute from the original screen baseline. Compiled C includes a small ESP-OS
viewport wrapper; Protobuf uses the same shared helpers in its runtime. Managed
keyboards use inverse-mapped logical bounds so they scale once with the UI.
Manually positioned widgets retain their authored geometry within that UI.

The screen geometry bridge is scoped to the pinned LVGL 9.6 ABI: public LVGL
size setters deliberately ignore screen roots. The bridge changes only logical
screen coordinates and follows LVGL's resize-event/layout sequence; physical
display resolution and driver buffer dimensions stay unchanged. Temporary
transform draw pixels use ESP-OS's Grasp draw-memory owner. Textarea, supported
widget input and Unicode popup coordinate corrections are generated as audited
build-directory source copies. SDK and pinned keyboard source trees stay clean;
the generated compatibility manifest records input/output hashes.

To launch it directly:

```powershell
./ESPOSBundle/Run.ps1
```

To attach the editor to an ESPOS project directly:

```powershell
./ESPOSBundle/Run.ps1 --espos-project 'C:/Projects/MyESPOS' --espos-format c
```

Use `--espos-format protobuf` for Protobuf output. An existing design path may
follow those options. For automation, add `--espos-send-and-exit` and the design
JSON path; the command validates the design and sends it before exiting.

To rebuild on Windows, install the Visual Studio C++ desktop workload, CMake
3.24 or newer, Ninja, Python 3.10 or newer, and Rust/Cargo. From this directory:

```powershell
./ESPOSBundle/Build.ps1
```

The default build directory is `ESPOS/build/ui-creator-github`; generated native
build products are separate from the Git checkout. `-BuildDirectory`, `-RuntimeDirectory`,
`-Configuration`, and `-Jobs` can override these defaults. A private Rust install
can be selected with `-CargoExecutable`, `-CargoHome`, and `-RustupHome`; paths are
used only by the build process and are not required by the running editor.
The pinned Cargo dependencies may require an initial download if not cached.

Use `-Offline` to build the existing verified checkout without fetching. The
AdvancedKeyboard submodule must already be initialized in this mode. Online
builds initialize the revision pinned by the upstream repository; the firmware's
independent AdvancedKeyboard checkout is not changed.

Successful builds automatically publish the editor, DLLs, native tools, fonts,
models and licenses to the runtime Project Creator launches. The manifest records
the Git repository, branch, built commit and ESP-OS adapter resource hashes.
Staging also runs for no-op builds,
so an outdated runtime is repaired even when compilation is already current.
Incomplete or failed builds preserve the working runtime. Mapped EXE/DLL files
are retained under backup names when replacement requires it.

The shipped Visual Studio `UICreator.sln` delegates x64 Build/Rebuild to the same
GitHub build and opens the bundled executable when debugging. CMake builds from
this directory also use the adapter by default on Windows; configure with Ninja.
`-NoStage` and `-DependenciesOnly` explicitly skip runtime publication.

The native project-generation helper is built from the same GitHub source.
Font/image conversion and ESP-OS export are native C++ operations. For standalone
cross-platform builds, use the Git checkout's `BUILD.md`. The preserved snapshot
can be configured explicitly with `-DUICREATOR_ESPOS_GITHUB_SOURCE=OFF` when
recovering unpublished local changes.

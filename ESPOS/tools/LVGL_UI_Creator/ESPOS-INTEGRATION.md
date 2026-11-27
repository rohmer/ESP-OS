# LVGL UI Creator bundled with ESPOS

This directory contains the maintained LVGL UI Creator source, vendored native
dependencies, licenses, and the working-tree changes present when it was copied.
`ESPOS-SOURCE.json` records the original revision and source-file hashes. Git and
IDE state, existing builds, caches, corpora, and private project settings were
not copied. The original checkout is independent of this bundled copy.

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

The default build directory is `ESPOS/build/ui-creator`; generated build products
are kept out of the source copy. `-BuildDirectory`, `-RuntimeDirectory`,
`-Configuration`, and `-Jobs` can override these defaults. A private Rust install
can be selected with `-CargoExecutable`, `-CargoHome`, and `-RustupHome`; paths are
used only by the build process and are not required by the running editor.
The pinned Cargo dependencies may require an initial download if not cached.

The supplied Windows project-generation helper is a prepared upstream runtime.
Font/image conversion and ESP-OS export are native C++ operations. The standard
cross-platform source build and packaging instructions remain in `BUILD.md`.

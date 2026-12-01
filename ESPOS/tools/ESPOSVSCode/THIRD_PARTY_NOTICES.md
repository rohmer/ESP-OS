# Runtime dependency notices

The extension bundle includes `yaml` and `jsonc-parser` at the exact versions
recorded in `package.json` and `package-lock.json`. Their original MIT license
texts are included unchanged in `licenses/yaml.LICENSE` and
`licenses/jsonc-parser.LICENSE`.

The Windows x64 VSIX also includes the staged LVGL UI Creator runtime under
`runtime/ui-creator/windows-x64`. Its executable, helper programs, libraries,
fonts, language models and project tools are copied from its verified runtime
manifest without changing their contents. Original notices are included under
that runtime's `licenses/`, `fonts/builtin/` and language-model directories,
including `licenses/LVGL_UI_Creator-LICENSE` and
`licenses/THIRD_PARTY_NOTICES.md`. Each included asset retains its own terms.

The Windows x64 VSIX also includes ESP-OS Trace under
`runtime/trace/windows-x64`, with its hashed runtime inventory, original LVGL
license, runtime notices and documentation. It uses LVGL's native Win32 backend.

The Windows x64 VSIX includes the unmodified pinned Espressif QEMU package
under `runtime/qemu/windows-x64/qemu`, plus the ESP-OS framebuffer viewer
and its CRT dependencies under `viewer`. The inventory preserves the official
package hashes, `UPSTREAM.json`, `FILES.json`, GPL/LGPL texts in
`licenses/COPYING` and `licenses/COPYING.LIB`, and the exact corresponding
source URL in `licenses/SOURCE.txt`. The viewer's LVGL and Microsoft runtime
notices are in `viewer/licenses`.

The Microsoft C/C++ extension is listed as an extension-pack member and keeps
its own installation and terms; its binaries are not copied into this VSIX.
ESP-IDF and its GDB/compiler tools are selected separately and retain their
own licenses.

# Managed keyboard viewport in compiled-C exports

This native MSVC suite links the real LVGL 9.6 and AdvancedKeyboard libraries
from the maintained Creator build. Pass an ESP-OS compiled-C export of the
unchanged 1024x600 authored fixture containing textarea 0 and managed keyboard 1.
The test compiles the exported C sources and uses the same `ui_init`/`ui_deinit`
wrapper definitions as the generated ESP-IDF component.

```powershell
cmake -S ESPOS/tests/managed_keyboard_c_viewport -B build/managed-keyboard-c-native -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -Dgenerated_ui=C:/path/to/exported/GeneratedUI
cmake --build build/managed-keyboard-c-native
ctest --test-dir build/managed-keyboard-c-native --output-on-failure
```

Run from an x64 MSVC developer shell after building the bundled UI Creator.
The suite exercises 800x480, 1024x600 and portrait startup, pointer-driven typing
and suggestions, Enter/dismiss/reopen, live resize/rotation, idempotent startup,
callback cleanup, and unchanged authored/generated source files. Ordinary
manually placed keyboard export behavior is covered by `UICreatorESPOSExportTests`.

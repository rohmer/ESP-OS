# Managed keyboard viewport integration

This suite loads the unchanged authored 1024x600 `project.pb` currently used by
`my_espos`, including its selected prediction trie and actual textarea (object
ID 0). It recompiles the maintained ESP-OS deployment runtime and serializers,
and links the existing real native LVGL 9.6, AdvancedKeyboard and codec libraries.
No application assets, hardware, serial ports or editor settings are changed.
Each run checks that the input file's bytes are identical afterward.

Build from an x64 Visual Studio developer environment after building UI Creator:

```powershell
cmake -S ESPOS/tests/managed_keyboard_viewport -B build/managed-keyboard-viewport-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/managed-keyboard-viewport-native
ctest --test-dir build/managed-keyboard-viewport-native --output-on-failure
```

`project_pb` can select another copy of this authored fixture. `adapter`,
`creator` and `creator_build` select the maintained deployment sources, pinned
Creator checkout and existing native build. Deployment serializers are compiled
together because their Grasp-aware JSON types differ from the ordinary desktop
serializer ABI; only the real LVGL, keyboard and wire-codec libraries are reused.

The three starting displays are 800x480, 1024x600 and 480x800. Checks cover:

- The complete logical 1024x600 screen fits uniformly inside the display,
  including its font pixels. Focusing the real field opens a keyboard within
  that fitted canvas, with the target above it. Authored canvas metadata stays
  1024x600.
- Actual LVGL pointer taps type `th`, select the model's `the` suggestion, and
  press the current Enter key to dismiss it.
- Repeated dismissal/reopening, a scrolled parent, live display resizing and
  90-degree rotation retain valid keyboard bounds. Resizing a dismissed keyboard
  keeps it dismissed.
- An explicit serialized keyboard with `screenManaged: false` retains its authored
  position and size through focus and resize.
- A temporary two-screen fixture derived in memory fits an 800x200 display,
  then repeatedly unloads, enlarges and recreates the screen. The authored
  keyboard stays 240 logical pixels high; root fit factors return exactly to
  200/256 or 256/256 rather than compounding, and logical font metrics stay stable.
- Destroying the runtime and then resizing the display verifies callback cleanup.

This is a native geometry/input/lifecycle test. Physical RGB scanout, touch
calibration, PSRAM pressure and radio behavior remain board-level checks.

# Full UI scaling and input proof

This suite uses the real pinned LVGL 9.6 software renderer and AdvancedKeyboard.
LVGL's two allocator implementation files are rebuilt with a 64 KiB base arena
and zero expansion; every other widget/font ABI option matches the cached
Creator libraries. The production `LvglMemoryPool` supplies its 512 KiB sliced
widget pool. The production `LvglDrawMemory` supplies layer pixels through Grasp,
using explicit `Internal` placement for this native test. Firmware requires PSRAM.

The build generates audited textarea, keyboard, arc, button-matrix, chart,
table and dropdown input compatibility copies with
`Runtime/compat/ScalingInputCompat.py`, records their hashes in a manifest, and
links them ahead of the cached libraries. SDK and pinned dependency sources are
read only. Removing those copies reproduces the transformed caret, selection and
Unicode popup anchoring failures.

Run in an x64 Visual Studio developer environment after building UI Creator:

```powershell
cmake -S ESPOS/tests/ui_scaling -B build/ui-scaling-proof-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/ui-scaling-proof-native
ctest --test-dir build/ui-scaling-proof-native --output-on-failure -V
```

The production `ScreenViewport.h` fits a real LVGL screen root, including its
audited logical-size bridge. Both tests retain the actual 64,000-byte RGB565 partial draw capacity: 40 rows at
800x480, or 66 rows at 480x800. A 1024x600 logical canvas is fitted uniformly at
200/256 or 120/256. The tests check rendered font pixels, four image quadrants,
physical pointer hits on a far-bottom/right button, the production managed
keyboard helper, exact caret/selection positions, physical Unicode popup layout,
highlighting while sliding and release-to-insert behavior. Actual pointer input
also selects a button-matrix cell, table cell, dropdown option and arc value;
the existing slider inverse mapping is checked to prevent a double transform.

The current maximum individual layer allocation is 260,568 bytes in landscape
and 628,672 bytes in portrait. With the extra controls, peak outstanding layer
pixels total 268,568 and 636,672 bytes respectively. Both finish with zero outstanding
pixels, zero allocation failures and matching allocation/free counts after
`lv_deinit()`. Neither allocates a full authored-frame surface. These are layer
scratch figures, not total application RAM or physical-board latency results.

Rendered BMP previews are written beside the executable's working directory.
Actual unchanged Protobuf project/lazy-screen coverage is separately maintained
in `tests/managed_keyboard_viewport`; compiled-C coverage is in
`tests/managed_keyboard_c_viewport`.

# LVGL widget-pool regression

This native suite compiles the real LVGL sources with a 64 KiB builtin arena
and zero pool expansion, matching the device allocator configuration. It uses
real Grasp storage with explicit `Internal` placement on the host; automatic
firmware placement remains `RequireExternal` and has no internal fallback.
No board or network connection is required.

```powershell
cmake -S ESPOS/tests/lvgl_memory -B build/lvgl-memory-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/lvgl-memory-native
ctest --test-dir build/lvgl-memory-native --output-on-failure
```

The test first reproduces TLSF's rejection of a single 512 KiB pool, then
registers the production owner's eight 64 KiB slices. It verifies failed PSRAM
allocation, partial-registration rollback in reverse order, idempotent attach,
128 KiB of allocations inside the Grasp backing storage, real textarea widgets,
and repeated normal/early-exit cleanup with storage alive through `lv_deinit()`.
An injected registration failure still delegates every successful add/remove
to real LVGL. The LVGL source path can be changed with the `creator` CMake option.

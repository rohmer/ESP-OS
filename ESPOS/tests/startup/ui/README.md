# LVGL boot screen and startup readiness contracts

These host tests compile the production CrowPanel startup, QEMU keyboard startup
and generated-UI startup (hardware and QEMU) against controlled asynchronous
TaskScheduler/LVGL fakes. No board, display or network is required.

```sh
cmake -S ESPOS/tests/startup/ui -B build/startup-ui -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-ui --config Release
ctest --test-dir build/startup-ui -C Release --output-on-failure
```

Use C++20 and CMake 3.22+. On Windows use a Visual Studio developer terminal.
The directory can also be included in the parent startup test project.

Each executable checks the same startup lifecycle contracts (four original
hardware/QEMU/authored variants plus three branded hardware/QEMU variants):

- Accepted task creation reports `Starting`, never `Ready`.
- A blocked display initialization keeps the service pending.
- Display/UI success publishes `Ready`; duplicate starts reuse the same task.
- Task creation, display allocation, board/touch initialization and UI failures
  retain their native error and never report ready.
- Stop waits for LVGL deinitialization before releasing the scheduler record.
- A stop timeout retains the record, prevents restart and permits a later retry.
- Cancellation before the worker runs touches no LVGL resources.
- Completed records are released, and a later startup can succeed.
- The early boot phase refreshes its first frame before publishing display
  readiness, without creating input devices, a keyboard or authored application.
- Status sent before display readiness is retained; text is copied, bounded and
  truncated at a UTF-8 boundary. Percent is clamped and moves only forward.
- Every LVGL call stays on the owning UI task while status arrives from another
  thread. Application startup reuses that same display/task.
- The boot overlay remains above authored top-layer popups until explicit
  handover, including a painted 100% frame before the application becomes visible.
- A provisional optional-service error can be acknowledged by successful finish.
- Input/application failure leaves a red boot screen and the renderer alive.
- Application-only stop deletes its widgets before returning, while keeping the
  output renderer alive; a second boot/application startup reuses the task.
- Cancelling a queued application phase creates no application borrowers.

The branded variants include the generated `espos_boot_screen.h` contract from
the test fixture. They check a UTF-8 title, all seven configurable colors,
selected error colors, original flash-pixel ownership, and tall/wide logos.
Logo fitting is checked at 800x480, 1024x600 and both portrait orientations;
the image stays above a single ellipsized title and clear of live status and
progress. A long-title fixture checks the one-line/height limits. Missing-logo
defaults retain the original colors and layout, while a failed LVGL image
allocation preserves the normal startup failure/cleanup behavior.

`begin_startup()` and `stop_startup()` are serialized task-context lifecycle
APIs. `startup_status()` is a synchronized snapshot and may be read from another
task. A stopped/failed task still owns its scheduler record until successful
`stop_startup()`. The compatibility `start_keyboard()` entry point is asynchronous
and logs immediate task-creation errors.

`begin_boot_screen()` starts panel output only. `begin_startup()` subsequently
attaches required touch input and initializes the application. Touch failure is
propagated through application readiness while the boot overlay stays visible.
The legacy `begin_startup()` path still initializes output, input and application
together. The worker uses `lv_deinit()` to release display-owned panel state after
output setup failure or a cooperative whole-display stop.
The fakes exercise that error boundary; they do not rasterize glyphs/transformed
pixels or validate real panel voltages,
touch wiring, SDK interrupt teardown, QEMU framebuffer transport, or first-frame
latency on hardware.

The additional `CrowPanelAdvance7_TouchPackets` test uses the production GT911
packet decoder. It checks the physical register offsets (record ID at `0x814f`,
X-low at `0x8150`, Y-low at `0x8152`), all 256 status bytes, truncated/null
records, malformed contact counts, little-endian coordinates, panel edges and
release of a previous press after invalid data. It is included automatically
by this suite and its parent startup project. To run only this contract:

```sh
cmake -S ESPOS/tests/startup/ui -B build/advance7-touch -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/advance7-touch --config Release --target crowpanel_advance7_touch_tests
ctest --test-dir build/advance7-touch -C Release -R CrowPanelAdvance7 --output-on-failure
```

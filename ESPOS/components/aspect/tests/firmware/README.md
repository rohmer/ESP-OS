# Aspect firmware contracts

This isolated ESP-IDF 6.1 project executes Aspect against the real scheduler,
Grasp allocation backend and SDK timers. The native suite uses a host FreeRTOS
test port; this suite exercises the actual worker task and its owned stack/TCB.

Activate the ESP-IDF development environment, then from the workspace root:

```powershell
python ESPOS/components/aspect/tests/run_firmware.py
python ESPOS/components/aspect/tests/run_firmware.py --target esp32p4 --build-only
```

The first command builds ESP32-S3 firmware and verifies its completion in the
bundled Windows QEMU. The second compiles and links the same contracts for P4;
it does not claim P4 runtime verification. Neither command uploads to a board.
`--build-dir` selects an isolated output directory, `--jobs` bounds compiler
parallelism (default 4), and `--timeout` bounds the emulator run (default 60
seconds). Only the emulator child created by this runner is stopped.

Build products and `qemu.log` are written under
`ESPOS/build/aspect-qa-esp32s3` or `ESPOS/build/aspect-qa-esp32p4` by default.
No test binaries, SDK configurations or logs are stored alongside the sources.

The fixture checks:

- Reverse-registration dependency init/start ordering and reverse stop/deinit.
- Allocation-free lifecycle execution after registration, restart and permanent end.
- Pause-before-start, copied/truncated reasons, resume and stop while paused.
- Group readiness gates, stop during polling and timeouts based on elapsed time.
- Optional failure/skipped children and required-dependency failure rollback.
- Reverse cleanup after required start failure.
- `stop()` from a lifecycle callback and `Busy` for callback `end()`.
- Bounded `end()` timeout while a callback is active, followed by successful join.
- Cleanup of callbacks that returned success after exceeding a timeout.
- Best-effort cleanup despite stop/deinit callback failure or a paused flag.
- Missing/circular graph validation, rejected task configuration and unpinned tasks.
- Required external graph/stack placement rejection when PSRAM is unavailable.
- Twenty create/start/end/destroy cycles, a steady-state heap guard and SDK heap integrity.

The fixture uses a 100 Hz FreeRTOS tick to test delays shorter than a tick.
Timeout assertions allow scheduling margin. All callbacks are cooperative and
return; no test assumes Aspect can forcibly interrupt arbitrary user code.
The success sentinel is `ASPECT_FIRMWARE_DONE`.

For a physical board, build this project with its actual target/PSRAM settings
and flash it using your normal ESP-IDF tools. QEMU checks do not establish
physical PSRAM timing, peripheral behavior or worst-case callback latency.

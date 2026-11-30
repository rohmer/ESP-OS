# Startup contracts

Build the actual production graph against Aspect's deterministic native
FreeRTOS port, plus the production UI/Wi-Fi adapters and generated sensor code:

```sh
cmake -S ESPOS/tests/startup -B build/startup-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-native --parallel 4
ctest --test-dir build/startup-native --output-on-failure --output-junit results.xml
```

CMake 3.24+, C++20 and Python 3 are needed. On Windows use an x64 Visual Studio
developer terminal and a short TEMP/TMP directory when the default path is long.

The graph suite runs 512 profile/feature combinations and checks real readiness
barriers, deferred dependency starts, native start errors, asynchronous failure,
timeout, pause/resume, stop/restart, custom application nodes and resource
retention after cleanup failure. A retained UI must prevent trie/storage cleanup
and unsafe reopen until an explicit cleanup retry succeeds. Tests execute the
production `main/StartupPlan.cpp` with the real Aspect state machine.
An early-display gate holds every later service until the first boot frame is
ready. The production progress model is checked for real graph completion,
bounded copied status text, monotonic percentages, extension nodes and retained
failure details during rollback.
SNTP graph contracts also check Cron/network prerequisites, its independent
attempt deadline, and retained Wi-Fi resources after time-worker cleanup fails.
See [SNTP validation](SNTP_VALIDATION.md) for the optional library, Creator and
native SDK/wire results.

The [network service contracts](network/README.md) test the actual automatic
DDNS/UPnP controller's independent asynchronous exchanges, periodic retry,
IP/reconnect changes, stale completions and partial-cleanup retention. Graph
tests ensure both profiles gate application startup on worker readiness and
retain Wi-Fi/SDK resources until network worker cleanup succeeds.

The [MQTT startup contracts](mqtt/README.md) verify Wi-Fi/clock waits, bounded
retry/reconnect, close-after-Agent-join ownership and a real Agent/coreMQTT
keepalive/QoS exchange. Graph tests retain Wi-Fi/SNTP/SDK prerequisites on MQTT
cleanup failure in both profiles.

[UI contracts](ui/README.md) compile all hardware/QEMU/authored startup paths;
[Wi-Fi contracts](wifi/README.md) cover real-event gating, fallback and cleanup;
[sensor contracts](sensors/README.md) compile generated code with the production
configuration runtime and check status/failure propagation.
Managed diagnostic benchmark tests also cover true task completion, parity
errors and cancellation/cleanup retries with a separate predictor workspace.

Separate trace/cron component suites and Python FAT tests cover legacy versus
Aspect-managed wrapper delegation, early cron boot dispatch and mounted-volume
readiness/rollback. These native ports do not model radio or physical display
hardware. Real SDK and emulator reproduction is provided by `run_firmware.py`;
use its `--help` for available cases and isolated build/output locations.
Its graphical cases can capture the actual LVGL boot screen, application
handover and a required-filesystem failure through QEMU's framebuffer.

See [startup documentation](../../docs/startup.md) for the production graph and
readiness definitions, [firmware checks](FIRMWARE.md) for actual SDK/QEMU runs,
and [recorded validation](VALIDATION.md) for results and limits.
The [graphical boot validation](BOOT_SCREEN_VALIDATION.md) records the later
early-screen, progress, handover and Project Creator checks.
The [appearance validation](BOOT_SCREEN_CONFIGURATION_VALIDATION.md) adds title,
color, PNG import, portable assets and branded firmware checks.

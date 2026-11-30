# Optional SNTP validation

Validated on November 27, 2026 with ESP-IDF 6.1.0, native x64 contracts and
ESP32-S3 QEMU. The component, [examples](../../examples/sntp/README.md),
[configuration](../../docs/sntp.md) and [Aspect startup](../../docs/startup.md)
are included in the normal Project Creator export.

## Contract and configuration coverage

- **24 native SNTP scenarios passed.** These compile the production client and
  TCP/IP adapter with deterministic SDK/Task Scheduler/Cron adapters. Coverage
  includes validation, copied configuration, exclusive SDK ownership, offline
  deferral, successful sync, timeout/retry/backoff, request coalescing, daily
  scheduling, manual use, cancellation, partial initialization and retryable
  cleanup. A separate warnings-as-errors compile variant disables
  `LWIP_DHCP_GET_NTP_SRV` and hides the optional DHCP NTP API.
- **44 startup contracts passed**, including 128 profile/feature combinations
  spanning both profiles, SNTP's Cron/Wi-Fi prerequisites, its independent readiness
  deadline and resource retention when cleanup fails. Live Wi-Fi readiness
  tests cover disconnect/reconnect after boot, foreign and lost-IP events,
  stale callbacks after restart and concurrent reads during shutdown.
- **8 new Python SNTP configuration tests passed.** These cover defaults,
  hostname/IPv4 validation, timeout limits, managed/manual modes, dependencies
  and generated header/CMake values. The existing 35 configuration tests also
  pass.
- **10 selected normal Creator suites passed** across SNTP/boot configuration,
  export, regeneration, settings, stale-build guards, Grasp JSON, native
  peripherals, startup and FAT. SNTP and startup generation were rerun after
  the final live Wi-Fi migration changes. Exact previous LF/CRLF adapters
  upgrade with backups; incompatible custom source or destination adapters
  reject managed SNTP before modifying the project.

Native reproduction:

```sh
cmake -S ESPOS/components/sntp/tests/native -B build/sntp-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/sntp-native --parallel 4
ctest --test-dir build/sntp-native --output-on-failure --output-junit results.xml

cmake -S ESPOS/tests/startup -B build/startup-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-native --parallel 4
ctest --test-dir build/startup-native --output-on-failure --output-junit results.xml

python -m unittest discover -s ESPOS/tests/python -p test_sntp_config.py
ctest --test-dir ESPOS/build/project-creator -R 'ESPOS(SntpConfiguration|SntpGeneration|StartupGeneration|Settings|ProjectBuild)$' --output-on-failure
```

On Windows, use the matching Visual Studio developer shell for each existing
CMake build tree. The normal Creator build uses its
[build script](../../tools/ESPOSProjectCreator/scripts/build.ps1).

## Normal executable and generated projects

The normal `ESPOS/build/project-creator/bin/ESPOSProjectCreator.exe` was rebuilt.
An isolated headless run exercises the actual Time tab, both SNTP checkboxes,
Wi-Fi/Task Scheduler/Grasp dependency selection, invalid inputs and manual use
on a target without a Wi-Fi radio. It then exports a project, regenerates with
changed server/timeout settings, verifies application-owned files survive,
and runs the exported configuration generator in managed and manual modes.
Exported production sources are compared byte-for-byte with the checkout;
the root CMake comparison accounts for the generated project's name.
Saved application preferences and existing user projects are not used.

Local evidence:

- `build/sntp-creator-proof.json` records the executable SHA-256, generated
  project, compared files and rendered Time-tab screenshots.
- `ESPOS/build/project-creator/sntp-results.xml`,
  `sntp-config-results.xml` and `sntp-final-results.xml` record the selected
  Creator suites and final focused rerun.
- `build/sntp-native/results.xml` and
  `build/sntp-startup-native-results.xml` record the native suites.

## Real SDK and network exchange

The [firmware fixture](../../components/sntp/tests/firmware/README.md) links the
production SNTP client, Task Scheduler, Cron, bundled kernel and both examples.
Its native OpenETH interface exchanges real Ethernet/ARP/IPv4/UDP SNTP packets
with an isolated loopback peer. The peer replies with synthetic UTC
`1800000000`; only the guest clock changes.

Two complete strict runs passed with the final source. Each confirms startup,
manual and reconnect synchronization, an inspectable 86,400-second daily job,
malformed/silent-response timeouts, offline boot continuation, rate limits,
active-wait cancellation and daily-job cleanup. Each successful attempt
confirms native SDK polling has already stopped, so it cannot compete with
the daily job. The native suite advances a fake monotonic clock to exercise
the next-day callback; the QEMU fixture does not wait a real day.

| Build/check | Result |
| --- | --- |
| ESP32-S3 native-wire library and examples | Build/link and both QEMU runs passed; 286,368-byte application |
| ESP32-S3 production Minimal + Wi-Fi + managed SNTP | Build/link passed; 789,520-byte application |
| ESP32-P4 native library and examples | Build/link passed; 272,048-byte application |
| ESP32-S3 production Minimal, SNTP disabled | Recompiled and booted normally in QEMU; 151,984-byte application |

Wire/P4 and the disabled baseline use a 3,584-byte main stack; the existing
managed Minimal build cache uses 8,192 bytes. Reports include binary
and source hashes. Production YAML, SDK configuration and dependency locks are
preserved. Test-owned QEMU processes are stopped after each run.

Local packet/UART evidence is under `build/sntp-sdk-wire/repeats/1` and `2`,
with `validation.json`, `wire-events.json`, `wire.pcap` and `qemu.log`.
`build/sntp-sdk-p4/validation.json` records the P4 compile/link check.
The aggregate `build/sntp-sdk-validation.json` verifies source/binary hashes,
both wire repeats and preserved production configuration.

## Scope and known unrelated failure

No physical board or public Internet pool exchange was tested. The wire peer
uses an explicit IPv4 address; DNS pool resolution and real radio connectivity
remain deployment checks. SNTP readiness means the startup policy has settled,
not necessarily that UTC is established. Applications requiring valid time
must check `Client::status().synchronized`.

Full Python discovery ran 97 tests: 95 passed, one skipped and one preexisting
module import failed. `test_keyboard_variants.py` still expects the removed
`Keyboard/AdvancedKeyboard/layout/generate_layout.py` path and the former
source-copy layout. The pinned AdvancedKeyboard submodule and its files were
left unchanged. This unrelated failure is recorded in
`build/sntp-python-validation.log`; it is not counted as a passing suite.

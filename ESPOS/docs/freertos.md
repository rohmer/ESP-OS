# ESP-OS firmware and kernel

ESPOS bundles the official ESP-IDF v6.1 FreeRTOS component in
[`third_party/freertos`](../third_party/freertos/README.ESPOS.md). Its normal
kernel is FreeRTOS 10.5.1 with Espressif's ESP32 ports and integration. The
source is pinned, includes its licenses and integrity manifest, and builds
offline. Use ESP-IDF 6.1.x. ESPOS registers this component in place of the SDK
copy and checks which component was selected; a second kernel is not linked.

The default `espos.yaml` selects the minimal ESP-OS profile:

```yaml
espos:
  name: espos
  profile: minimal
```

It builds the IDF startup/kernel dependency closure and `main/minimal.cpp`.
The application creates one task with a static 2 KiB stack and static task
control block. That task sleeps for one second between iterations. After its
first successful wakeup the console prints `ESP_OS_READY`. Startup identifies
the application as `ESP-OS: minimal profile`. IDF starts
the scheduler before `app_main`; application code must not start it again.

Wi-Fi provisioning and HTTP are disabled by default. Sensors, trie services,
LVGL, and the higher-level TaskScheduler are not dependencies of this profile. IDF still supplies the
system/idle tasks, heap, logging, interrupt and hardware support needed by
the platform. This is a minimal ESP-IDF application, rather than a standalone
kernel without board support.

## Optional Wi-Fi

Wi-Fi can be selected independently of the firmware profile:

```yaml
espos:
  name: freertos-wifi
  profile: minimal

wifi:
  enabled: true
```

This builds the local components under
[`third_party/wifi`](../third_party/wifi/README.ESPOS.md): Wi-Fi integration,
WPA supplicant, lwIP, network interfaces, events, NVS storage, HTTP server,
PHY support, and coexistence support. They are pinned to the same ESP-IDF v6.1
baseline as the bundled kernel. ESPOS checks that its local component overrides
were selected. Generic platform support remains supplied by ESP-IDF.

The existing `main/OOBE_AP.cpp` setup service runs alongside the ESP-OS
application task. It connects using saved settings or opens the `ESPOS-Setup`
provisioning access point. No SSID or password is added to the firmware YAML.

Browse **Firmware → Wi-Fi** in `CorpusWorkbench.sln` to edit the source.
Matching low-level radio, PHY, and coexistence libraries are also included in
the component `lib` directories. Their underlying implementation is distributed
by Espressif as precompiled libraries. Licenses, upstream pins, and per-file
hashes are included in the source package. Check its baseline without a download:

```powershell
python -B third_party/wifi/vendor.py --check
```

Verify that a completed build selected the bundled network components and,
when applicable, local radio libraries:

```powershell
python -B tests/freertos/verify_wifi.py --build-dir build/freertos-wifi-s3
```

Keep deliberate local source edits recorded against `UPSTREAM.json`. The
integrity check reports such edits; it is separate from the normal build.

Set `wifi.enabled: false` to exclude that startup source and its network
dependencies. Omitting `wifi` defaults to disabled in `minimal` and enabled in
`full`, preserving existing full-profile startup. An empty `wifi: {}` block
inherits the same profile default.

Use `examples/freertos-wifi.yaml` as a starting point for an ESP32-S3 with an
on-chip radio. Give Wi-Fi-enabled builds their own build directory/configuration:

```powershell
idf.py -B build/freertos-wifi-s3 -DIDF_TARGET=esp32s3 -DSDKCONFIG=build/freertos-wifi-s3/sdkconfig -DESPOS_CONFIG=examples/freertos-wifi.yaml build
```

The ESP32-P4 requires a separately configured external radio/backend. Selecting
this flag includes the software but does not configure the CrowPanel's
companion-radio transport. Without a supported backend, startup reports that
Wi-Fi is unavailable and continues. See Espressif's
[P4 Wi-Fi expansion guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32p4/api-guides/wifi-expansion.html).

## Building

For a fresh minimal configuration, `sdkconfig.freertos-minimal.defaults`
selects one CPU core, a 100 Hz tick, size optimization and stack-overflow
checking. Software timers, tracing, runtime statistics and application hooks
are disabled. Required IDF allocation, mutex and notification support remains
available. Existing `sdkconfig` values take precedence over defaults, so use a
separate build directory and SDK configuration for each profile.

From an ESP-IDF terminal in the ESPOS firmware directory, build for the
CrowPanel ESP32-P4 board:

```powershell
idf.py -B build/freertos-p4 -DIDF_TARGET=esp32p4 -DSDKCONFIG=build/freertos-p4/sdkconfig -DSDKCONFIG_DEFAULTS=examples/freertos-crowpanel.defaults build
```

The CrowPanel defaults retain its 16 MiB flash and early P4 silicon revision;
this profile does not initialize the display, touch controller or PSRAM.

An ESP32-S3 build uses the same source and its matching Xtensa port:

```powershell
idf.py -B build/freertos-s3 -DIDF_TARGET=esp32s3 -DSDKCONFIG=build/freertos-s3/sdkconfig build
```

For the existing services, explicitly select `espos.profile: full` in YAML.
Existing YAML files without a profile retain full behavior. LVGL and sensor
inventories require the full profile; the generator rejects those combinations
in a minimal profile. Keep full builds in their own directory/configuration.
The existing [TaskScheduler](../components/task_scheduler/README.md) API remains
available to full-profile application tasks.

Use `idf.py menuconfig` with the same build arguments for normal kernel options;
ESP-IDF generates `FreeRTOSConfig.h` from `sdkconfig`. For deliberate kernel
development, edit the local source in `third_party/freertos` and record the
patches against `UPSTREAM.json`. These local files are the build inputs.
The optional integrity check reports changes from the pinned baseline, and a
source refetch refuses to overwrite local edits.

Verify the source package without downloading anything:

```powershell
python -B third_party/freertos/vendor.py --check
```

Check a completed minimal build's component list, selected kernel sources and
optional feature selection (including Wi-Fi):

```powershell
python -B tests/freertos/verify_minimal.py --build-dir build/freertos-p4
```

With Espressif's ESP32-S3 QEMU executable installed, the same verifier can boot
the image and wait for the delayed-task marker. Run it with the ESP-IDF Python
environment so that `esptool` and the SDK's QEMU efuse definitions are available:

```powershell
python -B tests/freertos/verify_minimal.py --build-dir build/freertos-s3 --qemu C:/path/to/qemu-system-xtensa.exe
```

The verifier creates flash/efuse images and a console log inside the chosen
build directory. It starts no network device and terminates only its own
emulator process; it only boots Wi-Fi-disabled configurations. Wi-Fi-enabled
firmware needs radio testing on hardware. ESP32-P4 is build-verified; test its
actual boot on the board.

The [ESP-IDF FreeRTOS guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/system/freertos.html)
describes the port, and the [build-system guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-guides/build-system.html)
describes component overrides and minimal component builds.

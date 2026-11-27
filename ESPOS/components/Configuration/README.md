ESPOS uses a host-side YAML configuration step to select drivers and generate their startup code. CMake runs the generator automatically before building the ESP-IDF application. The firmware runtime lives in `components/Configuration`, and sensor drivers live in `components/Drivers`.

Install the host dependency in your ESP-IDF Python environment.

```sh
python -m pip install -r tools/python/requirements.txt
```

## Build profiles

`espos.profile` selects the firmware startup and component set. Use `minimal`
for the initial FreeRTOS build: it boots the bundled ESP-IDF-compatible kernel
with Wi-Fi disabled by default, without trie services, a display, or sensor drivers.

```yaml
espos:
  name: freertos-minimal
  profile: minimal
```

The checked-in `espos.yaml` selects this minimal profile. An explicit example
is also available:

```sh
python tools/python/espos_config.py validate examples/freertos-minimal.yaml
idf.py -D ESPOS_CONFIG=examples/freertos-minimal.yaml build
```

Select `full` to use the existing network provisioning, trie, sensor, and optional
LVGL features. Configurations that omit `profile` retain this full behavior for
compatibility. A minimal profile rejects nonempty `i2c` or `drivers` lists and
`lvgl.enabled: true`; select `full` before adding those features.

```yaml
espos:
  name: weather-node
  profile: full
```

The YAML generator writes `ESPOS_PROFILE` into
`build/generated/espos_components.cmake` so CMake selects the matching startup
sources and dependencies. Use separate build directories when comparing minimal
and full firmware, so their ESP-IDF settings and build products stay independent.

## Wi-Fi

The top-level `wifi.enabled` option includes the existing ESP-IDF Wi-Fi and
network provisioning service, which runs alongside FreeRTOS. It is allowed in
both profiles. Omitting `wifi`, or using an empty `wifi: {}`, keeps Wi-Fi off
in a minimal profile and on in a full profile, including older files without a
profile. Set it explicitly to override that default:

```yaml
espos:
  name: freertos-wifi
  profile: minimal

wifi:
  enabled: true
```

Use `wifi.enabled: false` to exclude the provisioning source and Wi-Fi/network
dependencies from the application build, including in a full profile. Other
selected full-profile services remain available. Wi-Fi credentials are entered
through the existing provisioning flow; they are not YAML fields.

Validate and build the minimal Wi-Fi example from the firmware directory:

```sh
python tools/python/espos_config.py validate examples/freertos-wifi.yaml
idf.py -B build/freertos-wifi -D ESPOS_CONFIG=examples/freertos-wifi.yaml -D SDKCONFIG=build/freertos-wifi/sdkconfig build
```

The generator emits `ESPOS_USE_WIFI` in `espos_components.cmake`; CMake selects
the startup call, source, and dependencies from that value. Use actual YAML
booleans `true` or `false`; quoted strings, nulls, integers, and unknown keys
are rejected.

ESP32-P4 has no native Wi-Fi radio. Enabling this option on that target still
requires a configured external radio/backend; the option does not install or
wire one. If the current backend reports that Wi-Fi is unsupported, startup logs
that it is unavailable and continues. See Espressif's
[ESP32-P4 Wi-Fi expansion guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/api-guides/wifi-expansion.html).

## Drivers

Edit `espos.yaml`, or select a different file when building.

```sh
python tools/python/espos_config.py validate examples/sensors.yaml
idf.py -D ESPOS_CONFIG=examples/sensors.yaml build
```

Paths passed through `ESPOS_CONFIG` are resolved relative to the ESPOS project directory. The selected path stays in the build cache. Use `idf.py -D ESPOS_CONFIG=espos.yaml build` to return to the default configuration.

```yaml
espos:
  name: weather-node
  profile: full

i2c:
  - id: qwiic
    sda: 8
    scl: 9
    frequency: 100000
    pullups: true

drivers:
  - platform: sht4x
    id: climate
    i2c_id: qwiic
    address: 0x44
```

Choose GPIOs to match your wiring. The initial component catalog supports `sparkfun_gnss`, `bme680`, and `sht4x`. Their default I²C addresses are `0x42`, `0x77`, and `0x44`. All driver settings use the defaults defined by the corresponding C++ driver.

Validation rejects unknown fields, invalid pins, duplicate IDs, conflicting addresses, and duplicate UUIDs. Pin validation uses the ESP32-S3 pin map. UUIDs are generated deterministically from the node name and driver ID. Set an explicit `uuid` on a driver to retain its identity across renaming.

At boot, the generated code creates the declared buses, initializes the declared sensors, and registers successful drivers. The configuration runtime owns the instances for the firmware lifetime. Failed sensors are logged and their device handles are released. Retrieve configured instances through their YAML ID or the shared manager.

```cpp
#include "ConfiguredDrivers.h"

Driver *climate = espos::driver_by_id("climate");
auto drivers = espos::driver_manager().list_drivers();
```

Generated C++ and component selections live in `build/generated`. Adding or removing a driver in a full profile changes the compiled sensor sources and vendor dependencies on the next build. The default `espos.yaml` selects a minimal empty inventory. The complete sensor example is in `examples/sensors.yaml`.

## LVGL

Select the full profile and add the top-level LVGL setting to the YAML selected
for the build.

```yaml
espos:
  name: keyboard
  profile: full

lvgl:
  enabled: true
```

Run `idf.py build` after editing the YAML. When enabled, CMake fetches the pinned LVGL v9.6.0 archive into the build directory and ESP-IDF builds it as the `lvgl` component. Code in `main` can include `lvgl.h` and guard LVGL-specific code with `#ifdef ESPOS_USE_LVGL`. Other components that use LVGL declare it as a dependency. Display and input drivers and LVGL initialization are configured by the application. [LVGL v9.6.0](https://github.com/lvgl/lvgl/releases/tag/v9.6.0)

Set `enabled: false` or omit `lvgl` to skip the LVGL download and build. This is the default.

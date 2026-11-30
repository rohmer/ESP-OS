# Library repositories

This catalog follows [`tools/libraries/libraries.json`](../tools/libraries/libraries.json). The manifest defines **44** reusable embedded libraries owned by **rohmer**, each in its own public GitHub repository with the `ESP-OS-` prefix and an ESPOS submodule at the path below. [`repositories.lock.json`](../tools/libraries/repositories.lock.json) records the pinned revisions.

The migration snapshots the current working files, including dirty and untracked source changes. Component and driver leaf paths remain stable. Each repository receives its component files, existing tests and provenance, plus the documentation, examples and external test fixtures listed in its manifest entry. The ESPOS integration copies of those extras remain available to generated projects.

| Library | Repository | ESPOS submodule path | Library dependencies | Authored-code license |
| --- | --- | --- | --- | --- |
| AMQP | [ESP-OS-AMQP](https://github.com/rohmer/ESP-OS-AMQP) | `ESPOS/components/amqp` | Grasp | `MIT` |
| AppState | [ESP-OS-AppState](https://github.com/rohmer/ESP-OS-AppState) | `ESPOS/components/app_state` | Grasp | `NOASSERTION` |
| Aspect | [ESP-OS-Aspect](https://github.com/rohmer/ESP-OS-Aspect) | `ESPOS/components/aspect` | Grasp | `MIT` |
| CoAP | [ESP-OS-CoAP](https://github.com/rohmer/ESP-OS-CoAP) | `ESPOS/components/coap` | Grasp | `MIT` |
| CronScheduler | [ESP-OS-CronScheduler](https://github.com/rohmer/ESP-OS-CronScheduler) | `ESPOS/components/cron_scheduler` | — | `NOASSERTION` |
| DDNS | [ESP-OS-DDNS](https://github.com/rohmer/ESP-OS-DDNS) | `ESPOS/components/ddns` | — | `NOASSERTION` |
| DDS | [ESP-OS-DDS](https://github.com/rohmer/ESP-OS-DDS) | `ESPOS/components/dds` | Grasp | `MIT` |
| Diagnostics | [ESP-OS-Diagnostics](https://github.com/rohmer/ESP-OS-Diagnostics) | `ESPOS/components/diagnostics` | — | `NOASSERTION` |
| ESPHomeAPI | [ESP-OS-ESPHomeAPI](https://github.com/rohmer/ESP-OS-ESPHomeAPI) | `ESPOS/components/esphome_api` | Grasp | `MIT` |
| Trace | [ESP-OS-Trace](https://github.com/rohmer/ESP-OS-Trace) | `ESPOS/components/espos_trace` | — | `NOASSERTION` |
| FatFS | [ESP-OS-FatFS](https://github.com/rohmer/ESP-OS-FatFS) | `ESPOS/components/fat_filesystem` | — | `MIT` |
| Grasp | [ESP-OS-Grasp](https://github.com/rohmer/ESP-OS-Grasp) | `ESPOS/components/grasp` | — | `MIT` |
| HTTP | [ESP-OS-HTTP](https://github.com/rohmer/ESP-OS-HTTP) | `ESPOS/components/http_service` | Grasp | `NOASSERTION` |
| LovyanGFX | [ESP-OS-LovyanGFX](https://github.com/rohmer/ESP-OS-LovyanGFX) | `ESPOS/components/lovyangfx` | — | `NOASSERTION` |
| LwM2M | [ESP-OS-LwM2M](https://github.com/rohmer/ESP-OS-LwM2M) | `ESPOS/components/lwm2m` | Grasp | `MIT` |
| mDNS | [ESP-OS-mDNS](https://github.com/rohmer/ESP-OS-mDNS) | `ESPOS/components/mdns_service` | Grasp | `NOASSERTION` |
| MQTT | [ESP-OS-MQTT](https://github.com/rohmer/ESP-OS-MQTT) | `ESPOS/components/mqtt` | Grasp | `NOASSERTION` |
| MQTTAgent | [ESP-OS-MQTTAgent](https://github.com/rohmer/ESP-OS-MQTTAgent) | `ESPOS/components/mqtt_agent` | MQTT, Grasp, TaskScheduler | `NOASSERTION` |
| MQTTOutbox | [ESP-OS-MQTTOutbox](https://github.com/rohmer/ESP-OS-MQTTOutbox) | `ESPOS/components/mqtt_outbox` | MQTTAgent, Grasp | `NOASSERTION` |
| OTA | [ESP-OS-OTA](https://github.com/rohmer/ESP-OS-OTA) | `ESPOS/components/ota_manager` | — | `NOASSERTION` |
| P4Framebuffer | [ESP-OS-P4Framebuffer](https://github.com/rohmer/ESP-OS-P4Framebuffer) | `ESPOS/components/p4_framebuffer` | — | `Apache-2.0` |
| RuntimeSettings | [ESP-OS-RuntimeSettings](https://github.com/rohmer/ESP-OS-RuntimeSettings) | `ESPOS/components/runtime_settings` | — | `NOASSERTION` |
| SNTP | [ESP-OS-SNTP](https://github.com/rohmer/ESP-OS-SNTP) | `ESPOS/components/sntp` | TaskScheduler, CronScheduler | `NOASSERTION` |
| TaskScheduler | [ESP-OS-TaskScheduler](https://github.com/rohmer/ESP-OS-TaskScheduler) | `ESPOS/components/task_scheduler` | — | `NOASSERTION` |
| UPnP | [ESP-OS-UPnP](https://github.com/rohmer/ESP-OS-UPnP) | `ESPOS/components/upnp` | Grasp | `NOASSERTION` |
| Vault | [ESP-OS-Vault](https://github.com/rohmer/ESP-OS-Vault) | `ESPOS/components/vault` | Grasp | `MIT` |
| WebSocket | [ESP-OS-WebSocket](https://github.com/rohmer/ESP-OS-WebSocket) | `ESPOS/components/websocket` | Grasp | `MIT` |
| ADC | [ESP-OS-ADC](https://github.com/rohmer/ESP-OS-ADC) | `ESPOS/components/Drivers/ADC/AdcDriver` | — | `NOASSERTION` |
| DAC | [ESP-OS-DAC](https://github.com/rohmer/ESP-OS-DAC) | `ESPOS/components/Drivers/DAC/DacDriver` | — | `NOASSERTION` |
| GPIO | [ESP-OS-GPIO](https://github.com/rohmer/ESP-OS-GPIO) | `ESPOS/components/Drivers/GPIO/GpioDriver` | — | `NOASSERTION` |
| GPTimer | [ESP-OS-GPTimer](https://github.com/rohmer/ESP-OS-GPTimer) | `ESPOS/components/Drivers/GPTimer/GpTimerDriver` | — | `NOASSERTION` |
| BME680 | [ESP-OS-BME680](https://github.com/rohmer/ESP-OS-BME680) | `ESPOS/components/Drivers/I2C/Bme680Driver` | I2C | `NOASSERTION` |
| I2C | [ESP-OS-I2C](https://github.com/rohmer/ESP-OS-I2C) | `ESPOS/components/Drivers/I2C/I2cDriver` | DriverCore | `NOASSERTION` |
| SHT4x | [ESP-OS-SHT4x](https://github.com/rohmer/ESP-OS-SHT4x) | `ESPOS/components/Drivers/I2C/Sht4xDriver` | I2C | `NOASSERTION` |
| SparkFunGNSS | [ESP-OS-SparkFunGNSS](https://github.com/rohmer/ESP-OS-SparkFunGNSS) | `ESPOS/components/Drivers/I2C/SparkFunGnssDriver` | I2C | `NOASSERTION` |
| I2S | [ESP-OS-I2S](https://github.com/rohmer/ESP-OS-I2S) | `ESPOS/components/Drivers/I2S/I2sDriver` | DriverCore | `NOASSERTION` |
| LEDC | [ESP-OS-LEDC](https://github.com/rohmer/ESP-OS-LEDC) | `ESPOS/components/Drivers/LEDC/LedcDriver` | GPIO | `NOASSERTION` |
| PCNT | [ESP-OS-PCNT](https://github.com/rohmer/ESP-OS-PCNT) | `ESPOS/components/Drivers/PCNT/PcntDriver` | — | `NOASSERTION` |
| RMT | [ESP-OS-RMT](https://github.com/rohmer/ESP-OS-RMT) | `ESPOS/components/Drivers/RMT/RmtDriver` | — | `NOASSERTION` |
| SPI | [ESP-OS-SPI](https://github.com/rohmer/ESP-OS-SPI) | `ESPOS/components/Drivers/SPI/SpiDriver` | DriverCore | `NOASSERTION` |
| TWAIController | [ESP-OS-TWAIController](https://github.com/rohmer/ESP-OS-TWAIController) | `ESPOS/components/Drivers/TWAI/TwaiController` | — | `NOASSERTION` |
| TWAI | [ESP-OS-TWAI](https://github.com/rohmer/ESP-OS-TWAI) | `ESPOS/components/Drivers/TWAI/TwaiDriver` | DriverCore | `NOASSERTION` |
| UART | [ESP-OS-UART](https://github.com/rohmer/ESP-OS-UART) | `ESPOS/components/Drivers/UART/UartDriver` | DriverCore | `NOASSERTION` |
| DriverCore | [ESP-OS-DriverCore](https://github.com/rohmer/ESP-OS-DriverCore) | `ESPOS/components/Drivers/Core` | — | `NOASSERTION` |

`NOASSERTION` records that no authored-code license was specified in the source. It does not grant a license or replace any upstream license. Existing licenses, copyright notices and provenance travel unchanged; vendored dependencies keep their own terms. In particular, Grasp/Aspect/Vault retain their adapted upstream MIT notices; DDS includes Apache-2.0 providers; LwM2M preserves Wakaama/Erbium/Mbed TLS notices; P4Framebuffer retains Espressif Apache-2.0 notices and its SDK ABI pin; LovyanGFX retains its complete upstream font and utility notices.

## Boundaries

The generated Configuration component, ngram_trie build adapter, Keyboard BSP/display/touch adapters, application startup and generated configuration remain ESPOS-owned integration. The predictive core already lives in the AdvancedKeyboard submodule. The C# NgramTrie.Reader library inside the managed LVGL_UI_Creator tree is outside this embedded-library extraction; this migration does not modify the managed tree.

The parent Drivers component keeps its CMake source-selection aggregator and Peripherals.h. DriverCore is populated from the existing Driver.h and DriverManager.h, with forwarding headers retained at their old paths. Individual driver repositories use canonical SDK component names such as `espos_driver_adc` and `espos_driver_gpio`; existing public include paths remain available through the parent aggregator.

## Documentation and tests

Each entry's `extras` maps a workspace-relative source to its repository-relative destination. Guides live under `docs/`, examples under `examples/`, and external fixture assets under `tests/native_external/`. In-component tests retain their existing locations. Shared ADC/DAC and GPIO/LEDC fixtures are preserved for both libraries and declare the other driver as a test dependency.

Standalone packaging must adapt old ESPOS-relative links and CMake/Python paths. Native dependency lookup must support isolated checkouts as well as sibling submodules. Grasp test fakes remain an explicit test dependency where used. SDK/QEMU fixtures that assert managed ESPOS startup, cross-component behavior or board integration remain ESPOS integration checks, even when fixture source also travels with a library.

Ignored build outputs, managed component downloads, generated sdkconfig files, emulator distributions and Python caches are excluded. Checked-in defaults, SDK fakes, original vendor snapshots and notices are preserved.

## Working on a library

Clone ESP-OS with `git clone --recurse-submodules https://github.com/rohmer/ESP-OS.git`.
For an existing checkout, run `git submodule update --init --recursive` from its root.
`python ESPOS/tools/libraries/setup_libraries.py --check` checks the 44 library
checkouts against the parent index; `--init` safely initializes the pinned revisions.

Commit and push library changes inside its submodule first. For example:

```sh
cd ESPOS/components/grasp
git switch main
# Edit and validate the library, then commit the intended files.
git add <changed-files>
git commit -m "Describe the Grasp change"
git push origin main
cd ../../..
git add ESPOS/components/grasp
git commit -m "Update Grasp dependency"
git push origin main
```

The parent gitlink selects the library revision used by ESP-OS. Update the
matching entry in `tools/libraries/repositories.lock.json` when changing a pin.
Independent library checkouts use their own `PACKAGE.md` for build and test
instructions. Their peer dependency pins are immutable snapshots; changing a
library's public dependency requirements also requires updating its peer pins.
The parent retains compatible documentation/example copies for existing
integration paths; maintain those copies when a change affects ESP-OS's guides
or generated examples.

## Integration details

- **AppState:** LVGL bindings are optional. Standalone tests must accept an application-provided LVGL target instead of importing the Project Creator's Windows build.
- **Aspect:** Keep ESPOS startup graph and generated startup ownership tests in ESPOS. Native tests require the explicit deterministic FreeRTOS test port and Grasp's SDK fakes.
- **CronScheduler:** Firmware fixtures currently use ESPOS's trace-aware third_party/freertos and espos_trace. Keep generated boot/startup integration checks in ESPOS; portable schedule/startup contract tests travel in the component.
- **DDS:** Preserve both vendored Apache-2.0 provider snapshots and their notices; the facade retains its existing MIT license.
- **Trace:** Keep the existing ESP-IDF external trace encoder, WHOLE_ARCHIVE setting, and app_main linker wrapper. Firmware fixtures currently depend on ESPOS's trace-aware third_party/freertos component.
- **Grasp:** Preserve the adapted upstream MIT license and UPSTREAM.json together with the bundled nlohmann JSON license and provenance.
- **HTTP:** The external firmware fixture is shared by HTTP, MQTT, MQTTAgent, MQTTOutbox and mDNS. Keep aggregate startup/configuration assertions in ESPOS; preserve fixture source without claiming it is HTTP-only.
- **LovyanGFX:** This is a native RGB rendering port around the pinned LovyanGFX snapshot, not a full upstream board-autodetection distribution. Keep board wiring/display adapters in ESPOS/Keyboard and preserve all upstream font/utility notices.
- **LwM2M:** Preserve all Wakaama, Erbium and Mbed TLS licenses/notices. Existing integration selects Wakaama BSD-3-Clause and Mbed TLS Apache-2.0; preserve alternative license texts too.
- **mDNS:** Include vendor/mdns and its upstream notices/provenance. ESP-IDF fixture setup must expose vendor/mdns as the separate mdns SDK component.
- **MQTT:** Keep vendor/coreMQTT unchanged, including its original LICENSE and UPSTREAM.json. Keep legacy FreeRTOS coreMQTT/coreMQTTAgent compatibility wrappers under third_party/freertos_libraries in ESPOS.
- **MQTTAgent:** ESP-IDF builds use TaskScheduler; native builds use Threads. Keep generated MQTT startup and network policy tests in ESPOS.
- **MQTTOutbox:** The filesystem journal uses application-selected storage. ESPOS FAT mounting and managed MQTT startup remain parent-project integration.
- **OTA:** Preserve the external native policy tests. The external SDK fixture also checks ESPOS OTA/startup/LVGL integration; retain those aggregate checks in ESPOS.
- **P4Framebuffer:** Keep Apache-2.0 upstream notices, UPSTREAM.json, private ABI hash guard and linker fragment. This component is pinned to ESP-IDF 6.1.1 and ESP32-P4. External tests also exercise ESPOS/Keyboard/include/espos_keyboard/detail/DpiFramebuffer.h and Grasp fakes; retain those board integration checks in ESPOS.
- **SNTP:** Native tests and examples are portable assets. The firmware runner imports ESPOS startup locking/configuration/QEMU utilities and validates managed startup, so those checks remain ESPOS integration.
- **TaskScheduler:** TaskScheduler manages native FreeRTOS tasks; its complete public usage guide already lives in the component README. ESPOS keyboard/benchmark startup tests remain parent integration.
- **UPnP:** The ESP-IDF HTTP callback adapter requires Grasp; preserve this dependency even though native socket-only builds do not link it.
- **ADC:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component. The adc_dac example and deterministic native fixture exercise both ADC and DAC. Preserve the complete fixture and provide the other driver as a test dependency.
- **DAC:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component. The adc_dac example and deterministic native fixture exercise both ADC and DAC. Preserve the complete fixture and provide the other driver as a test dependency.
- **GPIO:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component. The gpio_ledc fixture and example exercise both libraries. GPIO owns the one shared pin registry; LEDC must link that implementation rather than compile or duplicate it.
- **GPTimer:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **BME680:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **I2C:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **SHT4x:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **SparkFunGNSS:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **I2S:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **LEDC:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component. The gpio_ledc fixture and example exercise both libraries. GPIO owns the one shared pin registry; LEDC must link that implementation rather than compile or duplicate it.
- **PCNT:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **RMT:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **SPI:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **TWAIController:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **TWAI:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **UART:** Keep the ESPOS Drivers CMake aggregator, Peripherals.h, docs/peripheral-drivers.md and tests/peripherals in ESPOS; preserve the existing public include path through the parent component.
- **DriverCore:** Core is a new submodule path populated from the two existing shared headers. Keep forwarding headers at ESPOS/components/Drivers/Driver.h and DriverManager.h so current include paths remain valid. Do not duplicate the header implementations in multiple repositories.

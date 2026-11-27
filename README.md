# ESP-OS

ESPOS contains ESP-IDF firmware and the Corpus Workbench desktop tools. Open [CorpusWorkbench.sln](CorpusWorkbench.sln) in Visual Studio to work on the desktop application. Open [ESPOS](ESPOS) as the ESP-IDF project directory for firmware development.

Clone with the pinned AdvancedKeyboard dependency:

```sh
git clone --recurse-submodules https://github.com/rohmer/ESP-OS.git
cd ESP-OS
```

For an existing checkout, run `git submodule update --init --recursive`.
Build outputs, local settings, generated user projects and compiled UI Creator
bundles are excluded from source control. Build the editor using
`ESPOS/tools/LVGL_UI_Creator/ESPOSBundle/Build.ps1` before launching it.
Third-party components retain their existing licenses and provenance notices.

| Path | Purpose |
| --- | --- |
| [CorpusWorkbench.sln](CorpusWorkbench.sln) | Desktop application, supporting libraries, and validation projects grouped by purpose |
| [ESPOS/main](ESPOS/main) | Firmware startup and network provisioning |
| [ESPOS/components](ESPOS/components) | Drivers, generated configuration runtime, task scheduler, and trie engine |
| [ESPOS/components/cron_scheduler](ESPOS/components/cron_scheduler/README.md) | Built-in core-0 cron scheduler for interval, weekly and monthly jobs |
| [ESPOS/components/grasp](ESPOS/components/grasp/README.md) | Built-in C++ memory placement, PSRAM, buffers, containers and FreeRTOS helpers |
| [ESPOS/components/vault](ESPOS/components/vault/README.md) | PBKDF2-HMAC-SHA256 password hashing, verification and cooperative verification |
| [ESPOS/components/aspect](ESPOS/components/aspect/README.md) | Asynchronous application startup, dependencies, readiness groups, rollback and shutdown |
| [ESPOS/components/amqp](ESPOS/components/amqp/README.md) | AMQP 0-9-1 client for RabbitMQ, verified TLS transports, confirms and consumers |
| [ESPOS/components/coap](ESPOS/components/coap/README.md) | CoAP UDP client/server, reliable datagrams, duplicate protection and binary codec |
| [ESPOS/components/dds](ESPOS/components/dds/README.md) | DDS-XRCE client/agent integration, reliable/best-effort streams and bounded CDR |
| [ESPOS/components/lwm2m](ESPOS/components/lwm2m/README.md) | LwM2M DTLS/PSK client, bootstrap provisioning, typed resources and persistent restart |
| [ESPOS/Keyboard](ESPOS/Keyboard) | ESP32 display integration and the synchronized AdvancedKeyboard core |
| [ESPOS/Keyboards](ESPOS/Keyboards) | Keyboard definitions shared by the desktop tools |
| [ESPOS/tools](ESPOS/tools) | Desktop projects and the native trie generator |
| [ESPOS/tools/ESPOSProjectCreator](ESPOS/tools/ESPOSProjectCreator/README.md) | LVGL desktop UI for generating standalone ESPOS firmware projects |
| [ESPOS/tools/ESPOSTrace](ESPOS/tools/ESPOSTrace/README.md) | LVGL desktop trace timeline, CPU usage, events and serial capture |
| [ESPOS/tools/LVGL_UI_Creator](ESPOS/tools/LVGL_UI_Creator/ESPOS-INTEGRATION.md) | Bundled screen designer with compiled C or Protobuf handoff into generated ESPOS builds |
| [ESPOS/tools/python](ESPOS/tools/python) | Python configuration, trie generation, indexing, and partition utilities |
| [ESPOS/tests/python](ESPOS/tests/python) | Python configuration-generator tests |
| [ESPOS/third_party/freertos](ESPOS/third_party/freertos/README.ESPOS.md) | Pinned ESP-IDF-compatible FreeRTOS kernel and ports |
| [ESPOS/third_party/wifi](ESPOS/third_party/wifi/README.ESPOS.md) | Pinned Wi-Fi integration, WPA, TCP/IP, network services, and matching radio libraries |
| [ESPOS/third_party/freertos_libraries](ESPOS/third_party/freertos_libraries/README.ESPOS.md) | Optional coreMQTT, MQTT Agent, coreSNTP, coreJSON and corePKCS11 sources and ESP-IDF wrappers |
| [ESPOS/docs](ESPOS/docs) | Format and architecture references |
| [ESPOS/Trie](ESPOS/Trie) | Supplied trie models and saved generator output |
| ESPOS/build | ESP-IDF build products and local verification fixtures |
| .cache | Local host SDK caches |

The FreeRTOS implementation is physically included under
`ESPOS/third_party/freertos`, including `FreeRTOS-Kernel/tasks.c`, `queue.c`,
headers, and the ESP32-S3/ESP32-P4 ports. Browse **Firmware → FreeRTOS** in
`CorpusWorkbench.sln` to inspect or develop this local source baseline. The
[source guide](ESPOS/third_party/freertos/README.ESPOS.md) records its version,
licenses and upstream hashes.

Wi-Fi source is included under `ESPOS/third_party/wifi/components`. Browse
**Firmware → Wi-Fi** in the solution for the integration, WPA supplicant, lwIP,
network interfaces, events, HTTP server, and NVS storage. Enabling Wi-Fi selects
these local components. Matching precompiled radio, PHY, and coexistence
libraries are stored in the component `lib` directories; Espressif distributes
those low-level parts as binaries. The [Wi-Fi source guide](ESPOS/third_party/wifi/README.ESPOS.md)
records the pinned versions, licenses, and integrity-check command. ESP32-P4
still needs a configured external radio backend.

The firmware's `espos.yaml`, `sdkconfig.*.defaults`, and `partitions.*.csv` files live beside its `CMakeLists.txt`. The default YAML selects a minimal ESP-OS application with Wi-Fi disabled. Set `wifi.enabled: true` to include Wi-Fi independently, or use `espos.profile: full` for the existing sensor, trie and optional keyboard services. See the [ESP-OS firmware guide](ESPOS/docs/freertos.md) for configuration and ESP32-P4/ESP32-S3 build commands.

The Project Creator's **Libraries** tab selects Task Scheduler, grasp, Vault,
AMQP, CoAP, DDS-XRCE, LwM2M and optional FreeRTOS core libraries for
either firmware profile. The same options are available under `libraries` in
YAML. See the [core library guide](ESPOS/docs/core-libraries.md).

Use **grasp** for new firmware dynamic-memory ownership. It is built into
both profiles by default and supports explicit internal RAM/PSRAM placement, checked
buffers, typed owners and container/FreeRTOS adapters. See the
[memory guide](ESPOS/docs/memory-management.md),
[examples](ESPOS/examples/grasp/README.md) and
[test suite](ESPOS/components/grasp/tests/README.md). Browse **Firmware → grasp
memory management** in the solution for its locally included source.

The **Trace** tab enables the optional firmware recorder and opens ESP-OS Trace
on the desktop. See the [tracing guide](ESPOS/docs/tracing.md) for capture setup,
application markers and the `.etrace` format. Build the viewer with
`./ESPOS/tools/ESPOSTrace/scripts/build.ps1`; its Windows executable is
`ESPOS/build/espos-trace/bin/ESPOSTrace.exe`.

```powershell
cd ESPOS
python -m pip install -r tools/python/requirements.txt
idf.py build
```

The [firmware configuration guide](ESPOS/components/Configuration/README.md), [keyboard setup](ESPOS/Keyboard/README.md), and [task scheduler guide](ESPOS/components/task_scheduler/README.md) describe the available firmware features. The [trie format guide](ESPOS/docs/ngram-trie-format.md) covers generation, binary formats, and firmware model packaging.

Use [ESPOS Project Creator](ESPOS/tools/ESPOSProjectCreator/README.md) to choose
an ESP32 target, configure minimal/full firmware, Wi-Fi and LVGL, and export a separate project with build
presets. Its LVGL desktop UI remembers settings and shows generation progress
with cancellation. Browse its source under **Firmware → Project Creator** in
the solution. Build this native C++ application separately with CMake; on Windows,
install the Visual Studio C++ desktop workload, CMake, and Ninja, then run:

```powershell
./ESPOS/tools/ESPOSProjectCreator/scripts/build.ps1
./ESPOS/tools/ESPOSProjectCreator/scripts/run.ps1
```

The default executable is `ESPOS/build/project-creator/bin/ESPOSProjectCreator.exe`.
The tool guide also covers Linux/macOS builds using SDL2, local LVGL source,
and generator tests. Generated firmware uses ESP-IDF 6.1.x.

Its **UI Designer** tab opens the [bundled LVGL UI Creator](ESPOS/tools/LVGL_UI_Creator/ESPOS-INTEGRATION.md).
Choose compiled C or Protobuf with runtime libraries, then use the editor's
**File > Send UI to ESP-OS** action. Apply the returned UI settings in Project
Creator and build or upload; QEMU displays the authored screens as well.

Build the desktop solution from this workspace directory with the .NET desktop development workload and .NET 8 SDK.

```powershell
dotnet build CorpusWorkbench.sln -c Release
```

Run `ESPOS/tools/CorpusWorkbench/bin/Release/net8.0-windows/CorpusWorkbench.exe`. Project source and executable locations use `ESPOS/tools/<Project>`. The [Corpus Workbench guide](ESPOS/tools/CorpusWorkbench/README.md) describes collection, generation, and testing workflows.

Python command entry points under `ESPOS/tools/*.py` forward to their implementations in `ESPOS/tools/python`. Per-project `bin` and `obj` directories contain local build products. Some existing `obj` directories also supply offline NuGet packages and the OpenNLP JDK used by the desktop tools.

# Optional core libraries

Click **Choose libraries...** beside **Hardware and features** in ESPOS Project
Creator to open the **Libraries** tab. It provides separate selections for
Task Scheduler, Grasp, Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket, ESPHome API, DDNS, UPnP, FAT filesystem, SNTP, MQTT and MQTTAgent. Selections are
remembered with the project settings and can be changed using **Regenerate
project**. Libraries are supported in both the minimal and full profiles.

| Option | Application API |
| --- | --- |
| Task Scheduler | Named FreeRTOS tasks, recurring callbacks, cancellation, completion waits and status snapshots |
| Grasp | Checked dynamic-memory ownership, internal RAM/PSRAM placement and buffers |
| Vault | PBKDF2-HMAC-SHA256 password hashing and verification |
| AMQP | AMQP 0-9-1 client with verified TLS, publishing, consuming and acknowledgements |
| CoAP | RFC 7252 datagram client/server, requests, responses and confirmable-message reliability |
| DDS-XRCE | Agent-based DDS publishing/subscribing with a bounded embedded client |
| LwM2M | Embedded device registration and object/resource management with an LwM2M server |
| WebSocket | RFC 6455 client/server, text/binary messages, control frames and WSS transport |
| ESPHome API (Home Assistant) | ESPHome native API server for Home Assistant entities and state/command exchange |
| DDNS | RFC 2136 dynamic DNS updates to an application-configured DNS server |
| UPnP | LAN SSDP discovery, Basic device announcements and HTTP device descriptions |
| FAT filesystem | SDK-native FAT volume mounting for application-selected flash or SD storage |
| SNTP | System time synchronization with optional startup/daily scheduling |
| MQTT | Grasp-managed MQTT 3.1.1 client with native TCP/TLS transport |
| MQTTAgent | Serialized MQTT commands/subscriptions in a Task Scheduler worker; optional managed connection/reconnect via Network → MQTT |
| OTA updates | Verified HTTPS download, image policy, rollback and application health confirmation |
| Runtime settings | Versioned transactional NVS records, migrations and separate secrets |
| Diagnostics | Heap/PSRAM, stacks, reset reason, watchdog subscriptions and crash retrieval |
| Application state | Bounded queued updates and LVGL label/bar/slider/switch bindings |
| mDNS discovery | Local `.local` hostname and DNS-SD service advertisements |
| HTTP / HTTPS | Streaming client and authenticated application/admin server |
| Persistent MQTT outbox | Bounded filesystem journals and ordered QoS1 replay |

Configure these in **Services** after selecting their libraries. See the
[services integration guide](services.md) for startup, runtime administration,
OTA partitions, private credential files and MQTT/LVGL integration.

Grasp defaults to enabled. Task Scheduler defaults to disabled in minimal
projects and is required by the full profile's trie/keyboard startup. All other
selections default to disabled. Enabling Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket, ESPHome API, UPnP, MQTT or LVGL also includes Grasp;
MQTTAgent includes MQTT, Grasp and Task Scheduler. Required checkboxes remain selected while
the dependent feature is enabled.
Wi-Fi is an independent option: the protocol libraries can use application
transports, including networking provided by other interfaces. Selecting a
library makes its headers and compiled implementation available to the
application. MQTT libraries remain caller-started. The Time and Network tabs
separately configure automatic SNTP, DDNS and UPnP startup.

**Task Scheduler** selects the named-task API documented in
[components/task_scheduler](../components/task_scheduler/README.md). It is
separate from the [built-in cron scheduler](cron-scheduler.md), which continues
to start on core 0 during boot in both profiles. Unchecking Task Scheduler in a
minimal project does not disable that boot service.

**DDS-XRCE** selects the embedded client in `components/dds`. A separate DDS
agent connects it to the DDS network; selecting the checkbox does not start an
agent or implement a direct DDS/RTPS participant. See the [DDS-XRCE guide](dds.md).

**LwM2M** selects the client in `components/lwm2m`. The application provides
networking, server configuration and object/resource data. The selection does
not start network services or provision a server. Its bundled protocol engine
is independent of the separately selectable CoAP library. See the
[LwM2M guide](lwm2m.md).

**WebSocket** selects `components/websocket`, with Grasp memory ownership and
ESP-TLS on SDK builds. The application configures its transport, opens the
connection and polls messages; no networking service or task starts from the
checkbox. Wi-Fi remains separately selectable. See the
[WebSocket guide](websocket.md).

**ESPHome API (Home Assistant)** selects `components/esphome_api` and Grasp.
The application establishes networking, configures the device and entities,
starts the API server and polls it. Selecting this library does not enable
Wi-Fi or start a server at boot. See the [ESPHome API guide](esphome-api.md).

**FAT filesystem** selects the SDK-backed `components/fat_filesystem` adapter.
It uses ESP-IDF's FatFs and storage drivers, with the SDK's allocation contracts;
selecting it does not add Grasp. The application chooses and provisions its
partition or SD device, mounts it explicitly and handles files through the SDK
VFS/POSIX APIs. The checkbox creates no partition, formats no medium and starts
no mount or background task at boot. See the [FAT filesystem guide](fat-filesystem.md).

**DDNS** and **UPnP** select `components/ddns` and `components/upnp` independently.
DDNS uses bounded storage without requiring Grasp; UPnP includes Grasp for its
SDK-owned HTTP callback context. Configure automatic startup in the **Network**
tab; this mode includes Wi-Fi and starts after IP readiness. Turn off automatic
startup for caller-started Wi-Fi/Ethernet APIs. Existing library-only projects
retain caller-started behavior. See [network setup](network-services.md).
Selected libraries include their guides/examples; regeneration updates owned
source with backups and preserves custom code/notes. Deselection archives only
unchanged owned files. See the [DDNS guide](ddns.md) and [UPnP guide](upnp.md).

## YAML

```yaml
libraries:
  task_scheduler: true
  grasp: true
  vault: true
  amqp: true
  coap: true
  dds: true
  lwm2m: true
  websocket: true
  esphome_api: true
  ddns: true
  upnp: true
  fat_filesystem: true
  mqtt: true
  mqtt_agent: true
```

Omitted keys retain the defaults described above. Values must be booleans.
`mqtt_agent: true` includes MQTT, Grasp and Task Scheduler. Similarly, Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket, ESPHome API, UPnP and LVGL resolve `grasp` to true even when it was
explicitly false. The full profile resolves `task_scheduler` to true.

The desktop command line supports `--task-scheduler`, `--grasp`, `--vault`,
`--amqp`, `--coap`, `--dds`, `--lwm2m`, `--websocket`, `--esphome-api`, `--ddns`, `--upnp`, `--fat-filesystem`, `--mqtt` and `--mqtt-agent`, and their `--no-` counterparts.
Use `--show-libraries` to open the selection tab. Pass the desired selections
with `--generate` or `--regenerate` for noninteractive project creation.

Sources, ESP-IDF component wrappers, configuration headers and license notices
for the FreeRTOS core libraries are bundled in
[third_party/freertos_libraries](../third_party/freertos_libraries/README.ESPOS.md).
The Task Scheduler, Grasp, Vault, AMQP, CoAP, DDS-XRCE, LwM2M and WebSocket implementations live under
`components/task_scheduler`, `components/grasp`, `components/vault` and
`components/amqp`, `components/coap`, `components/dds`, `components/lwm2m` and
`components/websocket` respectively. ESPHome API is in `components/esphome_api`. The FAT adapter is in
`components/fat_filesystem`; its filesystem implementation remains in the installed ESP-IDF SDK. Unselected application-library sources may still
be present in the generated project for later use; only selected libraries and
the application's required dependency closure are included in the build.
The source package records exact upstream versions and hashes. A generated
project receives the selected components and their required dependencies, so
it builds without downloading the libraries. Existing project application
sources remain intact when the selections change.
Untouched generated main CMake files upgrade automatically during regeneration.
Customized application CMake files are preserved; keep explicit library
`REQUIRES` entries there as needed. An application dependency can retain a
library even when its checkbox is unchecked.

The previous **FreeRTOS libraries** GUI group has been removed. Saved
`core_mqtt` / `core_mqtt_agent` preferences and their old CLI aliases migrate to
MQTT / MQTTAgent. Legacy YAML/backend flags for coreSNTP, coreJSON and corePKCS11
remain accepted for existing projects, without new GUI controls or vendor-code
removal. See [MQTT](mqtt.md) and [MQTTAgent](mqtt-agent.md).

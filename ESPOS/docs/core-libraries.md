# Optional core libraries

Click **Choose libraries...** beside **Hardware and features** in ESPOS Project
Creator to open the **Libraries** tab. It provides separate selections for
Task Scheduler, Grasp, Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket, FAT filesystem, coreMQTT, coreMQTT Agent, coreSNTP, coreJSON
and corePKCS11. Selections are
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
| FAT filesystem | SDK-native FAT volume mounting for application-selected flash or SD storage |
| coreMQTT | MQTT client protocol and serialization |
| coreMQTT Agent | Serialized MQTT operations using an ESP-OS command queue |
| coreSNTP | SNTP time synchronization protocol |
| coreJSON | JSON validation and value lookup |
| corePKCS11 | PKCS #11 cryptographic/token interface with a software backend |

Grasp defaults to enabled. Task Scheduler defaults to disabled in minimal
projects and is required by the full profile's trie/keyboard startup. All other
selections default to disabled. Enabling Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket or LVGL also includes Grasp;
enabling the Agent includes coreMQTT. Required checkboxes remain selected while
the dependent feature is enabled.
Wi-Fi is an independent option: the protocol libraries can use application
transports, including networking provided by other interfaces. Selecting a
library makes its headers and compiled implementation available to the
application. It does not start network clients, create an Agent task, synchronize
the clock or initialize a token automatically.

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

**FAT filesystem** selects the SDK-backed `components/fat_filesystem` adapter.
It uses ESP-IDF's FatFs and storage drivers, with the SDK's allocation contracts;
selecting it does not add Grasp. The application chooses and provisions its
partition or SD device, mounts it explicitly and handles files through the SDK
VFS/POSIX APIs. The checkbox creates no partition, formats no medium and starts
no mount or background task at boot. See the [FAT filesystem guide](fat-filesystem.md).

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
  fat_filesystem: true
  core_mqtt: true
  core_mqtt_agent: true
  core_sntp: true
  core_json: true
  core_pkcs11: true
```

Omitted keys retain the defaults described above. Values must be booleans.
`core_mqtt_agent: true` includes coreMQTT even when `core_mqtt` is omitted or
false. Similarly, Vault, AMQP, CoAP, DDS-XRCE, LwM2M, WebSocket and LVGL resolve `grasp` to true even when it was
explicitly false. The full profile resolves `task_scheduler` to true.

The desktop command line supports `--task-scheduler`, `--grasp`, `--vault`,
`--amqp`, `--coap`, `--dds`, `--lwm2m`, `--websocket`, `--fat-filesystem`, `--core-mqtt`, `--core-mqtt-agent`,
`--core-sntp`, `--core-json` and `--core-pkcs11`, and their `--no-` counterparts.
Use `--show-libraries` to open the selection tab. Pass the desired selections
with `--generate` or `--regenerate` for noninteractive project creation.

Sources, ESP-IDF component wrappers, configuration headers and license notices
for the FreeRTOS core libraries are bundled in
[third_party/freertos_libraries](../third_party/freertos_libraries/README.ESPOS.md).
The Task Scheduler, Grasp, Vault, AMQP, CoAP, DDS-XRCE, LwM2M and WebSocket implementations live under
`components/task_scheduler`, `components/grasp`, `components/vault` and
`components/amqp`, `components/coap`, `components/dds`, `components/lwm2m` and
`components/websocket` respectively. The FAT adapter is in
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

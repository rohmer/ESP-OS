# Optional ESP-OS core libraries

The Project Creator and `libraries` YAML section independently select these
locally bundled FreeRTOS libraries. All selections default to false and work in
both Minimal and Full profiles. The MQTT Agent also includes coreMQTT.

| Component | Upstream version | Public API |
| --- | --- | --- |
| `core_mqtt` | coreMQTT 5.0.2 | `core_mqtt.h`, MQTT 5.0 client |
| `core_mqtt_agent` | coreMQTT Agent 2.0.0 | `core_mqtt_agent.h`, `espos_mqtt_agent.h` |
| `core_sntp` | coreSNTP 2.0.0 | `core_sntp_client.h`, `core_sntp_serializer.h` |
| `core_json` | coreJSON 3.3.1 | `core_json.h` |
| `core_pkcs11` | corePKCS11 3.6.4 | `core_pkcs11.h` |

```yaml
libraries:
  core_mqtt: false
  core_mqtt_agent: false
  core_sntp: false
  core_json: false
  core_pkcs11: false
```

Each component contains its original upstream source and license under
`components/<name>/upstream`. `UPSTREAM.json` pins release commits and archive
checksums and records original-file hashes. Generated projects copy selected
component trees and dependencies; unselected libraries do not join the build.
Builds use these local sources and need no library downloads.

Run `python third_party/freertos_libraries/verify.py --check` from ESPOS to
verify retained upstream bytes without downloading or overwriting local edits.
In a generated project, only the component trees present are checked.

Applications supply network transport/time callbacks to coreMQTT and coreSNTP;
selecting either does not require Wi-Fi, connect to a broker, or set the clock.
coreJSON works without networking. These libraries use the existing ESP-OS
kernel and do not add another kernel or TCP/IP stack.

The optional `espos_mqtt_agent.h` FreeRTOS port provides one queue per agent and
a shared pool of 16 commands. Initialize its message interfaces before producer
tasks start, then pass an interface to `MQTTAgent_Init`. The application owns
the agent task, command loop, callback arguments and transport lifecycle. Stop
producers and the agent and release outstanding commands before deinitializing.
No task is created automatically.

The PKCS11 component retains the upstream software provider and adds an ESP32
NVS PAL, hardware entropy and FreeRTOS mutex support. Because ESP-IDF 6.1 uses
Mbed TLS 4 while this provider uses Mbed TLS 3 APIs, it contains a private,
namespaced Mbed TLS 3.6 LTS crypto implementation. Its headers and configuration
are private; SDK networking continues using its own crypto library. This is a
software token, with no assumption of a hardware secure element. The component
does not create keys or import credentials at startup. Dependency provenance
and licenses are under `components/core_pkcs11/DEPENDENCIES.json` and
`private_crypto`.

Native protocol tests are in `tests/freertos_libraries/native`; the isolated
ESP32 smoke entrypoint is `tests/freertos_libraries/idf_smoke.cpp`. It is test
firmware and is not part of application startup.

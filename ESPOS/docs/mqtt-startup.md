# Automatic MQTT Agent startup

Project Creator's MQTT setup can automatically connect a broker after Wi-Fi
startup and keep one configured MQTT Agent available to the application. This
works in Minimal and Full profiles. Library-only mode retains the caller-owned
[MQTT](mqtt.md) and [Agent](mqtt-agent.md) APIs without creating boot workers.

```yaml
libraries:
  mqtt_agent: true
mqtt:
  enabled: true
  broker: mqtt.example.test
  port: 8883
  client_id: "" # Derive a stable esp-os-<hardware MAC> ID when empty.
  username: panel
  password_file: secrets/mqtt-password.txt
  tls: true
  sync_time: true
  ca_certificate: certificates/broker-ca.pem
  tls_server_name: mqtt.example.test
  allow_plaintext_credentials: false
  keepalive_seconds: 60
  connect_timeout_ms: 5000
  retry_seconds: 5
  poll_interval_ms: 20
```

Configure a real broker and matching CA certificate. The broker can be a DNS
hostname or numeric IPv4/IPv6 address. A numeric address can still verify the
broker's certificate using an explicit `tls_server_name`; otherwise the broker
name is the default expected certificate name. TLS requires a supplied CA and
expected name; there is no insecure certificate fallback. Set `tls: false` for
an explicitly chosen plaintext connection, normally on port 1883. Credentials
over plaintext additionally require `allow_plaintext_credentials: true`.

The password file contains exactly the raw UTF-8 password, at most 1024 bytes,
with no NUL or line endings. Do not save it with an editor-added trailing newline.
Project Creator copies the secret into a project-local ignored file and stores
its path, not its contents, in YAML/preferences/metadata. SDK generation embeds
the selected secret and CA in the private generated `espos_mqtt_config.h`.
Protect the project, generated build files and firmware according to your
deployment's secret-storage policy. The startup code never logs credentials or
message payloads. CA certificates are public trust material, not passwords.

## Startup, clock and reconnection

The optional Aspect `mqtt` service depends on `wifi.ready` and on `sntp.ready`
when SNTP is configured. With TLS and the default `sync_time: true`, project
generation enables SNTP with a startup sync attempt. It preserves the selected
time server and daily-sync settings. Uncheck synchronization when an RTC or
application supplies UTC instead. The manager still waits for a plausible UTC
clock before attempting TLS, and certificate verification remains enabled.

The MQTT service readiness gate means its process-owned manager has entered,
registered IP/disconnect event watches and accepted the generated settings.
It does not wait for a broker acknowledgment. Broker/DNS/TLS outages therefore
do not block application startup; status reports WaitingForIp, WaitingForTime,
Connecting or Retrying. Infrastructure/configuration errors still fail the
normal startup readiness check. The boot screen labels this stage **MQTT Agent**.

The manager runs independently of LVGL and DDNS/UPnP on a process-owned task at
priority 1/core 0, with a fixed 12 KiB internal stack. It performs bounded DNS,
transport/TLS connection and MQTT CONNECT attempts, then hands the connected
client to the Agent's own Task Scheduler worker. The Agent owns all client
polling, keepalive, incoming messages and command acknowledgments. The manager
only reads Agent status while that ownership is active: it does not also call
`Client::poll` or issue direct protocol operations.

The resolver's SDK callbacks retain fixed, process-owned slots after timeout,
so a late callback cannot refer to a dead stack object. Connection phases use
the configured deadline; retry delays start after a failed attempt finishes,
not before a slow operation. Backoff grows from `retry_seconds` up to one minute,
or retains a larger configured retry interval. No task waits on a broker from
the UI or SDK event loop.

Loss of the owned station IP, a changed IP, or a disconnect/reconnect event
that reuses the same address retires the old session. Failed or independently
stopped Agent sessions also trigger reconnect. The manager requests Agent stop,
waits for successful join/release, then closes its private Client and Transport.
It never frees or reuses those resources after a timed-out join. A fresh
connection uses a clean session, so applications must resubscribe after each
successful connection; pending commands may be cancelled rather than replayed.

## Using the configured Agent

```cpp
#include "MqttStartup.h"

void send_status() {
    static constexpr std::uint8_t online[] = {'o','n','l','i','n','e'};
    auto& agent = espos::mqtt_startup::configured_mqtt_agent();
    const auto result = agent.publish("panel/status", online,
                                      mqtt::QoS::AtLeastOnce, true);
    // Handle NotRunning/QueueFull. Acceptance is not a broker acknowledgement.
}

void application_network_tick() {
    static std::uint32_t subscribed_connection = 0;
    const auto state = espos::mqtt_startup::snapshot();
    if (state.state != espos::mqtt_startup::State::Connected) {
        subscribed_connection = 0;
        return;
    }
    if (state.connections == subscribed_connection) return;
    const auto result = espos::mqtt_startup::configured_mqtt_agent()
        .subscribe("panel/command", mqtt::QoS::AtLeastOnce);
    if (result) subscribed_connection = state.connections;
}

namespace espos::mqtt_startup {
// Override these weak hooks in an application source file. They run on the
// Agent worker; views expire when the message hook returns.
void on_message(const mqtt::Message& message) noexcept {
    // Queueing copies the payload before returning. Keep callbacks short.
    (void)configured_mqtt_agent().publish("panel/reply", message.payload);
}
void on_completion(const mqtt_agent::Completion& done) noexcept {
    // Inspect done.commandId, done.error and done.result without blocking.
    (void)done;
}
}
```

The returned Agent has process lifetime. Use only its enqueue and status APIs;
the manager exclusively owns Agent lifecycle and the private Client/Transport.
Do not call `Agent::start`, `stop`, `requestStop` or destroy the configured object.
The hooks cannot retain message views, directly access the private client, or
perform a blocking lifecycle operation. They may call the manager's
`request_stop()` to request shutdown without waiting.

`snapshot()` is safe from application tasks and reports worker state, the last
ESP error, connection/attempt/reconnect counts and the next retry deadline in
monotonic milliseconds. Logs distinguish `ESP_OS_MQTT_WORKER_READY` from
`ESP_OS_MQTT_CONNECTED`. An accepted worker is not yet an online broker session.

Normal lifecycle is owned by Aspect. Explicit `stop(timeout_ms)` rejects callback
contexts, then waits for the manager to drain Agent ownership and unregister
its event watches. A timeout retains the workers and their Wi-Fi/SDK/SNTP
prerequisites; retry cleanup after the bounded operation finishes. Static task
controls are parked and reused, never forcibly deleted while callbacks or
transport operations still own memory. MQTT/Agent heap allocations continue to
use Grasp with their existing internal-control and external-buffer placements.

## Validation

`tests/startup/mqtt` compiles the actual portable manager controller with
deterministic adapters and a live in-process MQTT Agent/coreMQTT broker fixture.
Nine cases cover invalid/unsafe settings, unique stable IDs, Wi-Fi/clock waits,
backoff measured after timeout completion, partial acquisition, failed join
retention, close-after-join ordering, IP changes and same-address reconnect.
The live case verifies real QoS1 acknowledgments and keepalive while auditing
that transport operations remain on one Agent worker. Separate Aspect tests
cover 512 feature combinations, Wi-Fi/SNTP prerequisites in both profiles and
retained MQTT cleanup blocking prerequisite teardown. Native tests contact no
LAN broker or radio. SDK compilation checks the real tasks/TLS/resolver wiring.

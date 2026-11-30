# MQTT connection setup

In Project Creator, select **MQTTAgent** in **Libraries**, then open
**Network → MQTT**. Enter a broker hostname or IP address, port and optional
client ID and username. A blank client ID uses a stable, unique ID derived
from the device MAC address. **MQTT** alone remains a caller-started API;
automatic startup requires MQTTAgent and its **Start automatically** checkbox.

TLS is enabled by default, with port 8883. Select a public CA certificate in
PEM format and optionally override the TLS server name; otherwise the broker
name is used for certificate verification. The certificate is copied to
`config/mqtt-ca.pem` so the generated project remains portable. The file must
contain ASCII PEM certificates, no private keys, and at most 16384 bytes.
Server verification is required; there is no insecure TLS mode.

**Synchronize time for TLS** is selected by default. Automatic TLS then
includes SNTP and startup synchronization, preserving your selected time
server, daily-sync preference and timeout. Its required SNTP checkboxes stay
selected while this dependency is active. Clear this option if an RTC or your
application supplies UTC; TLS waits until the clock is valid. Plaintext mode
uses port 1883 by default. Switching TLS changes only the standard default
port and preserves a custom port. Sending a username/password without TLS
requires explicit **Allow sending credentials without TLS** permission.

The password field stays masked. Passwords are excluded from global
preferences, `project.json`, the YAML preview, and CLI output. On generation,
an explicitly entered password goes to the project-local ignored file
`.espos/secrets/mqtt-password.txt`; YAML stores only this file's relative path.
It is raw UTF-8, at most 1024 bytes, without NUL, CR or LF characters. A
nonempty password requires a username. An explicit blank clears the file;
unrelated regeneration preserves an existing password. **Load project network
settings** restores the project's secret into the masked input. Nonsecret
settings are remembered globally.

Keep that private file and the ignored `.creator/regeneration-backups/`
directory private: they can contain the current and previous passwords.
The SDK embeds connection credentials in the firmware; protecting the device's
flash remains part of deployment. Rebuilding after changing the password or CA
automatically regenerates their build header.

Generate or **Regenerate project** to apply changes. Automatic mode includes
Wi-Fi, waits for IP readiness, connects in the background and retries after
connection failures. It does not hold the boot screen indefinitely while a
broker is unavailable. Clear automatic startup for application-owned
networking and connection lifecycle. Previously enabled Agents from older
projects/settings stay manual; previously unchecked Agents keep the automatic
default for first use.

```yaml
libraries:
  mqtt_agent: true
wifi:
  enabled: true
mqtt:
  enabled: true
  broker: "mqtt.example.test"
  port: 8883
  client_id: ""
  username: "device"
  password_file: ".espos/secrets/mqtt-password.txt"
  tls: true
  sync_time: true
  ca_certificate: "config/mqtt-ca.pem"
  tls_server_name: ""
  allow_plaintext_credentials: false
  keepalive_seconds: 60
  connect_timeout_ms: 5000
  retry_seconds: 5
  poll_interval_ms: 20
```

CLI setup uses a password file instead of placing a password in process
arguments. For example, supply your broker and public CA paths:

```text
ESPOSProjectCreator --generate --source ESPOS --output projects --name kitchen --mqtt-agent --mqtt-broker mqtt.example.test --mqtt-username device --mqtt-password-file private-password.txt --mqtt-ca-certificate root-ca.pem
```

Use `--show-mqtt` to open the setup form, `--no-mqtt-auto-start` for manual
mode, and `--no-mqtt-sync-time` for an application-owned clock. The remaining
fields use hyphenated names, such as `--mqtt-connect-timeout-ms 10000`.
The [MQTT](mqtt.md) and [MQTTAgent](mqtt-agent.md) guides describe the APIs and
caller-started examples.

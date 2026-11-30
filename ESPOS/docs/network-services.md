# Automatic DDNS and UPnP

Select **DDNS** or **UPnP** in Project Creator's **Libraries** tab, then open
**Network → DDNS** or **Network → UPnP** to configure the service. New selections enable automatic startup.
Automatic mode includes Wi-Fi and waits until the station has an IP address;
it does not delay startup indefinitely while contacting a DNS server. The
background worker retries failed DNS updates, refreshes records and UPnP
advertisements, and responds to connection/address changes.

For DDNS, enter the numeric unicast IP address of the update server, its DNS
zone and the device's complete hostname within that zone. The server must
permit RFC 2136 updates. TCP is the default transport; UDP falls back to TCP
on a truncated reply. Configure the port, record TTL, refresh interval and
request timeout as needed. **Allow unsigned DNS updates on my trusted LAN**
is an explicit acknowledgement: this mode does not authenticate updates with
TSIG. Keep it off unless your trusted-LAN DNS policy permits these updates.
No server address or domain is guessed by Project Creator.

For UPnP, set the human-readable device name, description HTTP port and
advertisement lifetime. Firmware derives a stable device UUID from its MAC
address. This exposes LAN discovery and a Basic:1 device description. It does
not configure router port mappings.

Clear a service's **Start automatically** checkbox to keep its APIs available
without automatic networking. That mode supports caller-managed Wi-Fi or
Ethernet. Previously enabled libraries in projects/settings created before this
screen was added restore in caller-started mode, preserving their previous
behavior. Previously unchecked libraries keep the automatic default for first use.

For broker connections, select MQTTAgent and use **Network → MQTT**; see
[MQTT setup](mqtt-setup.md) for TLS, credentials and automatic connection startup.

Settings are remembered, recorded in `project.json` and written into YAML.
**Load project network settings** restores the selected generated project's
settings. Generate or regenerate after changes. Regeneration updates owned
startup/library files with exact backups, preserves authored UI/application
files, and refuses to overwrite a customized incompatible service worker.

```yaml
libraries:
  ddns: true
  upnp: true
wifi:
  enabled: true
ddns:
  enabled: true
  server: "192.0.2.53"       # Replace with your update server.
  port: 53
  zone: "example.test"      # Replace with a zone served by that server.
  hostname: "office.example.test"
  ttl_seconds: 300
  refresh_seconds: 300
  timeout_ms: 3000
  protocol: tcp
  allow_unsigned_updates: true
upnp:
  enabled: true
  device_name: "ESP-OS office"
  http_port: 8080
  max_age_seconds: 1800
```

`libraries.ddns` / `libraries.upnp` include the libraries; each top-level
`enabled` field controls automatic startup and implies its library. Omitting
the top-level block keeps older YAML library-only. Automatic mode requires a
supported Wi-Fi target; clearing both automatic options removes that requirement.
The generated `espos_network_services_config.h` supplies the startup worker's
settings without embedding application-specific configuration in library code.

CLI example, with all address/domain values replaced for your LAN:

```text
ESPOSProjectCreator --generate --source ESPOS --output projects --name office --wifi --ddns --ddns-server 192.0.2.53 --ddns-zone example.test --ddns-hostname office.example.test --ddns-allow-unsigned-updates --upnp --upnp-device-name "ESP-OS office"
```

Use `--no-ddns-auto-start` / `--no-upnp-auto-start` for caller-started APIs,
or `--show-network-services` to open the setup screen. Other fields use their
YAML names with hyphens, for example `--ddns-refresh-seconds 600`.
See the [DDNS API](ddns.md) and [UPnP API](upnp.md) for application-owned examples.

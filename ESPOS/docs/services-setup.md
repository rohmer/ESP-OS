# Optional device services

Project Creator includes seven independent library selections: `ota_manager`,
`runtime_settings`, `diagnostics`, `app_state`, `mdns_service`, `http_service`, and
`mqtt_outbox`. They are all off in a fresh project. Select a library in
**Libraries**, then use **Services** to configure it. Selecting a library makes
its public C++ API available. Each service has a separate startup checkbox;
clearing it leaves lifecycle control with application code.

Settings, diagnostics, application state, and mDNS start automatically when
selected. The OTA startup checkbox starts an idle worker: firmware downloads
require an explicit application or authenticated administration request. HTTP
and outbox automatic startup are off until configured. Services do not format
storage, erase NVS, install keys, or flash hardware.

## Configuration

Generated YAML keeps inclusion under `libraries` and startup under `services`:

```yaml
libraries:
  ota_manager: true
  runtime_settings: true
  diagnostics: true
  app_state: true
  mdns_service: true
  http_service: true
  mqtt_outbox: true

services:
  ota_manager:
    enabled: true
    url: "https://firmware.example.test/device.bin"
    ca_certificate: "config/ota-ca.pem"
    require_signed: true
    auto_reboot: false
    flash_capacity_mib: 4
    slot_size_kib: 0
  runtime_settings:
    enabled: true
    partition: "nvs"
    namespace: "espos_cfg"
    require_encryption: false
  diagnostics:
    enabled: true
    interval_ms: 1000
    watchdog_timeout_ms: 0
    core_dump: false
  app_state:
    enabled: true
    queue_capacity: 32
  mdns_service:
    enabled: true
    hostname: "esp-os"
    instance: "ESP-OS"
  http_service:
    enabled: false
    port: 8081
    tls: false
    server_certificate: ""
    private_key_file: ""
    token_file: ""
  mqtt_outbox:
    enabled: false
    directory: "/fat/mqtt-outbox"
    max_bytes: 262144
    max_records: 256
    retry_ms: 1000
```

Automatic mDNS and HTTP need a Wi-Fi-capable target with **Include Wi-Fi**.
Their network lifecycle follows address acquisition and loss. Caller-started
mode supports application-managed Ethernet or another network stack interface.
mDNS resolves a single hostname label as `hostname.local`; the label must omit
`.local`. DNS-SD announcements represent actual listening services. Connecting
an MQTT client to a remote broker does not advertise a local MQTT server.

The state queue is bounded (1 to 128 events). Diagnostics intervals are bounded;
watchdog timeout zero leaves policy with the application. Runtime settings use
the named NVS partition and namespace. The encrypted-store requirement checks
existing device provisioning; selecting it does not encrypt an unencrypted
partition or create encryption keys.

## OTA and crash partitions

Declare the actual hardware flash capacity in MiB: 2, 4, 8, 16, 32, 64, or 128. A zero in
Creator uses 4 MiB for a generic processor and 16 MiB for CrowPanel presets;
generated YAML states the resolved capacity. This declaration cannot detect or
increase physical flash.

Selecting OTA generates `partitions.ota.csv` with `otadata`, `ota_0`, and `ota_1`.
The generator retains every existing data partition's label, size, flags, and
offset, including FAT and ngram data. It replaces the factory application with
two equal slots. Slot size zero chooses the largest equal 64 KiB-aligned slots
that fit the available gaps. An explicit size must be at least 512 KiB, in
multiples of 64 KiB. Impossible layouts are rejected before publication.
ESP-IDF's normal partition checks reject a firmware image larger than a slot.
An existing single-app device needs an appropriate initial deployment of this
layout before OTA can operate; regeneration alone does not repartition hardware.

**Require signed firmware** defaults on. Configure the matching ESP-IDF signed
application verification or secure boot policy and signing credentials through
the normal ESP-IDF workflow. This checkbox never creates signing keys or burns
eFuses. OTA verifies HTTPS trust and firmware validity before selecting the
new boot slot; rollback confirmation remains tied to successful startup. The
reboot checkbox defaults off, so a successful download does not immediately
interrupt the current UI.

Flash core dumps reserve a 64 KiB `coredump` partition. Without OTA, Creator
generates `partitions.services.csv`, preserving the original application and
data partition offsets. With OTA, the core dump partition is included in the
OTA layout. Retrieving or clearing a crash dump is an authenticated operation.

## HTTP credentials and public certificates

HTTP client streaming APIs are available without a server. To start the local
server, enable its startup checkbox and choose an administrator token source
file. Tokens must contain 32 to 96 printable ASCII bytes without spaces; a
terminal CR/LF is allowed. Use a randomly generated token. HTTPS additionally
requires a public PEM server certificate and an unencrypted PEM private key.
The server certificate and key must match; the ESP-IDF TLS backend validates
them when starting. HTTP and UPnP must use distinct listening ports.

Creator copies public certificates to `config/ota-ca.pem` and
`config/http-server-cert.pem`. Public certificate assets receive ownership
fingerprints in project metadata. Files containing private-key blocks are
rejected as public certificate inputs.

Private key and token source files are copied only to
`.espos/secrets/http-key.pem` and `.espos/secrets/http-token.txt`. Source paths
and contents are absent from global preferences, YAML, metadata, content hashes,
and logs. YAML contains only the fixed project-local file references. The
project ignores `.espos/secrets/` and regeneration backups. These private files
must be supplied separately when distributing source exports; do not publish
them with firmware source.

An unchanged private-file input preserves the project's existing file, including
credentials rotated outside Creator. After a successful generation, the UI
clears the pending input so it cannot replay an old credential. Editing a
private input to blank explicitly clears that file on regeneration. Disable
automatic HTTP startup before clearing its required token. CLI input uses
`--http-token-file` and `--http-private-key-file`; plaintext token or key
arguments are not supported. HTTP without TLS carries bearer credentials over
the LAN; configure HTTPS when transport confidentiality is needed.

## Persistent MQTT delivery

The outbox includes MQTTAgent and FAT filesystem dependencies. Library-only
mode supports an application-mounted filesystem and an application-owned
Agent. Automatic draining additionally requires an automatic MQTTAgent
connection and a configured FAT mount. The journal directory must be inside
that mount. Reserve space for journal compaction and filesystem metadata; the
byte cap is a queue policy, not a filesystem partition size.

The journal reports successful enqueue only after durable persistence. Delivery
uses QoS 1 and removes records only after acknowledgement, preserving enqueue
order across restarts. A reset between broker acknowledgement and durable
removal can deliver a message again. Include an application message ID when
consumers require deduplication. See [the outbox guide](mqtt-outbox.md) for
filesystem and crash-recovery limitations and callback ownership.

## Export, regeneration, and builds

Creator exports selected components, their public APIs, dependencies, provenance,
guides, and the Python configuration module. Regeneration records ownership of
service component files, public certificate assets, and generated partition
tables. It updates matching generated files and archives replaced files;
locally changed component sources or partition layouts require an explicit
merge. Application code remains application-owned. Removing a library removes
its unchanged generated component sources while preserving local edits.

**Load project service settings** restores options from the project's metadata.
The build and upload actions compare the current service fields and public
assets against that metadata. Changed settings or pending private-file changes
require regeneration first. Secret retention, credential clearing, field
roundtrips, capacity rejection, local-edit protection, and build gating have
native Creator tests in `tools/ESPOSProjectCreator/tests/ServiceConfigurationTests.cpp`.

CLI service flags use hyphens, for example:

```text
ESPOSProjectCreator.exe --generate --no-settings --name device --target esp32s3
  --ota-manager --ota-flash-capacity-mib 16 --runtime-settings --diagnostics
  --app-state --mdns-service --mdns-hostname kitchen --show-services
```

Use `--help` for startup switches, bounded queue/journal values, credential-file
inputs, and the existing MQTT/FAT configuration options. The same values appear
in the Services tab and generated YAML.

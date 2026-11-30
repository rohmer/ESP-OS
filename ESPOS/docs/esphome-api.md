# ESPHome native API

ESP-OS provides an optional C++20 server for Home Assistant's **ESPHome**
integration. It implements device identity, discovery of registered entities,
state subscriptions, switch/button commands, keepalive and graceful disconnect.
Home Assistant opens the TCP connection to the device, normally on port **6053**.

The source of truth is ESPHome **2026.11.1**, commit
`3f5bf1bbae1b1ec51d5e010e6eff7590f5911dee`:

- [Protocol and message definitions](https://github.com/esphome/esphome/blob/3f5bf1bbae1b1ec51d5e010e6eff7590f5911dee/esphome/components/api/api.proto)
- [Native framing and Noise transport](https://github.com/esphome/esphome/blob/3f5bf1bbae1b1ec51d5e010e6eff7590f5911dee/esphome/components/api/api_frame_helper_noise.cpp)
- [Encryption configuration](https://github.com/esphome/esphome/blob/3f5bf1bbae1b1ec51d5e010e6eff7590f5911dee/esphome/components/noise/__init__.py)

The checked-in protocol snapshots and SHA-256 hashes are in
[`components/esphome_api/UPSTREAM.json`](../components/esphome_api/UPSTREAM.json).
ESP-OS advertises compatible protocol **1.14** and implements five entity types:

| Type | Published state | Home Assistant command |
| --- | --- | --- |
| Sensor | finite float, unit, precision, device class | — |
| BinarySensor | boolean and initial missing-state flag | — |
| Switch | boolean and initial missing-state flag | `write(context, state)` |
| TextSensor | UTF-8 text up to 192 bytes | — |
| Button | stateless | `press(context)` |

Optional protocol features are enabled by exposing their entities. This release
supports a single device, IPv4, and manual Home Assistant host/port setup.
Networking, credentials, entity persistence and mDNS advertisement are owned by
the application. OTA, logs, Bluetooth/voice proxies, outgoing connections,
Home Assistant service calls, key provisioning and additional entity types are
outside this component's implemented profile.

## Enable the component

In Project Creator, select **Libraries → ESPHome API (Home Assistant)** and
generate/regenerate. Selection is remembered and saved in project YAML:

```yaml
libraries:
  esphome_api: true
```

This includes Grasp and the pinned crypto sources in the exported project.
The library is off by default and available in Minimal and Full profiles.
Network initialization and starting a server are application operations. Use
the existing ESP-OS Wi-Fi startup service or establish Ethernet before `begin()`.

For an existing native ESP-IDF application add `esphome_api` to its component's
`REQUIRES`. The public API uses C++20. Native consumers link
`esphome_api::esphome_api`. There are no Arduino or protobuf runtime dependencies.

## Configure a key and register entities

Generate a fresh key once per device and store it through your application's
credential provisioning mechanism:

```sh
python -c "import base64,secrets; print(base64.b64encode(secrets.token_bytes(32)).decode())"
```

`parseEncryptionKey()` accepts canonical standard base64 for exactly 32 bytes
and rejects the all-zero provisioning sentinel. Store the same key in Home
Assistant. Keys are application secrets; this API does not save or log them.

```cpp
#include <ESPHomeAPI.h>
using namespace espos::esphome_api;

static Server api;
static bool relay;
static bool setRelay(void*, bool state) noexcept {
    // Apply the hardware output here. Return false if the operation fails.
    relay = state;
    return true;
}

bool startHomeAssistant(std::string_view savedBase64Key,
                        std::string_view actualMac) {
    Entity temperature;
    temperature.type = EntityType::Sensor;
    temperature.key = entityKey("temperature");
    temperature.objectId = "temperature";
    temperature.name = "Temperature";
    temperature.unit = "°C";
    temperature.deviceClass = "temperature";
    if (!api.addEntity(temperature)) return false;

    Entity output;
    output.type = EntityType::Switch;
    output.key = entityKey("relay");
    output.objectId = "relay";
    output.name = "Relay";
    output.write = setRelay;
    if (!api.addEntity(output)) return false;
    if (!api.publishSwitch(output.key, relay)) return false;

    Config config;
    config.name = "esp-os-panel";
    config.friendlyName = "ESP-OS panel";
    config.macAddress = actualMac; // e.g. esp_read_mac(..., ESP_MAC_WIFI_STA)
    if (!parseEncryptionKey(savedBase64Key, config.noisePsk)) return false;
    return api.begin(config).ok();
}

// Run in one application task. Read hardware outside callbacks as appropriate.
void applicationTick(float temperature) {
    (void)api.publishSensor(entityKey("temperature"), temperature);
    (void)api.poll();
}
```

Register each entity once before `begin()`. Keys must be nonzero and stable,
and keys/object IDs must be unique. Metadata/config strings are copied. Entity
object IDs use lowercase ASCII letters, digits, underscores or hyphens, up to
63 bytes. Device names are lowercase DNS labels up to 31 bytes. `macAddress`
must be a stable nonzero `AA:BB:CC:DD:EE:FF` identity; ESP-IDF examples read it
from the device. MACs are normalized to uppercase. Other string limits are
checked before binding or registering anything.

New entities start with missing state. Publish sensor/binary/switch/text state
before or after starting; subscriptions and reconnects receive the latest state.
NaN/Infinity and invalid UTF-8 are rejected. Unchanged publications are coalesced.
An accepted switch callback publishes the requested switch state automatically;
a rejected callback leaves the previous state intact. Buttons invoke the callback
without creating a state record.

## Add to Home Assistant

1. Establish device networking and start the server.
2. In Home Assistant open **Settings → Devices & services → Add integration → ESPHome**.
3. Enter the device's reachable IPv4 address and port **6053**.
4. Supply the device's base64 Noise encryption key when prompted.
5. The registered entities appear under the device. Keep the MAC, device name,
   object IDs and keys stable when changing firmware.

Use a reachable LAN address for native examples: Home Assistant's `127.0.0.1`
refers to its own host/container. The native example deliberately binds loopback;
change `Config::bindAddress` when testing across machines. The ESP-IDF example
binds all local IPv4 interfaces after the selected network helper connects.

## Transport and compatibility

Encrypted mode uses ESPHome's
`Noise_NNpsk0_25519_ChaChaPoly_SHA256` with its initial hello and authenticated
framing. The pinned Noise-C reference backend implements the cryptography;
platform random input comes from `esp_fill_random`, Windows `BCryptGenRandom`
or the native operating system CSPRNG. ESP32 handshakes require an active
hardware entropy source, normally initialized Wi-Fi/BT. Ethernet/radio-off
applications must follow the selected target's ESP-IDF entropy requirements;
the library leaves ADC/entropy-source ownership to the application. Missing/zero keys fail closed. A wrong
key, tampered frame, malformed message, timeout or stalled send queue closes
only that client. There is no automatic downgrade.

Plaintext must be selected explicitly:

```cpp
config.transport = Transport::Plaintext;
```

Plaintext has no confidentiality or client authentication. Use it only on an
appropriately isolated network. ESPHome removed password authentication in
2026.1; the server does not accept passwords. Empty legacy authentication
messages receive an empty response for client compatibility.

Messages use bounded protobuf scalar encoding. Unknown scalar/string/fixed
fields are skipped, while invalid encodings, overflow, oversized frames and
unsupported protobuf group wire types are rejected. Protocol major mismatches
close the connection. Version 1.14 preserves the established DeviceInfo layout;
newer capability/proxy features are not advertised.

## Scheduling, memory and lifecycle

`Server` has one externally serialized owner. Call `poll()` frequently (the
examples use a 5 ms tick). Socket I/O is nonblocking; each call accepts at most
one connection, processes at most four buffered frames per client, advances one
discovery/state item per client, and performs bounded socket writes. Callbacks
run synchronously in `poll()`. They should complete promptly and may publish
state, but must not recursively poll, start/stop or mutate registrations.

| Limit/default | Value |
| --- | --- |
| Entities | 32 |
| Clients | 2 default, 4 maximum |
| Protobuf frame payload | 2048 bytes |
| Text state | 192 UTF-8 bytes |
| Client receive buffer | 2080 bytes |
| Client transmit queue | 4096 bytes |
| Handshake timeout | 10 seconds, measured from accept |
| Idle timeout | 90 seconds without a valid API message |
| Server ping interval | 30 seconds |

Service metadata is allocated lazily through Grasp in internal RAM. Client
control objects also use Grasp internal RAM; each client allocates 6176 bytes of
I/O buffers only when accepted. `bufferPlacement` selects Internal (default),
PreferExternal or RequireExternal for those buffers. RequireExternal does not
fall back if PSRAM is unavailable. The vendored crypto library retains its own
paired allocation/free contract and securely clears handshake/key state.
SDK socket/network allocations remain SDK-owned. Maximum queue capacity is
fixed; discovery and snapshots are streamed instead of allocating an entity list.

`stop()` closes clients/listener and clears the stored server key while retaining
entity registration and latest states for a later `begin()`. A fresh config/key
is required to restart encrypted mode. Callback contexts must outlive retained
registrations. The destructor releases service storage through Grasp. Return
values are fallible `Result`s; use `errorName(result.error)` for diagnostics.
`statistics()` exposes accepted/rejected connections, protocol errors, messages,
state updates, commands and queue overflow counts.

## Validation

See the component [test guide](../components/esphome_api/tests/README.md) for
native lifecycle/codec/security tests, the pinned independent
`aioesphomeapi` integration client, and recorded ESP-IDF build checks. Client
interop verifies the same protocol library used by Home Assistant; a complete
Home Assistant instance and physical network operation require separate testing.

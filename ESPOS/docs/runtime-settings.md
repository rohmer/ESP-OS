# Runtime settings and credentials

`runtime_settings` is an optional C++20 ESP-IDF component. Include
`<espos/RuntimeSettings.h>` and add `runtime_settings` to your component's
`REQUIRES`. It uses native NVS and never erases a partition to recover an error.
The application explicitly calls `begin`, `read`/`write`, and `stop`; `poll` is a
startup integration hook with no background work.

Each key stores one atomic NVS blob: a 16-byte envelope with magic, envelope
version, schema version, format, payload length and CRC32, followed by at most
2048 payload bytes. Values are UTF-8 JSON bytes or application-defined binary;
JSON syntax is validated with a depth limit of 16 without allocating memory.
The schema belongs to the application. JSON strings are not NUL terminated on
read. A successful read sets `RecordInfo`; `TooLarge` also reports the required
length. Keys and namespace/partition labels use ASCII letters, digits, `_`, `-`,
or `.`, with a maximum length of 15.

Ordinary values default to namespace `espos_settings`; credentials use the
separate `espos_secrets` namespace through the explicit `secret=true` parameter.
Separate namespaces are an access convention, not encryption or process
isolation. Do not expose the secrets namespace in an administrative GET route,
logs or diagnostics. Generated ESP-OS startup uses its configured ordinary
namespace, usually `espos_cfg`.

The MQTT convention is key `mqtt` for a schema-1 JSON object of runtime MQTT
overrides and key `mqtt_auth` in the secret namespace for credentials.
Applications should ignore
unknown fields and require expected types, lengths and a supported schema
before applying an override. This storage component does not reconnect a
running client or activate a stored configuration automatically.

`migrate(key,targetSchema,callback)` loads and validates the old record, provides
a bounded mutable payload to the callback, then commits one replacement record.
A callback failure, schema downgrade or storage error returns failure. The
memory backend deterministically injects failed writes for tests; real NVS
provides its native power-loss semantics. Migration and reset across multiple
keys are not a single transaction. `factoryReset(false)` clears only the
ordinary namespace; `factoryReset(true)` additionally clears credentials and
reports errors. It never touches Wi-Fi/vendor namespaces or an entire partition.

With `requireEncrypted=true`, missing encryption support or keys fails closed.
For native encrypted startup, enable `CONFIG_NVS_ENCRYPTION`, provision a
supported security scheme and keys separately, and call this service **before**
other code initializes that NVS partition. This service reads existing keys and
uses `nvs_flash_secure_init_partition`; it never generates keys or resets NVS.
ESP-IDF's secure init accepts an already initialized plaintext partition, and
its public API does not attest the existing mode. Consequently the service
refuses an already initialized partition unless it previously verified that
partition itself. An injected backend may assert `encrypted=true` only when the
application has established that property. Encryption is not a schema migration.

The permanent scratch buffer and `MemoryBackend` storage are bounded static or
caller-owned buffers. Scratch and removed/replaced memory records are wiped.
Native NVS handles follow the SDK release contract; the service never deinitializes
a shared partition. Concurrent operations return `Busy`; serialize lifecycle and
retry `stop` after concurrent work finishes.

See `examples/runtime_settings/Settings.cpp`. Host verification:

```sh
cmake -S tests/runtime_settings -B build/runtime-settings
cmake --build build/runtime-settings
ctest --test-dir build/runtime-settings --output-on-failure
```

The tests cover key and JSON validation, buffer bounds, failed replacement,
schema migration/downgrade, secret isolation, CRC corruption, explicit reset and
stop/restart persistence. They do not claim hardware power-loss testing.

# Optional application services

Choose libraries in Project Creator's **Libraries** page and configure them in
**Services**. Its seven pages cover OTA, runtime settings, diagnostics,
application state, mDNS, HTTP/HTTPS and the persistent MQTT outbox. Both firmware
profiles support library-only APIs and separately configured automatic startup.
Existing projects do not acquire new automatic services. Regenerate to apply
settings and partition changes; existing application sources are preserved.

| Component | Guide | Automatic startup |
|---|---|---|
| `ota_manager` | [Updates and rollback](ota-manager.md) | After Wi-Fi and time sync; worker remains idle until a request |
| `runtime_settings` | [Settings and secrets](runtime-settings.md) | After SDK/display, before Wi-Fi; never erases NVS automatically |
| `diagnostics` | [Health and crash reports](diagnostics.md) | After Cron; periodic metrics and optional named watchdog user |
| `app_state` | [State and LVGL bindings](app-state.md) | Queue ready before application UI; consumer dispatch stays on the UI task |
| `mdns_service` | [LAN discovery](mdns.md) | After Wi-Fi and configured HTTP; advertises while station has IPv4 |
| `http_service` | [HTTP client/server](http-service.md) | After Wi-Fi and selected settings/storage/diagnostics/state services |
| `mqtt_outbox` | [Durable MQTT](mqtt-outbox.md) | After configured MQTT manager and mounted FAT |

Aspect gates final readiness on all selected services, including custom
application health nodes. Only then is a pending OTA image confirmed. Signed
updates require ESP-IDF signature verification on update and boot; otherwise
requests fail closed. Explicit unsigned development mode still verifies HTTPS.
Booting does not download or reboot for an update. The application calls
`espos::services::requestUpdate()` or an authenticated client posts an update.
Its URL defaults to the configured URL; application readiness is required.

The shared worker uses a permanent 12 KiB internal stack on core 0 at priority 1.
Filesystem I/O and state-command forwarding run there, away from LVGL/MQTT
callbacks. Dynamic ESP-OS buffers use Grasp; SDK/vendor allocators retain their
supported contracts. Timed-out cleanup retains resources and prerequisites.

## Authenticated administration

Configure a private bearer-token file (32–96 visible ASCII bytes, optionally
ending in one CR/LF pair). Every route requires `Authorization: Bearer <token>`.
For HTTPS select TLS and provide a matching PEM certificate and private key.
Plain HTTP is an explicit LAN mode and exposes its bearer token and contents
to the network. Public certificate assets are bundled under `config/`; private
keys/tokens use ignored `.espos/secrets/` files and are absent from preferences,
YAML, public metadata and credential-derived hashes. Generated private headers
and device firmware necessarily contain the selected credentials.

| Route | Method | Behavior |
|---|---|---|
| `/api/status` | GET | Uptime, free/minimum heap and PSRAM, largest block, internal RAM, sampled task stack high-water mark, reset reason, counters, runtime config error and OTA state/result/progress |
| `/api/settings?key=app` | GET | Read a public record; secret reads are denied |
| `/api/settings?key=app&schema=1` | PUT | Atomically save bounded JSON (2048 bytes, depth 16) |
| `/api/settings?key=mqtt` | PUT | Save public MQTT overrides and reload the session in the background |
| `/api/settings?key=mqtt_auth&secret=1` | PUT | Save schema-1 username/password; never returned by GET |
| `/api/settings?key=wifi&secret=1` | PUT | Queue `{ "ssid": "network", "password": "..." }`; return 202/reboot-required |
| `/api/state?key=room/temperature` | PUT | Queue bounded UTF-8 text for widgets/application consumers |
| `/api/files?path=example.txt` | GET | Stream a relative FAT file, up to 64 KiB; reject traversal |
| `/api/files/list?path=assets` | GET | List up to 64 direct FAT directory entries; empty path selects the mount root |
| `/api/files?path=example.txt` | PUT | Stage and flush a binary upload of at most 64 KiB, then publish it in the same directory |
| `/api/files?path=example.txt` | DELETE | Delete one regular FAT file; directory and recursive removal are rejected |
| `/api/scheduler` | GET | Snapshot up to 16 managed task records and 16 cron jobs, with a truncation indicator |
| `/api/scheduler` | POST | Cooperatively pause, resume or stop an existing cron job |
| `/api/crash` | GET | Stream a stored crash report, up to 64 KiB; do not erase it |
| `/api/update` | POST | Request the plain-text HTTPS URL in the body, or the default URL when empty |
| `/api/reboot` | POST | Explicitly schedule reboot after returning the response |

### Files and scheduler management

These administration routes use the same bearer authentication and optional TLS
as status and settings. Authentication occurs before reading an upload body.
The HTTP server accepts up to 65,536 request bytes to support binary uploads;
settings still accept at most 2,048 bytes, scheduler commands at most 512 bytes
and four JSON nesting levels, and application state keeps its own value limit.
Filesystem work runs in the HTTP server's task rather than an LVGL or MQTT
callback. File-management requests are serialized with each other.

File paths are relative to the configured FAT mount. Absolute paths, drive
prefixes, backslashes, empty/`.`/`..` components, control characters and internal
`.espos-upload-` names are rejected. Native fixtures also reject symbolic links
at each path component; the target FAT filesystem has no symbolic links.
Listing skips internal staging files and links and returns this shape:

```json
{"entries":[{"name":"logo.bin","path":"assets/logo.bin","directory":false,"size":1234}],"truncated":false}
```

Directories are listed directly, without recursive traversal. A directory must
already exist before uploading a file into it. Downloads and uploads retain a
64 KiB limit; oversized uploads leave the existing file unchanged. Uploads use
an exclusively created staging file in the destination's directory and flush
and sync it before renaming. POSIX hosts replace the target by atomic rename.
FAT does not support atomic overwrite: replacement uses a same-volume backup
and restores it on an ordinary publication failure. A power loss during that
FAT replacement window can leave the original in a `.espos-upload-*.tmp.bak`
recovery file. An unrecoverable I/O error retains that backup rather than
deleting the original. This protocol is not a power-loss transaction for FAT.

The scheduler snapshot contains `tasks`, `jobs`, `truncated` and a `cron`
service-status object. Managed task records include name, state, configured
`stack_bytes`, priority, core, period ticks and execution count. This is the
configured stack budget, not a per-task high-water measurement. Cron records
include name, state, schedule, run/skip counters, next due time, callback/clock
flags and last error. Intervals and monotonic due times use microseconds;
calendar times use UTC Unix seconds. Task IDs, job IDs and unsigned 64-bit
counters/times are decimal strings so JavaScript clients do not lose precision.
Snapshot arrays are bounded and set `truncated` when more records exist.

```json
{"kind":"cron","id":"42","action":"pause"}
```

Actions are `pause`, `resume` and `stop`. A positive JSON integer ID is accepted
only within JavaScript's safe-integer range; decimal strings support the full
unsigned 64-bit range. Invalid commands return 400, unknown jobs 404, stopped
jobs that cannot resume 409, and backend failures 503. Pause and stop retain
the scheduler's cooperative semantics: they wake an interrupted job delay and
prevent future invocations, while an active callback returns normally. This
route does not kill tasks or expose task priority/affinity changes.

MQTT public fields are `broker`, `port`, `client_id`, `tls`, `server_name` and
`allow_plaintext_credentials`. Authentication belongs in the secret `mqtt_auth`
record. The manager first joins the old Agent, then loads the record and
reconnects. Malformed/corrupt records preserve generated defaults and report
`runtime_config_error`. TLS still uses the configured trust anchor.

Queued Wi-Fi credentials do not disrupt the current station. On the next boot,
only a matching SSID/IP connection promotes them to the verified record.
Failure discards that candidate and tries the previous verified network before
provisioning. A newer candidate survives completion of an older attempt. Reboot
is an explicit API/application action, not a side effect of saving settings.

NVS encryption must be explicitly provisioned. `require_encryption` rejects an
unattested partition; it never creates keys, erases flash or programs eFuses.
Watchdog timeouts round up to SDK seconds (maximum 60); zero leaves the policy
under application control. Crash capture reserves 64 KiB. OTA reserves two
equal slots and OTA metadata while preserving existing data offsets. Select the
actual flash capacity; ESP-IDF checks that the firmware fits both slots.

## Live state and durable messages

Textual incoming MQTT messages become state keys when automatic state is on.
Bind existing widgets on the LVGL task as described in [the state guide](app-state.md).
No authored design is renamed or modified. Metrics also appear as
`system/free_heap`, `system/free_psram`, `system/uptime_ms` and
`system/ota/progress`. Slider/switch actions enter a bounded RAM command queue;
the worker forwards them through the configured outbox or Agent. RAM acceptance
does not imply persistence or broker acknowledgment; inspect rejection counters.

Applications needing durable acceptance use the worker API:

```cpp
#include "OptionalServices.h"
bool save_measurement() {
    static constexpr char reading[] = "23.5";
    return espos::services::enqueue("room/temperature", reading, sizeof(reading)-1)
        == ESP_OK; // Includes journal fflush + fsync; call from a worker.
}
```

The outbox never evicts unacknowledged records. A matching QoS1 acknowledgment
must itself be durably committed before removal. Interrupted delivery can
produce duplicates; consumers should tolerate them. Provision/mount FAT first.
An automatic journal may use at most half an internal FAT partition, leaving
space for filesystem overhead and other files. Library-only applications can
use their own mounted filesystem and lifecycle.

## Validation

Each component includes examples and native tests. Integration tests exercise
real LVGL widgets, real Agent acknowledgments, interrupted journals, auth and
size bounds, settings migration/CRC, queued Wi-Fi candidates, runtime overrides,
startup dependencies and retained cleanup. SDK fixtures compile/link all seven
together against ESP-IDF 6.1.1. They use dummy credentials/sample certificates
and do not update a physical device or contact an external broker.

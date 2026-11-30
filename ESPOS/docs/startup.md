# Aspect-managed ESP-OS startup

Both built-in `app_main` entry points call `espos::startup::start_boot()`.
Aspect owns the late startup graph for Minimal and Full, using Grasp for graph
and task allocations. Its worker runs on core 0 at priority 1, with an internal
stack; graph allocations prefer PSRAM with internal fallback. FreeRTOS, clocks,
heaps/PSRAM and the early SDK trace encoder initialize before this graph.

`ESP_OS_READY` is emitted only when **every required node** has passed its
readiness check. A successful task creation or an accepted Wi-Fi request is
not sufficient. An enabled required service that fails prevents dependent
starts, triggers rollback, and emits `ESP_OS_STARTUP_FAILED` with service errors.

## Graph and profiles

Only selected boot services are registered. Minimal has SDK/cron/application
nodes, plus configured FAT, tracing/streaming and Wi-Fi when selected. Full adds
configured I2C sensors, the optional external trie runtime and, on a supported
display port, LVGL. Physical automatic display startup includes CrowPanel P4
and CrowPanel Advance 7 ESP32-S3; QEMU uses its virtual display. Application
display callbacks support other panels.

```mermaid
flowchart TD
    SDK[SDK ready] --> Display[First boot screen frame ready]
    Display --> Cron[Cron ready]
    Display --> Capture[Trace capture ready]
    Cron --> Storage[Configured FAT ready]
    Capture --> Stream[Trace stream ready]
    Storage --> Stream
    Cron --> Drivers[Configured sensors ready]
    Storage --> Drivers
    Drivers --> Trie[External trie policy satisfied]
    Storage --> Trie
    Trie --> UI[LVGL UI ready]
    UI --> WiFi[Station IP or setup AP ready]
    Storage --> WiFi
    WiFi --> Time[SNTP startup attempt settled]
    Cron --> Time
    Cron --> App[Application ready]
    Stream --> App
    Drivers --> App
    Trie --> App
    UI --> App
    WiFi --> App
    WiFi --> Network[DDNS/UPnP background workers ready]
    WiFi --> MQTT[MQTT manager ready]
    Time --> MQTT
    Time --> App
    Network --> App
    MQTT --> App
    Display --> Settings[Runtime settings ready]
    Settings --> WiFi
    Settings --> State[Application state queue ready]
    State --> UI
    Cron --> Diagnostics[Diagnostics ready]
    WiFi --> HTTP[Authenticated admin server ready]
    Settings --> HTTP
    Storage --> HTTP
    Diagnostics --> HTTP
    HTTP --> MDNS[Local discovery ready]
    WiFi --> MDNS
    WiFi --> OTA[Idle update manager ready]
    Time --> OTA
    MQTT --> Outbox[Durable outbox ready]
    Storage --> Outbox
    State --> App
    Diagnostics --> App
    HTTP --> App
    MDNS --> App
    OTA --> App
    Outbox --> App
```

Absent optional nodes and their edges are omitted. SDK readiness is also a
direct prerequisite of every service. The application gate depends on all
selected services. When selected, `display.ready` is a direct prerequisite of
every later service, including storage, sensors, trie loading and Wi-Fi.
Headless Full initializes its local sensors/trie before Wi-Fi.
Aspect executes callbacks sequentially; independently created service tasks
run concurrently under FreeRTOS.

| Service | Readiness requirement |
| --- | --- |
| `sdk.ready` | FreeRTOS is scheduling; the internal heap is available at startup |
| `display.ready` | LVGL and panel output initialized; the first graphical boot frame has been refreshed |
| `cron.ready` | Dispatcher has actually run on core 0 at its configured priority (default 20) |
| `trace.capture.ready` | SDK recorder is running |
| `storage.ready` | Configured FAT volume is mounted; formatting remains disabled |
| `trace.stream.ready` | Console drain task has entered its loop |
| `drivers.ready` | Every configured I2C bus and sensor initialized and registered successfully |
| `trie.ready` | Installed external model validated/opened, or optional external partition is explicitly absent/erased |
| `ui.ready` | Required touch/input and the authored UI or default keyboard initialized successfully on the existing display task |
| `wifi.ready` | Station received a nonzero IP for the owned interface, or setup AP start event and all HTTP routes are ready |
| `sntp.ready` | SNTP worker and optional daily job are ready; startup sync succeeded, timed out, or was explicitly deferred for an unavailable station network |
| `network.services.ready` | Configured automatic DDNS/UPnP workers have entered and their event watches/configuration are ready; remote outages retry in the background |
| `mqtt.ready` | Configured MQTT manager and event watches are ready; broker connection/retry and TLS clock wait continue in the background |
| `settings.ready` | Versioned settings/secrets namespaces opened under the requested encryption policy |
| `diagnostics.ready` | Metrics and optional owned watchdog subscription initialized; service worker entered |
| `state.ready` | Bounded state queue allocated and command sink ready before UI creation |
| `http.ready` | Authenticated configured HTTP/HTTPS listener accepted routes and started |
| `mdns.ready` | Discovery event watches registered; responder advertises while station IP is usable |
| `ota.ready` | Partition/trust policy checked and idle update worker ready; no update is requested at boot |
| `outbox.ready` | Configured directory opened/recovered on the already-mounted FAT volume |
| `application.ready` | All selected prerequisites passed; Minimal's static application task has entered |

The [optional services guide](services.md) describes configuration, the shared
worker, secure administration and live MQTT/LVGL updates. Application-defined
Aspect health nodes participate in final readiness; only the overall ready
callback confirms an OTA image pending validation. Failed or timed-out cleanup
keeps prerequisites active until retry succeeds. The prerequisite mask supports
32 services; the current graph uses at most 21.

## Optional network time

Project Creator's **Time** tab configures the optional native SNTP client.
Default settings use `pool.ntp.org`, try synchronization during startup, and
register the named `sntp_daily` Cron job every 24 hours. The service starts after
`wifi.ready` and `cron.ready` in either profile. An LVGL boot screen shows
**Time synchronization** while this stage runs.

The managed client requires a station IP; a provisioning AP alone does not
satisfy its network callback. In that case startup sync is deferred immediately,
and the client tries when a station connection becomes available. An unreachable
time server ends the bounded attempt (15 seconds by default), logs the error and
allows boot to continue. Failed attempts retry in the background no more often
than once per minute. Each daily callback queues work rather than blocking a Cron
worker. Daily scheduling uses monotonic 24-hour intervals, so it works before the
UTC clock has been initialized and survives wall-clock changes.

**`sntp.ready` describes startup policy completion, not a guaranteed valid clock.**
Use `espos::sntp::Client::instance().status().synchronized` and `last_sync_utc` to
check actual synchronization. Applications needing correct time before a service
starts can add an Aspect condition for that flag and make their service depend on
it. SDK initialization, worker creation and schedule-registration failures remain
startup errors. The graph gives SNTP its configured attempt timeout plus five
seconds, separately from the ordinary 35-second service deadline.

Rollback cancels the daily job and joins the time-sync worker before releasing
SNTP or Wi-Fi resources. Failed cleanup retains dependencies for an explicit
retry. System UTC remains set after a successful stop.

Clearing both automatic sync options exports the library for application-managed
use without adding the built-in startup node. This mode can use Ethernet on
processors without Wi-Fi. The older **coreSNTP** checkbox remains a separate
protocol-only library and does not configure the system clock or startup jobs.
See the [SNTP library guide](sntp.md) for examples, configuration and inspection.

## Graphical boot screen

LVGL-enabled automatic display startup shows an ESP-OS boot screen with a
progress bar, percentage and current service text. No extra setting is needed.
This uses the existing CrowPanel P4 and ESP32-S3 QEMU display ports; other targets
need a display port before automatic graphical startup is available. LVGL
continues to require the Full profile.

Project Creator's **Customize boot screen...** button and **Boot** tab configure
the title, optional PNG logo and seven colors. These are saved in preferences,
project metadata and the `boot_screen` YAML section. The logo is compiled into
flash so it can appear before storage mounts; live startup messages and progress
remain automatic. See [appearance settings](boot-screen.md) for import limits,
portable assets, defaults and YAML examples.

`start_boot()` requests panel output before allocating or registering the Aspect
graph. The UI task paints compiled-in labels and shapes, with no dependency on
FAT, trie files, fonts on disk, touch initialization or application assets. The
graph waits for the first refreshed frame before starting the later services.
The panel's required power, clocks and hardware initialization still precede
that frame. Touch/input is attached during the later application UI phase.

Aspect events are copied into a fixed, synchronized progress mailbox; only the
display task calls LVGL. Text identifies the service being started or checked,
such as `Filesystem`, `Prediction model` or `Wi-Fi`. Percentage uses the actual
number of ready graph nodes, including application extension nodes. It moves
forward, stays below 100% during initialization, and reaches 100% only after
Aspect reports the whole graph ready. It represents completed startup stages,
not an elapsed-time estimate.

The boot screen is a modal overlay on the display's top layer. Authored UI screen
loads and the default keyboard initialize beneath it. After successful startup,
the UI task paints a 100% frame and removes the overlay to expose the application.
A required-service failure instead shows a red failure status and preserves the
functioning boot renderer after application rollback. Panel/output failure is
reported through serial diagnostics when no graphical display is available.

`espos_keyboard/Startup.h` exposes `begin_boot_screen()`,
`boot_screen_status()`, `update_boot_progress()` and `finish_boot_screen()` for
custom startup integration. The managed boot sequence calls these automatically.
`stop_application_startup()` waits for application widget cleanup while retaining
panel output; `stop_startup()` cooperatively stops the entire display task.
Lifecycle calls must be serialized in task context. Progress updates and status
snapshots can cross tasks. The existing `begin_startup()` entry point also works
alone, initializing display, input and application together.

Serial markers `ESP_OS_BOOT_SCREEN_READY`, `ESP_OS_BOOT_PROGRESS`,
`ESP_OS_BOOT_SCREEN_DONE` and `ESP_OS_BOOT_ERROR` support startup diagnostics.
The READY marker follows the first refresh; DONE follows the visible handover.

The external `ngram` partition remains optional. With no external model, a
keyboard uses its compiled models; a headless predictor remains empty. Missing
optional data is logged explicitly. A corrupt installed model or allocation
failure is an error rather than a ready predictor. GPIO, ADC, DAC, LEDC, RMT,
PCNT, GPTimer and TWAI remain application-owned code-only drivers.

Wi-Fi connects asynchronously, with a 25-second saved-network attempt and a
bounded setup-AP fallback. With LVGL enabled, the display shows available
networks and password entry through the shared ESP-OS keyboard when the saved
network is unavailable. A successful station connection is verified before its
credentials are saved. Startup then continues to the application without a
restart. Password entry has no overall startup deadline; incorrect credentials
and save errors remain on the setup screen so the user can retry. Individual
network operations retain their own deadlines.

Without LVGL, AP provisioning readiness means the browser setup is usable; it
does **not** promise Internet connectivity. A headless client needing a station
link must add its own station/IP gate. Wi-Fi selected on a processor/build
without a radio backend fails readiness instead of silently reporting a usable
network. The QEMU overlay leaves Wi-Fi disabled because it has no Wi-Fi station.

## Gates, timeouts and errors

Configured automatic DDNS and UPnP services share the optional
`network.services` stage after Wi-Fi in either profile. Their dedicated workers
handle IP changes/reconnects and retries without blocking LVGL or the SDK event
thread. Selecting their libraries without automatic mode retains caller-owned
APIs. See [automatic network services](network-services.md) for settings,
readiness, status and shutdown behavior.

The optional MQTT manager has its own `mqtt` stage after Wi-Fi and configured
SNTP, with an independent worker so broker/TLS retries do not stall DDNS/UPnP or
the UI. [MQTT setup](mqtt-startup.md) documents credentials, CA/time requirements,
reconnect ownership, status and the configured Agent API.

Each service has three nodes: `name` starts it, `name.settled` waits until its
status is no longer pending, and `name.ready` validates success. Terminal errors
end the wait promptly but fail the ready gate. A pending service times out after
35 seconds; polls default to 20 ms. The graphical Wi-Fi credential wait is
explicitly unbounded so a user can finish typing; downstream SNTP and application
nodes remain gated until a saved, usable station connection exists. Group waits
are interruptible by Aspect pause/stop. All init callbacks are inert because Aspect's initialization wave
does not wait for group readiness: hardware starts belong in `.start()`.

Native SDK calls still obey their SDK timeouts. Aspect cannot forcibly interrupt
a blocking callback; callback deadlines are checked after it returns. The
configured sensor attempt is cached once per boot, including its first error;
already registered legacy sensors/buses have process lifetime and are not
reinitialized on a failed boot retry.

Rollback stops automatic network services before their Wi-Fi/SDK prerequisites,
then stops application UI, Wi-Fi and trace streaming, closes the external trie,
and unmounts configured FAT in reverse dependency order. A failed stop retains
the resource and blocks teardown of prerequisites it may still use. A new run
cannot reopen those prerequisites until retained cleanup succeeds. SDK
bootstrap/trace capture and cron remain process-owned for diagnostics and
scheduled jobs. Minimal's fixed application task is parked and reused rather
than deleting/recycling a live static TCB.
Successful explicit shutdown stops the display too. On a failed graphical boot,
application widgets are retired before their model/filesystem dependencies, but
the independent error display remains alive for diagnostics.

## Application services and inspection

When the explicit `ESPOS_NGRAM_BENCH_CASES` diagnostic option is supplied, Full's
application node runs the benchmark and waits for its result. It owns a separate
predictor workspace, reports parity failures as startup errors, and joins the
finite task before model teardown. This diagnostic application gate has a
10-minute timeout; other service gates retain 35 seconds. Ordinary builds do
not start this diagnostic.

The firmware exposes `main/Startup.h`. Override the weak registration function
in a source included by your application component to add services before
registration closes. Twelve additional nodes are reserved. Protocol library
selection provides APIs; it does not invent broker addresses, credentials,
servers or application connections.

```cpp
#include "Startup.h"

namespace espos::startup {
aspect::AspectResult configure_application_startup(aspect::Aspect& boot) {
    // These functions are supplied by the application. This assumes a usable
    // local Wi-Fi mode; add a station-only gate if the connection needs it.
    auto service = boot.add("my.service", [] {})
        .depends("wifi.ready")
        .start(start_my_service, stop_my_service);
    if (!service) return service.result();
    auto readiness = boot.addGroup("my.service.ready")
        .depends("my.service").condition(my_service_is_ready, 10000);
    return readiness.result();
}
}
```

Check `espos::startup::ready()`, `lifecycle().getDiagnostics()`, or
`plan().last_error(Service::Wifi)` for state. Logs include
`ESP_OS_SERVICE_READY: <name>.ready` for validated nodes. `start_boot()` is a
once-per-boot entry point and returns acceptance, not completion. Lifecycle
registration/control calls require their documented task-context serialization.
Application registration hooks add nodes to the existing graph; they must not
replace the managed lifecycle's internal change/ready/failure observers, which
also publish progress, hand over the display and enforce cleanup diagnostics.

For deliberate shutdown use `lifecycle().stop()` and wait for Stopped. If
built-in cleanup failed, inspect errors and call `retry_cleanup()` from a
serialized task after Stopped/Failed before attempting `lifecycle().start()`.
Custom stop callbacks must stop accessing borrowed resources before returning
success. A custom shutdown error conservatively retains model/filesystem
resources until reset; there is no automatic restart or hidden forced deletion.

## Export and legacy applications

Project Creator exports the startup graph and adapter source for both profiles.
Regeneration updates owned/known pristine integration files, backs them up and
preserves customized application entry points. Authored UI assets stay intact;
their managed startup adapter is upgraded separately when recognized.

Built-in entry points define `espos_startup_uses_aspect()`. Trace and FAT wrappers
then defer their late startup to the graph. A custom entry point without that
marker retains legacy wrapper behavior: configured FAT mounts before application
code (failure logged), then optional trace streaming starts. Custom applications
adopting the graph should define the same marker and call `start_boot()`.
Cron's SDK initializer likewise defers creation to Aspect for managed entry
points, while preserving early boot autostart for legacy applications.

See [tests](../tests/startup/README.md) and the [Aspect API guide](aspect.md).

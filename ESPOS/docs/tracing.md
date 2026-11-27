# ESP-OS application tracing

ESP-OS Trace is an LVGL desktop application for inspecting task execution,
CPU occupancy, queue operations and application markers. It runs on the PC;
the firmware records events in a bounded internal-RAM ring. Start with the
[viewer guide](../tools/ESPOSTrace/README.md) for installation and controls.

## Enable capture

In ESPOS Project Creator, open **Trace**, select **Include application trace
recorder**, choose the buffer size, and optionally select **Stream over console
at startup**. Generate or regenerate, then build and upload. **Open ESPOS Trace**
launches the viewer with the selected serial port and baud rate prefilled.
Disconnect Project Creator's serial monitor before connecting the viewer to
that port. Changing capture settings requires regenerating the project.

## Live tracing in QEMU

Enable **Include application trace recorder**, generate or regenerate the
project, and leave **Open live trace with QEMU** checked in Project Creator's
Trace tab. **Upload to QEMU** builds and starts your application, opens the
emulated display, and opens ESP-OS Trace connected to its live output. The
timeline follows incoming events; turn off **Follow live** to inspect an older
interval while capture continues. Use **Save** to save the captured events.

QEMU uses a separate configuration overlay that enables console streaming,
including when the hardware's **Stream over console at startup** setting is
off. The hardware YAML and SDK configuration are preserved. The automatic
viewer checkbox is remembered as a desktop preference and does not require
regenerating firmware when toggled. QEMU emulation currently supports ESP32-S3.

The fixed default trace endpoint is **127.0.0.1:45678**. Change **QEMU trace
port** in Project Creator's Trace tab to any port from 1 to 65535. The choice
is remembered, and both QEMU and the trace viewer use the same port automatically.
Changing the port does not require regenerating firmware; restart QEMU to apply
it. An occupied port produces an error so you can choose another port.

To reconnect while QEMU runs, use **Open ESPOS Trace** in Project Creator's
Trace tab. You can also enter the port shown there or in the QEMU output into
the viewer's **QEMU 127.0.0.1 port** field, then click **Connect QEMU**.
Closing or disconnecting the trace viewer leaves the emulated application
running. Stopping QEMU ends the live connection and its automatically launched
viewer. Save the capture before stopping emulation.

For a project already built with tracing and startup streaming enabled, launch
directly from the workspace root:

```powershell
python ESPOS/tools/qemu/run.py --project C:/path/to/project --trace-viewer ESPOS/build/espos-trace/bin/ESPOSTrace.exe
```

`--trace-port 45678` starts the relay without opening a viewer and prints
`ESPOS_QEMU_TRACE_PORT=45678`. Attach with `ESPOSTrace --qemu-port 45678` or
the viewer controls. The relay listens only on loopback, sends the same UART0
bytes to the existing console log, and keeps bounded replay for late attachment.
It supports up to four readers, with a 1 MiB replay buffer and 2 MiB pending
limit per reader. A slow reader is disconnected instead of stalling QEMU;
reconnect to resume capture. UART1 touch input and QMP display control remain
separate from the trace connection.

The runner's advanced `--trace-port 0` option still selects an available port
automatically. Project Creator uses the fixed port you selected.

The same settings are available in YAML:

```yaml
trace:
  enabled: true
  buffer_events: 1024
  stream: true
```

Tracing defaults to off. The 128–4096 record setting uses 64 bytes per record
(1024 records = 64 KiB), plus the fixed object registry, recorder state and,
when streaming, the drain worker's stack. Capture storage stays in internal
RAM. It does not depend on PSRAM availability. A 128-entry registry retains
object identities for the session, including deleted objects; excessive object
churn is reported as loss. Stop and start a new session to reclaim deleted
dictionary entries. Increasing the buffer extends the history, but does not
increase serial bandwidth.

The ESP-IDF 6.1 external encoder interface connects the recorder to the native
FreeRTOS hooks without modifying the copied kernel. It records SDK tasks as
well as ESP-OS application tasks. Generated SDK defaults select the external
encoder, no SDK transport, trace-facility hooks and the shared `esp_timer`
clock. ESP-OS provides its own console drain. Another trace encoder cannot be
enabled at the same time.

## Application markers and snapshots

For an application component using markers, declare a dependency on
`espos_trace` and include `espos/Trace.h`:

```cpp
#include "espos/Trace.h"

void process_frame()
{
    espos_trace_user("frame begin", 0);
    // Application work.
    espos_trace_user("frame end", 1);
}
```

Markers copy up to 23 complete UTF-8 bytes and a signed 64-bit value.
The capture callbacks do not allocate, log, block or use FreeRTOS queue/mutex
APIs. Console export happens in normal task context. `espos_trace_stop()`
freezes capture; `espos_trace_dump_console()` stops and emits the retained
snapshot. `espos_trace_start()` is idempotent during recording and starts a new
session after a stop. The optional streaming worker starts before the existing
`app_main`; enabling tracing does not require rewriting application sources.
These APIs are available in enabled builds; guard optional application calls
with `CONFIG_ESPOS_TRACE_ENABLE` when building both configurations.

## Timing and loss

Timestamps have **one-microsecond resolution** and use a shared clock across
cores. Running intervals end at scheduler events. The CPU summary reports busy,
idle and unknown coverage separately. A sequence gap invalidates inferred
execution on every core until a new switch-in is observed for that core.
Missing records are never treated as idle time. CPU busy percentage describes
the known interval, so always inspect its coverage alongside it.

The hook path uses a short interrupt-masked try-lock. Contention drops an event
instead of waiting on another core while a scheduler lock is held. Ring
overwrites, contention, object-registry exhaustion, sequence gaps, host eviction
and receive-buffer drops are visible. The ring always retains the newest
records. The streaming worker's own queue/console operations are suppressed
to avoid recursively tracing console output; its task switches remain visible.

Console streaming affects workload timing and is limited by the selected baud
rate. For example, 115200 baud carries roughly 11.5 kB/s with 8N1 framing;
text event records can exceed that rate on an active scheduler. Prefer a faster
supported console rate or an on-demand snapshot for busy workloads. This first
version does not claim cycle-level profiling, ISR execution spans, stack/heap
profiling, or measured physical-board overhead. QEMU validates functionality,
not real-board timing.

## Version 1 capture format

`.etrace` is UTF-8 line-oriented text. Normal serial log lines may be interleaved
and are ignored by the importer. Fields are comma separated; numbers are
decimal. Text is UTF-8 encoded as hexadecimal bytes, allowing commas and line
breaks without escaping. Examples below describe the fields, not literal data:

```text
@ETR,1,H,session,1000000,cores,capacity
@ETR,1,E,session,sequence,timestamp_us,core,type,object_id,related_id,value,text_hex
@ETR,1,S,session,overwritten,object_drops
```

`H` begins or repeats a capture header. A changed session resets the viewer's
capture. `E` contains an event; sequence numbers are global and monotonically
increasing from 1, with skipped numbers indicating loss. Sequence 0 is reserved
for out-of-band task/queue definitions (types 1 and 10), with timestamp 0;
these carry metadata without inventing a creation time. The device repeats headers and definitions
while streaming so a viewer can attach after boot. `S` gives cumulative device
loss counters: `overwritten` combines ring overwrites and lock-contention
drops, while `object_drops` reports failed registry allocations. Do not add
sequence-gap counts to these counters: they can describe the same loss.

| Type | Meaning | Object / related object | Value |
| --- | --- | --- | --- |
| 1 | Task definition/create | Task / 0 | Priority |
| 2 | Task delete | Task / 0 | 0 |
| 3 | Switch in | Task / 0 | 0 |
| 4 | Switch out | Task / 0 | 0 |
| 5 | Task ready | Task / 0 | 0 |
| 6 | Task blocked | Task / queue when applicable | Delay or operation value |
| 7 | Queue send | Task / queue | Queue occupancy |
| 8 | Queue receive | Task / queue | Queue occupancy |
| 9 | Application marker | Task / 0 | Application value |
| 10 | Queue definition/create | Queue / 0 | Queue length |
| 11 | Queue delete | Queue / 0 | 0 |
| 12 | Priority change | Task / 0 | New priority |

Object IDs are session-local identities, not raw pointers; a reused handle gets
a new ID. Task and queue names are dictionary metadata. Naming queues with
`vQueueAddToRegistry` requires a nonzero `CONFIG_FREERTOS_QUEUE_REGISTRY_SIZE`;
otherwise queues still have numeric IDs and capacity information. Host saves preserve
definitions and retained events; a `# ESPOS_TRACE_HOST_EVICTED=` comment records
prior host eviction. The viewer retains up to 250,000 events and bounds input
lines, metadata and serial buffering. Unsupported versions and malformed
trace records are reported instead of silently decoded.

## Relationship to FreeRTOS+Trace

[FreeRTOS+Trace](https://freertos.org/Documentation/03-Libraries/02-FreeRTOS-plus/05-FreeRTOS_Plus_Trace/00-FreeRTOS_Plus_Trace)
points to Percepio Tracealyzer and its recorder. The
[Percepio recorder source](https://github.com/percepio/TraceRecorderSource)
has an Apache-2.0 license; the Tracealyzer desktop product is separate.
The initial ESP-OS implementation uses its own documented capture format and
viewer. It does not import Percepio `.psf` or SystemView recordings and does not
claim compatibility with their decoders. The model/import layer is separate
from LVGL so another supported format can be added later.

The recorder follows Espressif's
[custom trace integration](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/tracing/custom-trace-library.html)
and its callback reentrancy constraints. The checked-out SDK and kernel remain
the project's pinned ESP-IDF 6.1 versions.

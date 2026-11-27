# ESP-OS native FreeRTOS capture

This optional component captures the SDK's native tasks as well as application
tasks; it does not depend on the ESP-OS TaskScheduler wrapper. It uses ESP-IDF
6.1's registered external trace encoder and its supported FreeRTOS hook header.
It does not patch the kernel. Leave `ESPOS_TRACE_ENABLE` disabled for normal builds.

Enable these SDK settings in addition to `CONFIG_ESPOS_TRACE_ENABLE=y`:

```
CONFIG_ESP_TRACE_LIB_EXTERNAL=y
CONFIG_ESP_TRACE_TRANSPORT_NONE=y
CONFIG_ESP_TRACE_TS_SOURCE_ESP_TIMER=y
CONFIG_FREERTOS_USE_TRACE_FACILITY=y
```

The component must be in the main component's dependency list. It must be the
only external FreeRTOS trace hook/encoder provider. The encoder starts capture
during SDK initialization. `--wrap=app_main` starts the optional console worker
in normal task context before calling the application's original `app_main`;
existing generated/custom main sources do not require an added initialization
call. `CONFIG_ESPOS_TRACE_STREAM=y` enables this automatic worker.

The public C API is in `include/espos/Trace.h`. `espos_trace_start()` is
idempotent during capture. After stopping, start begins a new session and clears
the old ring. `espos_trace_dump_console()` stops recording and exports the retained
snapshot. A streaming worker and snapshot export serialize console access;
neither path prints while holding the capture spinlock. Other application log
lines can share the console. Preserve the complete `@ETR` lines when saving logs.

The ring occupies exactly `64 * ESPOS_TRACE_BUFFER_EVENTS` bytes of internal
DRAM, 64 KiB by default, plus a fixed 128-object dictionary and recorder state
(about 5 KiB on ESP32). Deleted object names remain available until the next
session; reused task/queue addresses get new IDs. If this bounded dictionary
fills, affected events are skipped and counted rather than conflating identities.
Starting a new session compacts inactive entries. Streaming adds a 4096-byte
FreeRTOS task stack and normal task/mutex allocations. Capture callbacks allocate
nothing and use no RTOS API, queue, logging, or RTOS critical section.

Callbacks mask local interrupts and try a low-level cross-core spinlock once.
Contention drops are counted per core. The next successful lock reserves skipped
sequence numbers before assigning new events, making a lost switch observable
to the viewer. Dictionary exhaustion also reserves skipped sequence numbers.
The viewer must consider CPU state unknown across such gaps until a fresh
switch-in; this is not a lossless scheduler profiler. Labels are copied into
23 bytes, truncated at complete UTF-8 character boundaries. Caller-supplied
marker/queue-name strings must be readable in the caller's execution context.
Built-in block reason strings, records and hot capture code reside in internal
RAM/IRAM. The shared `esp_timer_get_time()` clock reports actual microseconds,
including on both cores; it is not claimed to provide nanosecond accuracy.

## Console protocol version 1

```
@ETR,1,H,session,1000000,cores,capacity
@ETR,1,E,session,sequence,timestamp_us,core,type,object_id,related_id,value,text_hex
@ETR,1,S,session,overwritten,object_drops
```

Session is a nonzero 32-bit ID seeded at boot and advanced on explicit restart.
Value is signed 64-bit. Text is UTF-8 hex, possibly empty. Numeric fields are
decimal. Repeated headers and sequence-zero task/queue definitions allow late
attachment; these definitions have timestamp zero and are not executable events.
Actual event sequence numbers start at one and are globally ordered under the
capture lock. A snapshot can repeat records already delivered live; consumers
should deduplicate by session and nonzero sequence.

| Type | Meaning | Object | Related | Value |
|---|---|---|---|---|
| 1 | Task create/definition | task ID | 0 | priority |
| 2 | Task delete | task ID | 0 | 0 |
| 3, 4 | Switch in/out | task ID | 0 | 0 |
| 5 | Ready | task ID | 0 | 0 |
| 6 | Blocked | task ID | queue ID or 0 | delay ticks, absolute wake tick, or negative reason |
| 7, 8 | Queue send/receive | current task ID or 0 | queue ID | messages queued at the kernel hook |
| 9 | User marker | current task ID or 0 | 0 | caller value |
| 10 | Queue create/definition | queue ID | 0 | queue capacity |
| 11 | Queue delete | queue ID | 0 | 0 |
| 12 | Priority change | task ID | 0 | new priority |

Blocked text distinguishes `delay`, `delay_until`, `queue_send`, `queue_receive`;
negative values -1/-2/-3 mean suspend/send-block/receive-block. Queue ISR hooks
are associated with the current task on that core, not a separate ISR timeline.
The recorder worker's queue/block operations are suppressed to avoid serial
output recursively generating more output; its task switches remain visible.
Failed queue operations, explicit ISR durations, heap allocations and interrupts
are outside this initial capture format.

`overwritten` is cumulative ring evictions plus capture-lock contention losses;
ring evictions can include events already delivered live. `object_drops` counts
events unable to acquire a stable dictionary identity. Neither counter describes
UART driver or host serial transport loss. Live metadata/stats repeat each second.
Serial throughput, especially 115200 baud, can be lower than scheduler event rate.

## Tests

`tests/native` is a standalone CMake/CTest target covering record size, ring
wrap, stable IDs, metadata preservation, UTF-8 truncation, stream feedback
suppression, restarts and dictionary exhaustion. `tests/firmware` is an isolated
dual-core ESP32-S3 ESP-IDF fixture using ESP-OS's bundled FreeRTOS. It creates
native producer/consumer tasks and a queue, forces ring overwrite and dumps
actual records. Its completion sentinel is `ESPOS_TRACE_SMOKE_DONE`; the
`ESPOS_TRACE_SNAPSHOT_BEGIN` marker distinguishes live records from the dump
when testing automatic stream startup. QEMU tests validate emulated behavior;
they do not establish physical-board trace latency or Wi-Fi timing.

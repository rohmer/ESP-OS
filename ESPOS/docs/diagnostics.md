# Diagnostics

`diagnostics` is an optional C++20 ESP-IDF component with the public header
`<espos/Diagnostics.h>`. `begin`, `poll`, `snapshot` and `stop` fit normal startup
service lifecycle. No telemetry is sent anywhere.

Snapshots use native capability-aware heap APIs for free heap, all-time minimum
free heap, largest free block, free/minimum internal RAM and PSRAM. They also
include native reset reason, uptime and the **calling sampling task's** stack
high-water mark in bytes (ESP-IDF's byte units). A zero PSRAM value does not
prove PSRAM is configured: it also represents an unavailable or exhausted heap.
There is no task enumeration allocation or persistent unbounded history.

`Config::sampleIntervalMs` defaults to 1000. `poll` refreshes at that interval
on ESP-IDF; `snapshot` returns the latest captured values. Native reset-reason
codes retain the `esp_reset_reason_t` meaning. The sampled task may differ
between initial `begin` and a service worker's later `poll` calls.

The default watchdog policy is `Observe`, which makes no watchdog changes.
`WatchdogPolicy::User` subscribes a named `espos_services` user to an **already
configured** native task watchdog. Call `feedWatchdog` only after genuine
application progress; sampling never feeds the watchdog. This user policy works
when startup and polling use different tasks. `SubscribeCurrentTask` is
available for a single-task caller and rejects feeding from a different task.
An existing task subscription is preserved and never removed by this service.
Stop only removes a subscription it created. An unsubscribe failure retains the
running service so callers can retry; concurrent lifecycle calls should be
serialized. The component never initializes, reconfigures or deinitializes a
global watchdog and does not remove other SDK subscribers. Configure timeout,
panic and idle-task behavior with ESP-IDF configuration independently.

With `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH` and a valid coredump data partition,
`coreDumpSize` verifies the native dump checksum and reports its byte size.
`readCoreDump(offset,buffer,length)` copies at most **1024 bytes** per call and
rejects ranges outside the valid dump/partition. It uses native partition reads
and works without copying the entire dump into RAM. `eraseCoreDump` is a
separate explicit caller action; startup, reads and polling do not erase a dump.
Disabled core-dump builds return `Unsupported`. Crash dumps may contain secrets:
authenticated application routes must decide whether to expose them and should
avoid logging their contents. This component does not create an HTTP endpoint.

All service state is bounded static storage; SDK watchdog user handles use their
native release function. Injectable backend callbacks make policies and bounds
deterministically testable without pretending host heap data describes a board.
See `examples/diagnostics/Sample.cpp` and build the native tests:

```sh
cmake -S tests/diagnostics -B build/diagnostics
cmake --build build/diagnostics
ctest --test-dir build/diagnostics --output-on-failure
```

Tests check sample mapping, observation without watchdog mutation, explicit
feeding, retained failed stop, crash-data bounds and explicit erase. The real
SDK compile/link fixture is shared at `tests/ota_manager/firmware`; there is no
claim of on-device watchdog or panic execution.

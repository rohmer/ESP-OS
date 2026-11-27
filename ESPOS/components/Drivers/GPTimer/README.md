# General Purpose Timer

`espos::drivers::GpTimerDriver` owns one native ESP-IDF GPTimer handle. It
supports a selectable clock/resolution and count direction, raw or captured
counter reads, one-shot and auto-reloading alarms, ISR callbacks, and explicit
enable/start/stop/disable/close operations. SDK errors are returned as
`esp_err_t`; the wrapper does not allocate C++ heap memory or create a task.
SDK-owned storage is released with the SDK timer deletion function.

```cpp
#include "GPTimer/GpTimerDriver/GpTimerDriver.h"

espos::drivers::GpTimerDriver timer; // Keep alive until close succeeds.
ESP_ERROR_CHECK(timer.open());     // 1 MHz, count up, default clock.
ESP_ERROR_CHECK(timer.set_raw_count(0));
ESP_ERROR_CHECK(timer.set_alarm({1'000'000, 0, true})); // Periodic, one second.
// Register an ISR callback here, before enable, if notification is required.
ESP_ERROR_CHECK(timer.enable());
ESP_ERROR_CHECK(timer.start());
// ...
ESP_ERROR_CHECK(timer.close()); // stop -> disable -> delete
```

The runnable [GPTimer example](../../../examples/gptimer/README.md) registers
an ISR callback that wakes its owning task. It prints ten one-second ticks and
closes before the receiving task exits. The application explicitly starts its
timer; including the driver does not reserve or start hardware at boot.

## Operations and state

| Operation | Required state | Result on success |
| --- | --- | --- |
| `open(config)` | Closed | Initialized |
| `register_alarm_callback(callback, context)` | Initialized | Initialized |
| `enable()` | Initialized | Enabled, counter stopped |
| `start()` | Enabled | Running |
| `stop()` | Running | Enabled |
| `disable()` | Enabled | Initialized |
| `close()` | Any open state | Closed |

`close()` on an already closed supported timer returns `ESP_OK`. Duplicate
enable/start/stop/disable calls return `ESP_ERR_INVALID_STATE`. Count reads and
writes, resolution queries, and alarm configuration require an open timer that
does not need recovery. The actual frequency from `get_resolution()` can
differ from the requested frequency for a calibrated clock source. Counts are
hardware ticks and naturally wrap at the chip's hardware counter width.
`get_raw_count()` triggers a software capture of the live counter;
`get_captured_count()` reads the previous capture without taking a new one.

An alarm with `auto_reload=false` fires once; the counter keeps counting. Call
`set_alarm` again to rearm it, or `clear_alarm` to disable alarm generation.
With `auto_reload=true`, the interval is the distance between `alarm_count` and
`reload_count`. They must differ. Set the initial raw count to the desired
reload value before starting, and choose the threshold consistently with the
counting direction; passing a threshold the counter has already crossed can
cause an immediate alarm. No software millisecond rounding is applied.

## Callbacks, concurrency and lifetime

All wrapper calls require task context and external serialization: use one
owning task or an application mutex. The class is neither copyable nor movable.
The native SDK callback and caller's context are registered directly; there is
no wrapper callback allocation or `std::function`. Callback registration must
precede `enable`. To replace or unregister a callback, first stop and disable
the timer; `register_alarm_callback(nullptr)` unregisters it.

Callbacks run in an ISR. Do bounded work, use only ISR-safe FreeRTOS/SDK APIs,
and return whether a higher-priority task was woken. Notify a task for logging,
allocation, blocking I/O or lifecycle changes. The borrowed native handle may
be used for the SDK's ISR-safe counter or alarm APIs, but must not be used to
enable, disable, start, stop or delete the timer behind the wrapper's back.
The SDK owns the event structure passed to the callback; copy needed values
instead of retaining its pointer.

When `CONFIG_GPTIMER_ISR_CACHE_SAFE` is enabled, follow ESP-IDF's internal-RAM
requirements for the callback, everything it calls and its context. The wrapper
does not make an arbitrary callback, PSRAM context, or Flash function safe for
cache-disabled execution. SDK control calls from a callback also need their
corresponding IRAM configuration. Wrapper methods themselves are task APIs.

The callback context must outlive a **successful explicit `close()`**. Keep the
receiving task alive until then. The SDK disable/delete path releases the
interrupt; the wrapper does not add a callback thread or join operation.

## Failure recovery and unsupported targets

ESP-IDF can change its internal timer state before a later enable/disable step
fails. A failed lifecycle call therefore sets `State::RecoveryRequired` rather
than reporting a misleading running/stopped state. The handle remains owned;
`is_open()` stays true, and `needs_recovery()` tells the caller to retry
`close()`. Other operational methods reject this state. The enabled/running
booleans describe confirmed states only; a false value during recovery is not
proof that the hardware is stopped.

Recovery attempts stop, disable, then delete. During that recovery only,
`ESP_ERR_INVALID_STATE` from stop/disable is allowed because an earlier call
may already have completed its state transition. A delete error is always
returned and never treated as a successful close. Normal teardown stops at
the first failed operation and retains the handle. SDK cleanup errors can
require application intervention; do not end the callback context lifetime
while cleanup remains unresolved.

The destructor attempts `close()` and aborts if a live SDK handle remains after
an error. Returning would permit the timer interrupt to use an expired callback
context after its application scope ends. Use explicit `close()` and handle its
result before destroying the object or callback context; recoverable shutdown
errors can be retried while both remain alive. Unsupported targets have no live
handle and can be destroyed normally.

`supported()` uses `SOC_GPTIMER_SUPPORTED`. On a target without GPTimer,
operational methods return `ESP_ERR_NOT_SUPPORTED`; no SDK timer operation is
linked or attempted. Clock and sleep capabilities are validated by ESP-IDF;
an unavailable timer/clock/resource is reported through its native error code.

## Tests and upstream contract

[Native contract tests](../tests/gptimer/README.md) exercise lifecycle order,
counts/alarms/callback forwarding, validation and resource exhaustion,
partial-state SDK failures, retryable cleanup, destructor failure checks and
the unsupported build. They simulate the SDK and do not verify physical timer
accuracy or interrupt timing.

The API and state machine follow the
[ESP-IDF GPTimer guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gptimer.html)
and the installed ESP-IDF 6.1 public `driver/gptimer.h` contract. Firmware links
`esp_driver_gptimer`; no deprecated timer-group API is used.

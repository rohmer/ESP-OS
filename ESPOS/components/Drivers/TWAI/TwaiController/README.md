# TWAI controller

`espos::drivers::TwaiController` owns an ESP-IDF 6.1 on-chip TWAI node and exposes
classical CAN with 11-bit or 29-bit identifiers, data/RTR frames up to eight
bytes, filters, bus-off recovery and task-side receive. The existing abstract
`TWAI/TwaiDriver/TwaiDriver.h` remains a borrowed-handle facade for existing
drivers; its frame and payload lifetime contract is unchanged.

Include `TWAI/TwaiController/TwaiController.h` and add `Drivers` to your ESP-IDF
component dependencies. No application background task starts automatically.
Keep the controller in static/internal RAM: it contains a fixed receive queue
and a stable transmit slot accessed by the SDK ISR. `open()` rejects placement
in PSRAM. The class has no owned dynamic allocations; SDK-created resources are
released using their SDK delete functions. New code that needs dynamic owning
storage should use Grasp with internal placement for this object.

```cpp
#include "TWAI/TwaiController/TwaiController.h"

static espos::drivers::TwaiController can;

void configure_can()
{
    espos::drivers::TwaiController::Config config;
    config.tx_gpio = 4; // Choose free pins for your board/transceiver.
    config.rx_gpio = 5;
    config.bitrate = 500000;
    ESP_ERROR_CHECK(can.open(config)); // Creates a disabled node.

    twai_mask_filter_config_t filter{};
    filter.id = 0x123;
    filter.mask = 0x7ff;
    filter.no_fd = true;
    ESP_ERROR_CHECK(can.configure_mask_filter(0, filter));
    ESP_ERROR_CHECK(can.enable());
}
```

ESP32 GPIOs connect to an **external CAN transceiver**, not directly to CAN-H
and CAN-L. Match bitrate, transceiver voltage and bus termination to the real
network. Normal transmissions need an acknowledging peer. `self_test` disables
the ACK requirement; `loopback` allows reception of the node's own frames.
These settings are explicit and disabled by default. Listen-only mode cannot
transmit and cannot be combined with the self-test/loopback options here.

## Frames and bounded storage

`transmit(message, timeout_ms)` copies the message into the controller's internal
slot. The caller can immediately change or release its original `Message`.
The SDK retains the wrapper's frame and payload pointers until completion, so a
subsequent transmission first waits for the previous one to retire. A timeout
preserves the previous frame unchanged. There is one wrapper TX slot; SDK queue
depth is one. This intentionally bounds memory rather than promising a large
asynchronous send backlog. A timeout is applied to each underlying SDK wait.

`wait_tx_done()` reports that the SDK retired pending work. It does **not** prove
the frame was acknowledged successfully: inspect `statistics().tx_failed`
before/after the transfer for failed completion and `get_info()` for error
counters and state. `disable()` can pause an unfinished SDK transaction;
reenabling may resume it, so the slot is retained until retirement or deletion.

`receive(message, timeout_ms)` copies the oldest frame from a static FIFO of
1–16 entries (`Config::rx_queue_depth`, default 16). An empty queue returns
`ESP_ERR_TIMEOUT` and leaves the output unchanged. A full queue drops the newest
frame and increments `statistics().rx_dropped`. Invalid/FD frames or receive
errors increment `rx_errors`. RTR messages retain their requested DLC in
`length` and return zeroed payload bytes. Optional timestamps use the SDK's
configured timebase, not an assumed microsecond conversion.

Timeouts are milliseconds: zero polls, positive values wait, `-1` waits forever,
and smaller values are invalid. Receive waits round positive sub-tick values up
and use bounded 64-bit conversion to FreeRTOS ticks.

## Lifecycle, concurrency and errors

- `open()` allocates the SDK node, static FIFO and internal event callbacks.
  `enable()` connects it to the bus; `disable()` stops it. Repeated or premature
  start/stop calls return `ESP_ERR_INVALID_STATE`.
- Configure mask/range filters while disabled. Hardware-specific unsupported
  filter features propagate `ESP_ERR_NOT_SUPPORTED` from ESP-IDF.
- `recover()` starts asynchronous recovery after bus-off while logically
  enabled. Poll `get_info().state`; do not treat the return as recovery complete.
- Serialize task-side control/TX operations and coordinate object lifetime.
  `receive()` uses the FreeRTOS queue; ISR reception and statistics access are
  synchronized internally. Stop receiving tasks before closing and never delete
  a controller while a task is blocked in its receive method.
- `close()` disables and deletes the SDK node before releasing queue storage.
  It retains ownership on failure so the application can check the result and
  retry. If callback registration and rollback both fail, only cleanup should
  be attempted until `close()` succeeds. An already faulted bus-off node is
  passed to SDK deletion, which tears down its interrupt safely.
- Call `close()` explicitly when shutdown errors must be handled. The destructor
  aborts if a live SDK handle cannot be released: returning would leave SDK
  callbacks or TX pointers accessing an object whose lifetime has ended.
- `native_handle()` is borrowed for SDK inspection. Do not delete it, replace
  callbacks, enqueue extra transmissions or change its enable state behind the
  wrapper; those operations would break ownership and TX slot tracking.

Callback trampolines reside in IRAM. The controller, queue and payload are
required to stay in internal RAM for cache-disabled operation. Configure SDK
cache/IRAM settings consistently with the FreeRTOS ISR APIs your build uses.
No application callbacks run here; reception is delivered through the FIFO.

Targets without TWAI, or builds with `configSUPPORT_STATIC_ALLOCATION=0`, return
`ESP_ERR_NOT_SUPPORTED` without creating SDK resources. This first API exposes
classical CAN only, including on chips that also implement CAN FD. It does not
enable FD, scheduled TX or data-phase bit-rate switching.

## Validation

[Host contracts](../../tests/twai/README.md) cover lifecycle rollback, retryable
shutdown, retained asynchronous TX pointers, FIFO order and overflow, ISR-to-task
handoff, timeouts, recovery/filter forwarding, unsupported profiles and the
existing borrowed facade. Hardware wiring and actual bus traffic still require
a board/transceiver test. The SDK compile matrix is recorded by the aggregate
driver validation.

Primary API reference:
[ESP-IDF 6.1 TWAI guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/peripherals/twai.html).

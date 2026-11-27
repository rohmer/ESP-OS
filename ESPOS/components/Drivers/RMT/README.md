# Native RMT transmitter and receiver

`RMT/RmtDriver/RmtDriver.h` provides `espos::drivers::RmtTxDriver` and
`RmtRxDriver` using the ESP-IDF 6.1 `esp_driver_rmt` component. They are C++20
application APIs. Including a header does not reserve a GPIO, start hardware, or
create a boot service. No Project Creator, YAML, or GUI settings are involved.

Each object has a fixed 256-symbol buffer (1 KiB). The wrapper allocates no C++
heap memory. Channel and encoder storage is allocated and released by ESP-IDF;
RX completion uses a statically allocated FreeRTOS binary semaphore. RX needs
`configSUPPORT_STATIC_ALLOCATION`; TX does not. `supported()` reports these build
capabilities. On targets without RMT, hardware methods return
`ESP_ERR_NOT_SUPPORTED`, and `close()` remains safe and idempotent.

## Basic transmission

```cpp
#include "RMT/RmtDriver/RmtDriver.h"

// Static internal RAM storage: the SDK reads this object's buffer from an ISR.
static espos::drivers::RmtTxDriver transmitter;

void send_pulse(int board_output_gpio)
{
    espos::drivers::RmtTxDriver::Config settings;
    settings.gpio = board_output_gpio;
    settings.resolution_hz = 1'000'000; // 1 tick = 1 microsecond
    ESP_ERROR_CHECK(transmitter.open(settings));
    ESP_ERROR_CHECK(transmitter.enable());

    rmt_symbol_word_t pulse{};
    pulse.level0 = 1;
    pulse.duration0 = 100;
    pulse.level1 = 0;
    pulse.duration1 = 100;
    ESP_ERROR_CHECK(transmitter.transmit(&pulse, 1));
    // pulse may now be changed or go out of scope: transmit copied it.
    ESP_ERROR_CHECK(transmitter.wait_done(100));
    ESP_ERROR_CHECK(transmitter.close());
}
```

`transmit(symbols, count, end_level)` accepts 1..256 native symbols. Durations are
15-bit tick counts, levels are bits, and zero duration has native RMT stop-marker
semantics. It sends once using a copy encoder; ESP-IDF appends the end marker.
Infinite/hardware loops and protocol encoders are deliberately outside this
bounded interface. The native transaction queue depth is exactly one.

The return from `transmit()` means queued, not electrically transmitted. Call
`wait_done(timeout_ms)` to retire a transfer. Use `-1` to wait indefinitely or
`0` to poll. Timeout retains the owned payload and `pending()` remains true;
another `transmit()` returns `ESP_ERR_INVALID_STATE` without overwriting it.
`disable()` aborts the current waveform but preserves any queued descriptor's
data. After enabling again, retire it with `wait_done()` before reusing storage,
or use `close()` to discard the channel entirely. Aborted transmission is not a
successful delivery indication.

## One-shot reception

```cpp
static espos::drivers::RmtRxDriver receiver;
static rmt_symbol_word_t received[espos::drivers::RmtRxDriver::max_symbols];

void capture(int board_input_gpio)
{
    espos::drivers::RmtRxDriver::Config settings;
    settings.gpio = board_input_gpio;
    ESP_ERROR_CHECK(receiver.open(settings));
    ESP_ERROR_CHECK(receiver.enable());
    // Ignore pulses shorter than 100 ns. Finish after a 5 ms idle level.
    ESP_ERROR_CHECK(receiver.start_receive(100, 5'000'000));
    std::size_t count = 0;
    const auto result = receiver.receive(received, 256, count, 1000);
    if (result == ESP_OK) {
        // Decode received[0..count). A new capture may now be armed.
    }
    // Also cancels a timed-out capture and quiesces its callback.
    ESP_ERROR_CHECK(receiver.close());
}
```

`start_receive(min_ns, max_ns)` is nonblocking; min must be less than max and max
must be nonzero. ESP-IDF additionally validates timing against the selected
resolution and chip's filter/idle register widths. A native setup failure puts
the wrapper in `RecoveryRequired`; call `close()` before reopening.

The SDK writes into the fixed internal buffer. Its final ISR callback publishes
only completion metadata and signals the semaphore; `receive()` copies symbols
in task context. A second capture cannot overwrite pending or unread data.
Timeout leaves output and count unchanged and leaves the capture active.
If output capacity is too small, `ESP_ERR_INVALID_SIZE` sets count to the
required size and keeps the capture available for a larger buffer. Malformed
callback metadata returns `ESP_ERR_INVALID_RESPONSE` without copying or changing
count. Partial reception is disabled; no unbounded streaming or ISR application
callbacks are exposed.

Frames must fit the bounded buffer and native channel memory. ESP-IDF may
truncate excess symbols without an explicit overflow indication. In particular,
original ESP32 lacks RX ping-pong: configure sufficient `memory_symbols` and
keep captures short enough for its hardware memory. A capture filling the buffer
may be truncated; protocols should validate their expected length, terminator,
and checksum. A callback means a capture ended, not that a protocol frame is valid.

`disable()` requires no pending/unread capture. To cancel one, call `close()`;
it disables and deletes the native channel before releasing callback context
or semaphore. Stop any task waiting in `receive()` first. Reopen to capture again.

## Configuration and ownership

Both classes accept `RmtChannelConfig`: GPIO, resolution, native source clock,
memory symbols, interrupt priority, invert, and optional DMA. Zero memory symbols
chooses `SOC_RMT_MEM_WORDS_PER_CHANNEL`, rather than a fixed chip-specific value.
An explicit value must be even and at least that minimum. Larger reservations
consume neighboring channels; allocation exhaustion and clock/prescaler conflicts
are returned by ESP-IDF. Channels sharing an RMT group must use compatible source
clocks. Pin suitability, board wiring, exclusive output use, and channel planning
remain the application's responsibility; do not use another GPIO/peripheral
driver on an active RMT pin.

`configure_carrier(&native_config)` is available before enabling, and `nullptr`
disables modulation/demodulation. Carrier availability and timing are chip-specific
and validated by ESP-IDF. `with_dma` returns `ESP_ERR_NOT_SUPPORTED` when the chip
has no RMT DMA. RX additionally verifies that its complete buffer is DMA capable;
it uses 128-byte alignment and complete cache lines. TX's encoder reads the member
buffer and writes to an SDK-managed DMA buffer.

Objects must reside entirely in internal RAM and remain at a stable address;
`open()` rejects PSRAM objects. Copy and move operations are deleted. Static
objects are the simplest choice. If dynamic ownership is needed, use Grasp with
explicit internal placement and preserve the class's alignment; do not replace
the SDK's handle allocation/deallocation functions. The RX trampoline is in IRAM
and accesses internal storage. To operate while flash cache is disabled, also
enable ESP-IDF's RMT ISR cache-safe options and, when using DMA, its required
GDMA ISR/control IRAM options. Internal buffers alone do not make a default
SDK configuration cache-safe. None of these methods is an ISR API. Serialize
all task-side operations, including inspection, with your own mutex if shared.

## Errors and teardown

States are `Closed`, `Initialized`, `Enabled`, `RecoveryRequired`, and `Faulted`.
`close()` is idempotent after success. An enable/disable failure can occur after
native state changes; further operation is blocked and `close()` may be retried
to recover. Handles/buffers remain owned until successful teardown.

There is one fatal native teardown limitation: ESP-IDF 6.1 channel deletion can
fail after freeing the channel (source-clock release), or after releasing only
some internal resources. Retrying that opaque handle could cause use-after-free
or double release. Even `ESP_ERR_INVALID_STATE` can originate from deleting a
held PM lock after the interrupt handle has already been freed. All deletion
failures therefore enter `Faulted`, save the error, and never call the SDK with
that handle again. Encoder deletion
failure has the same policy. Further `close()` calls return the saved error;
the application must stop/reset rather than reuse the instance. The destructor
aborts if close fails, preventing an ISR from silently retaining dead member
storage. Use explicit `close()` and inspect errors while application state is
still alive. Tests deliberately model failures after native resource release.

DMA teardown relies on ESP-IDF's GDMA driver to quiesce its interrupt. ESP-IDF
6.1's GDMA deletion does not propagate an internal interrupt-free error, so the
wrapper cannot detect or recover that SDK-internal failure.

See [the loopback example](../../../examples/rmt/README.md) and
[native tests](../tests/rmt/README.md). SDK behavior reference:
[Espressif RMT guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/rmt.html).
Implementation and signatures were checked against the installed ESP-IDF 6.1
headers and `esp_driver_rmt/src/rmt_tx.c` / `rmt_rx.c`.

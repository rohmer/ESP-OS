# Native pulse counter

`espos::drivers::PcntDriver` owns one modern ESP-IDF PCNT unit and its channels.
Use it for pulse totals, frequency measured over an application-defined time
window, and quadrature encoder position. Include
`PCNT/PcntDriver/PcntDriver.h` and add `Drivers` to your component's `REQUIRES`.
The public component uses C++20 and the ESP-IDF 6.1 `esp_driver_pcnt` API.

The driver is code only. It creates no boot instance, changes no pins until
called, and has no Project Creator checkbox, GUI settings or YAML configuration.

## Count rising edges

```cpp
#include "PCNT/PcntDriver/PcntDriver.h"
#include "esp_err.h"

using espos::drivers::PcntDriver;
static PcntDriver pulses;

void begin_counting(int input_gpio) {
    PcntDriver::Config config;
    config.low_limit = -10000;
    config.high_limit = 10000;
    config.accumulate_count = true;
    ESP_ERROR_CHECK(pulses.open(config));
    PcntDriver::ChannelConfig input;
    input.edge_gpio = input_gpio;
    // Defaults: rising = increase, falling = hold; unused level input = keep.
    PcntDriver::ChannelId channel = PcntDriver::invalid_channel;
    ESP_ERROR_CHECK(pulses.add_channel(input, channel));
    ESP_ERROR_CHECK(pulses.set_glitch_filter(1000)); // Ignore pulses under 1 us.
    ESP_ERROR_CHECK(pulses.clear_count());
    ESP_ERROR_CHECK(pulses.enable());
    ESP_ERROR_CHECK(pulses.start());
}

int read_count() {
    int count = 0;
    ESP_ERROR_CHECK(pulses.get_count(count));
    return count;
}

void finish_counting() {
    ESP_ERROR_CHECK(pulses.close());
}
```

Choose a free, input-capable GPIO for your exact board, with a compatible
voltage and a defined idle level. Flash, PSRAM, USB, strapping and board-reserved
pins may be unavailable even when the processor accepts their GPIO number.
The SDK validates processor pin numbers and counter/filter ranges. PCNT input
pins can legitimately be shared; this wrapper does not reserve them against
other input users. The application must coordinate any pin direction, output,
pull resistor or routing changes with all users. PCNT does not set pull-ups or
pull-downs. Configure them separately or use external resistors. Removing a
channel does not promise restoration of an earlier GPIO configuration.

## Channels and quadrature

`add_channel(config, id)` returns a bounded slot index after both edge and
level actions succeed. `edge_gpio` and `level_gpio` accept `-1` for a virtual
constant input; `virtual_edge_high`/`virtual_level_high` choose that level.
`invert_edge` and `invert_level` apply GPIO matrix inversion. Edge actions
are `HOLD`, `INCREASE` and `DECREASE`; level actions are `KEEP`, `INVERSE`
and `HOLD`, using the corresponding `PCNT_CHANNEL_*_ACTION_*` SDK enums.

For four counts per quadrature cycle, use two channels on the same unit:

```cpp
PcntDriver::ChannelConfig a;
a.edge_gpio = gpio_a;
a.level_gpio = gpio_b;
a.rising_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE;
a.falling_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE;
a.high_action = PCNT_CHANNEL_LEVEL_ACTION_KEEP;
a.low_action = PCNT_CHANNEL_LEVEL_ACTION_INVERSE;
PcntDriver::ChannelId a_id, b_id;
ESP_ERROR_CHECK(pulses.add_channel(a, a_id));
auto b = a;
b.edge_gpio = gpio_b;
b.level_gpio = gpio_a;
b.rising_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE;
b.falling_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE;
ESP_ERROR_CHECK(pulses.add_channel(b, b_id));
```

A leading B gives positive counts with these actions; reverse the wiring or
actions for the opposite convention. The wrapper has four bookkeeping slots;
most current chips provide two channels per unit, so hardware exhaustion can
occur before that software bound. `ESP_ERR_NOT_FOUND` reports exhaustion.
`remove_channel(id)` requires a disabled unit. Removed IDs are invalid and can
be reused; do not keep an ID past removal. Failed additions leave the output
ID unchanged. If rollback fails, the partially created resource remains owned
and `needs_recovery()` becomes true.

## Count limits, watchpoints and filtering

The hardware clears its counter at the high/low limit. With
`accumulate_count=false`, the returned count reflects that bounded hardware
counter. With `true`, ESP-IDF maintains an interrupt-driven signed accumulator;
`open()` automatically installs both limit watchpoints and clears the counter
to latch them. These two points are reserved until close and cannot be removed
individually. Avoid very small limits and pulse rates that can cause multiple
overflows while interrupts are blocked: software cannot recover lost events.
The returned SDK `int` is finite; clear or process the count before it overflows.

`add_watch_point(value)` and `remove_watch_point(value)` require an initialized,
disabled unit. Values must fit the configured limits. Duplicate values return
`ESP_ERR_INVALID_STATE`, an unowned value to remove returns
`ESP_ERR_INVALID_ARG`, and hardware or fixed bookkeeping exhaustion returns
`ESP_ERR_NOT_FOUND`. There are eight bookkeeping slots; the SDK can support
fewer hardware points, including separate limitations for ordinary thresholds.
Call `clear_count()` after adding watchpoints to latch them in hardware. The
wrapper deliberately does not reset a count as an implicit side effect of
adding a user watchpoint.

Register an SDK `pcnt_watch_cb_t` with `register_watch_callback(fn, context)`
while initialized, before the first enable attempt. Events report the watched value and zero-cross
mode. Return `true` only when an ISR-safe operation woke a higher priority task.
Passing `nullptr` removes the user callback. On accumulated units the wrapper
uses an IRAM no-op instead of null because SDK null registration would disable
the interrupt used for overflow compensation.

Callback registration, including removal with `nullptr`, is frozen once
`enable()` has been attempted, even after stop/disable. To change the callback
or its context afterward, successfully close and reopen the unit. ESP-IDF's ISR
reads the callback and context separately; this restriction prevents pairing an
old callback with a new context when an ISR is already running on another core.

`set_glitch_filter(ns)` enables a width filter; `0` disables it. The SDK checks
the target clock and hardware width. Too large a width returns
`ESP_ERR_INVALID_ARG`. The wrapper also rejects widths above
`max_filter_ns` (1,000,000 ns / 1 ms) before calling the SDK. That ceiling is
already beyond current chips' filter range and prevents large integer widths
from wrapping ESP-IDF 6.1's 32-bit APB conversion into a falsely valid small
filter. The actual SDK limit is usually much smaller. Configure it before
enable. Short valid input pulses
will also be filtered; choose the width to suit the signal, rather than assuming
the example's 1 us is suitable for every encoder. PCNT units in the same group
must use the same clock and interrupt priority; ESP-IDF rejects conflicts.

## Ownership, context and errors

All wrapper methods and observations are task-context operations and require
external serialization, including lifetime. Use one owning task or an
application mutex. ISR callbacks must not call wrapper methods: they may use
the SDK's documented ISR-safe count functions with the callback's borrowed
unit handle, with application coordination against teardown. Do not call SDK
enable/disable/start/stop/delete or configure channels/watchpoints through
`native_handle()` or `native_channel()`. Those handles are borrowed inspection
and SDK callback interoperability handles; this wrapper owns their lifecycle.

The normal lifecycle is:

`Closed -> open -> Initialized -> enable -> Enabled -> start -> Running`

`stop()` returns to Enabled; `disable()` then returns to Initialized.
Configuration requires Initialized. Count reads/clears are allowed whenever
the unit is open and healthy. `get_count()` leaves its output unchanged on
error. `close()` is idempotent and performs stop, disable, channel deletion,
watchpoint removal and unit deletion in order.

State-changing SDK errors put the wrapper into `RecoveryRequired`; other work
is rejected until `close()` succeeds. Partial setup/teardown retains every
remaining handle rather than losing ownership. You may retry close after a
pre-unit-deletion failure. There is one deliberate exception: ESP-IDF 6.1
`pcnt_del_unit()` drops a shared source-clock reference before freeing the
interrupt. If deletion fails, retrying could drop another owner's reference.
The wrapper retains the unit in `Quarantined` and repeated close calls return
the stored error without calling the SDK again. That state requires a
controlled application restart/fatal-error path. The destructor aborts if any
live unit cannot be safely closed; explicitly close and check its result when
the application needs to react before destruction. It never silently abandons
an interrupt or continues with a destroyed callback context.

The registered callback context must remain alive through a successful close.
Disabling does not by itself join an ISR already running on another core.
Replacing a callback is allowed only before the first enable attempt, when
that unit's callback cannot yet be in flight. In ESP-IDF 6.1 successful
unit deletion frees the interrupt on its allocating core, using blocking IPC
when necessary; that provides the teardown boundary. Callbacks and any tasks
they notify must not wait on the task doing close.

The wrapper uses fixed arrays and no C++ heap. ESP-IDF allocates/releases its
own handles through its native APIs. The wrapper is neither copyable nor
movable. Its ISR does not capture its address. With `CONFIG_PCNT_ISR_IRAM_SAFE`,
put the callback and every function it calls in IRAM and its context/data in
internal RAM; avoid PSRAM, flash constants, logging, blocking calls and ordinary
task-only APIs. ESP-IDF checks callback/context placement at registration.
SDK count functions require `CONFIG_PCNT_CTRL_FUNC_IN_IRAM` for cache-disabled
use; wrapper methods are not IRAM entry points.

On targets without `SOC_PCNT_SUPPORTED`, `supported()` is false; operations
return `ESP_ERR_NOT_SUPPORTED`, outputs are unchanged, and no PCNT SDK symbols
are referenced. `close()` is a successful no-op on an unopened/unsupported unit.

## Examples and tests

The [standalone example](../../../examples/pcnt/README.md) can count rising
edges or decode quadrature, reports count once per second, and sends watchpoint
notifications safely to a task. It needs an external pulse/encoder source.

The [native contract suite](../tests/pcnt/CMakeLists.txt) covers supported and
unsupported builds; configuration validation and argument forwarding; pin
inversion and virtual inputs; resource exhaustion and ownership isolation;
edge and quadrature counting; lifecycle guards; output preservation; filtering;
watchpoint bounds; accumulated overflows after user callback removal;
partial setup rollback; teardown failure/retry; deletion quarantine and fatal
destructor behavior. Fake SDK tests exercise wrapper contracts rather than
electrical timing. They do not validate physical pulses, noise rejection or
maximum event rate on a board.

```sh
cmake -S ESPOS/components/Drivers/tests/pcnt -B build/pcnt -DCMAKE_BUILD_TYPE=Release
cmake --build build/pcnt
ctest --test-dir build/pcnt --output-on-failure
```

Reference: [ESP-IDF 6.1 PCNT guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/pcnt.html).

# PWM using LEDC

`espos::drivers::LedcDriver` uses the native ESP-IDF LEDC peripheral for digital
PWM. Include `LEDC/LedcDriver/LedcDriver.h` and depend on the `Drivers` component.
Configuration is application C++ code only: there are no GUI/YAML settings or
automatic boot initialization. The implementation targets ESP-IDF 6.1/C++20.

```cpp
#include "LEDC/LedcDriver/LedcDriver.h"

espos::drivers::LedcDriver pwm;
espos::drivers::LedcDriver::Config config;
config.pin = GPIO_NUM_5;           // Select a free output pad on YOUR board.
config.speed_mode = LEDC_LOW_SPEED_MODE;
config.timer = LEDC_TIMER_0;
config.channel = LEDC_CHANNEL_0;
config.frequency_hz = 5'000;
config.resolution_bits = 10;
config.initial_duty = 512;        // Approximately 50% of the 1024-count period.
ESP_ERROR_CHECK(pwm.open(config)); // Starts the signal.
ESP_ERROR_CHECK(pwm.set_duty(256));
ESP_ERROR_CHECK(pwm.set_inverted(true));
ESP_ERROR_CHECK(pwm.set_frequency(2'000));
std::uint32_t actual_hz = 0;
ESP_ERROR_CHECK(pwm.get_frequency(actual_hz));
ESP_ERROR_CHECK(pwm.stop(false));
ESP_ERROR_CHECK(pwm.close());
```

`set_duty(duty, hpoint)` uses absolute counter ticks and starts/resumes output.
The default `hpoint` is zero; a nonzero value shifts the pulse's start within
its PWM period. `get_duty()` reads the actual duty for the current PWM cycle,
which may lag an update until the next cycle. Frequency and resolution depend
on one another: the SDK returns a divider error for an impossible combination.
`get_frequency()` reports the actual rounded frequency. A zero frequency and
frequencies outside the SDK's signed arithmetic range are rejected up front.

Resolution is validated against `SOC_LEDC_TIMER_BIT_WIDTH`. Both duty and
`hpoint` are limited to `2^resolution_bits - 1` inclusive. The conservative duty
ceiling avoids the full-duty overflow documented on several ESP32 chips/revisions
when a maximum-resolution timer receives `2^resolution_bits`. Zero means fully
off before inversion. The maximum accepted setting is just under 100% duty;
use a dedicated GPIO instead if the application requires a guaranteed static
high level. `max_duty()` reports the accepted ceiling for an open instance.

`output_invert` configures physical output polarity. `set_inverted()` changes
it for a running channel while preserving its commanded duty and `hpoint`.
It rejects a stopped channel so an inversion change cannot restart an idle
output unexpectedly. `stop(idle_high)` disables PWM but retains ownership;
its idle level is the LEDC signal level **before** output inversion. A later
`set_duty()` resumes PWM. Successful close resets the pad to the SDK GPIO reset
state, not to the last idle level.

## Hardware resources and clocks

Each instance exclusively reserves one timer, one channel and one pin. Two
instances cannot share a timer even when their initial settings match: changing
frequency would otherwise also change another output's frequency. Other
instances can use other timer/channel pairs with independent frequencies. This
simple ownership rule limits concurrent outputs to the number of available
timer/channel pairs, which is smaller than the raw number of LEDC channels on
some chips. Reservations are checked before any native configuration, so an
ownership conflict does not silently overwrite another wrapper's channel or
timer. GPIO and LEDC wrappers share a fixed pin reservation table.

On chips such as ESP32-S3, all timers share one source-clock selection. To
provide a portable rule, all concurrently open wrappers require the same
explicit clock, including on chips that permit more combinations. `LEDC_AUTO_CLK`
is resolved to a fixed supported source: XTAL when available, otherwise APB,
otherwise PLL-divided, otherwise RC_FAST. This intentionally avoids choosing
different clocks for different frequencies via the SDK's automatic guessing.
Applications needing a higher maximum frequency may explicitly select a
supported faster source for **all** wrappers. RC_FAST is accepted only in low
speed mode. Source selection can change after the last wrapper closes.

Classic ESP32 supports high and low speed modes. Other supported chips expose
only the speed modes present in their SDK. Native capability macros validate
timer/channel indexes, resolution and output-capable pads. `supported()` is
false on a target without LEDC, where operational methods return
`ESP_ERR_NOT_SUPPORTED`, `close()` is a successful no-op and no native LEDC
functions are referenced.

These reservations do not discover arbitrary native SDK users. Application code
must exclusively assign the selected pin, timer and channel, and coordinate
the shared clock with any other native LEDC consumer. Do not use `ledc_*`
lifecycle/fade functions directly on wrapper-owned resources. This initial
driver implements immediate PWM control; asynchronous hardware fading and its
global ISR service are deliberately outside this API. Default native light
sleep behavior is used (output does not remain active through light sleep).

## Lifecycle, memory and errors

Instances are noncopyable/nonmovable and use fixed storage. All methods require
task context; serialize calls on an individual object. Distinct objects can be
used by distinct tasks, with reservations protected by a short critical section
that never calls an SDK function. No wrapper-owned heap allocations occur.
The SDK may lazily allocate its LEDC group/control objects; that memory follows
the native driver's allocation/lifetime policy. GPIOs must be electrically
suitable and free of flash, PSRAM, USB, display and other board use.

`open()` configures the timer before the channel. Failed setup attempts close
already-touched resources and returns the original setup error. If rollback
fails, `is_open()` and `needs_recovery()` remain true. A peer cannot acquire
partially cleaned resources. Call `close()` explicitly and retry/report any
error before destroying the instance. Close performs these steps in order:

1. Stop PWM and deconfigure the channel, releasing its GPIO matrix output.
2. Reset the pad.
3. Pause and deconfigure the exclusively owned timer.
4. Release wrapper pin/channel/timer/clock reservations.

Completed teardown stages are retained, so retry does not delete an already
released channel or timer. An initial timer setup can fail before acquiring
any native timer; only in that rollback case is the SDK's already-absent timer
state accepted. Ordinary shutdown failures retain ownership. Mutating SDK
errors put the instance into recovery and require close; validation errors do
not. SDK getters' error sentinel values are translated into `ESP_FAIL`, leaving
the output argument untouched. A closed supported object rejects operations
with `ESP_ERR_INVALID_STATE`; close is idempotent.

The destructor tries close and aborts if it cannot release live resources. This
prevents silent timer/pin ownership leaks. Explicit close is the application's
opportunity to handle or retry SDK failure.

## Example and verification

The standalone [GPIO/LEDC example](../../../examples/gpio_ledc/README.md) uses a
button interrupt to vary PWM. The [native tests](../tests/gpio_ledc/README.md)
exercise resource and clock conflicts, precision limits, control operations,
unsupported builds, every teardown stage and rollback failures. They do not
verify electrical output timing, pulse shape or real-board frequency accuracy.

References: [Espressif LEDC guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/ledc.html)
and the installed ESP-IDF 6.1 `esp_driver_ledc/include/driver/ledc.h`,
`esp_hal_ledc/include/hal/ledc_types.h` and `esp_driver_ledc/src/ledc.c` APIs.

# GPIO driver

`espos::drivers::GpioDriver` owns one digital pad through ESP-IDF's native GPIO
driver. Configure it in C++; nothing is read from YAML and nothing starts at
boot automatically. Include `GPIO/GpioDriver/GpioDriver.h` and add `Drivers`
to your application's component dependencies. ESP-IDF 6.1 and C++20 are used.

## Configure, read and write

```cpp
#include "GPIO/GpioDriver/GpioDriver.h"

espos::drivers::GpioDriver led;
espos::drivers::GpioDriver::Config config;
config.pin = GPIO_NUM_4;                  // Choose a free pad on YOUR board.
config.mode = GPIO_MODE_INPUT_OUTPUT;    // Both drive and read the pad.
config.initial_high = false;
config.drive = GPIO_DRIVE_CAP_2;
ESP_ERROR_CHECK(led.open(config));
ESP_ERROR_CHECK(led.write(true));
bool high = false;
ESP_ERROR_CHECK(led.read(high));
ESP_ERROR_CHECK(led.close());
```

Supported modes are input, output, input/output, open-drain output and
open-drain input/output. `pull_up` and `pull_down` enable the internal pulls;
open-drain buses normally require a suitable external pull-up. Drive capability
uses ESP-IDF's target-specific strengths, not a portable current in milliamps.
The output latch and drive strength are set before enabling an output so its
initial level is established first. `read()` requires input enabled; `write()`
requires output enabled. A pure output is not implicitly converted to an input.

`open()` validates the actual target's GPIO capability masks. Classic ESP32
GPIO34–39 reject output and internal pulls. Do not assume the same restrictions
apply to other chips: for example, GPIO46 is output capable on ESP32-S3. The
application must still avoid pads used by flash, PSRAM, USB, a display, strapping,
or another board function. Electrical voltage/current limits remain those of
the processor and board.

## Interrupts

```cpp
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void IRAM_ATTR on_edge(void* context)
{
    BaseType_t higher_priority_woken = pdFALSE;
    vTaskNotifyGiveFromISR(static_cast<TaskHandle_t>(context),
                          &higher_priority_woken);
    if (higher_priority_woken) portYIELD_FROM_ISR();
}

// In the application's owning task, before registering any pin handler:
ESP_ERROR_CHECK(espos::drivers::GpioDriver::install_isr_service());
espos::drivers::GpioDriver button;
espos::drivers::GpioDriver::Config input;
input.pin = GPIO_NUM_6;
input.mode = GPIO_MODE_INPUT;
input.pull_up = true;
ESP_ERROR_CHECK(button.open(input));
ESP_ERROR_CHECK(button.register_interrupt(GPIO_INTR_NEGEDGE, on_edge,
                                        xTaskGetCurrentTaskHandle()));
// Receive notifications here. A mechanical switch may need debouncing.
ESP_ERROR_CHECK(button.unregister_interrupt());
ESP_ERROR_CHECK(button.close());
```

Install the shared GPIO ISR service once, or let another application component
install it. The static installation method preserves the SDK return value:
`ESP_ERR_INVALID_STATE` means it was already installed; that does not establish
that the existing allocation flags meet your requirements. The wrapper neither
silently reinstalls nor uninstalls this shared service. Do not uninstall it
externally while any wrapper callback is registered. If the application shuts
the service down, do so only after all pin handlers have successfully closed.

The callback runs in ISR context and must return promptly. It may use only
ISR-safe APIs; it cannot allocate, log with normal logging functions, block, or
call the wrapper's task-context methods. With `ESP_INTR_FLAG_IRAM`, the user's
callback and all functions/constants it touches must be cache-safe and its
context must remain in internal RAM. The internal trampoline and per-pin
callback slots are already in internal RAM; no ISR dereferences the wrapper.
The ordinary service does not provide a promise of delivery while flash cache
is disabled. Configure SDK IRAM options deliberately for your application.

Context is borrowed until successful `unregister_interrupt()` or `close()`.
Unregister removes/disables the native handler, clears its static slot, and
waits for a callback already running on the other core to return. A callback
must never wait for the task performing that operation. Explicitly unregister
before replacing a handler; replacement while registered returns
`ESP_ERR_INVALID_STATE`.

## Ownership, concurrency and failures

The wrapper is noncopyable and nonmovable. All calls require task context and
external serialization of the same object. Distinct instances may be used by
different tasks. A fixed reservation table prevents GPIO/LEDC wrapper instances
from owning the same pin. This is not a universal ESP-IDF resource manager: the
caller must ensure no direct SDK call or other peripheral reconfigures a pad
while the wrapper owns it. The borrowed `pin()` value does not transfer
ownership. No wrapper-owned heap allocation is made. The SDK owns any memory
used by its shared interrupt service.

Invalid configuration returns `ESP_ERR_INVALID_ARG`. Closed, wrong-direction,
already-owned and recovery states return `ESP_ERR_INVALID_STATE`. Read output
arguments remain unchanged on wrapper validation errors. SDK errors are
propagated. Failed `open()` attempts roll back by resetting the pad; if rollback
also fails, `is_open()` and `needs_recovery()` remain true and the pin stays
reserved. Call `close()` again to finish recovery. After a close failure, normal
I/O is rejected until recovery succeeds. `close()` is idempotent when closed.

Successful close removes callbacks and resets the pad to ESP-IDF's reset state
(input/output disabled, with SDK-defined pull behavior); it does not preserve
the last driven level. Destruction calls close and aborts if live resources
remain after failure, preventing a silent dangling interrupt context or leaked
pin reservation. Explicit close allows the application to report/retry failures
before reaching that fail-fast path.

## Example and verification

The standalone [GPIO/LEDC example](../../../examples/gpio_ledc/README.md)
demonstrates button interrupts and PWM without GUI or YAML. The
[native contract suite](../tests/gpio_ledc/README.md) injects SDK failures,
checks ownership and initial output order, verifies interrupt lifetime across
two host threads, and tests fail-fast destruction. These tests cannot verify
board wiring, physical voltages, switch debounce or real interrupt latency.

References: [Espressif GPIO guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/gpio.html)
and the installed ESP-IDF 6.1 `esp_driver_gpio/include/driver/gpio.h` and
`esp_driver_gpio/src/gpio.c` APIs used for this implementation.

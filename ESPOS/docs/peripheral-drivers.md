# Native peripheral drivers

ESP-OS provides application-owned ESP-IDF 6.1 controllers in the `Drivers`
component. Include `Peripherals.h`, or include only the individual driver header.
All classes live in `espos::drivers`; the component exposes C++20 publicly.

| Class | Operations | Guide and example |
| --- | --- | --- |
| `AdcDriver` | On-demand raw samples, GPIO/channel configuration, optional or required native calibration and millivolts | [ADC guide](../components/Drivers/ADC/README.md), [example](../examples/adc_dac/README.md) |
| `DacDriver` | Native 8-bit channel output, including an initial output value | [DAC guide](../components/Drivers/DAC/README.md), [example](../examples/adc_dac/README.md) |
| `GpTimerDriver` | Counter access, periodic/one-shot alarms, ISR callbacks, explicit enable/start/stop | [GPTimer guide](../components/Drivers/GPTimer/README.md), [example](../examples/gptimer/README.md) |
| `TwaiController` | Classical CAN transmit/receive, bounded FIFO, filters, bus-off recovery and statistics | [TWAI guide](../components/Drivers/TWAI/TwaiController/README.md), [example](../examples/twai/README.md) |
| `GpioDriver` | Digital input/output, open drain, pulls, drive strength and interrupt callbacks | [GPIO guide](../components/Drivers/GPIO/README.md), [example](../examples/gpio_ledc/README.md) |
| `LedcDriver` | PWM timer/channel ownership, duty, frequency and output inversion | [LEDC guide](../components/Drivers/LEDC/README.md), [example](../examples/gpio_ledc/README.md) |
| `RmtTxDriver`, `RmtRxDriver` | Bounded symbol transmission/capture, timeouts and carrier configuration | [RMT guide](../components/Drivers/RMT/README.md), [example](../examples/rmt/README.md) |
| `PcntDriver` | Pulse counting, edge/level actions, quadrature, filtering and watch points | [PCNT guide](../components/Drivers/PCNT/README.md), [example](../examples/pcnt/README.md) |

The wrapper objects use fixed storage. ESP-IDF owns the underlying hardware
handles and releases them through its native APIs. There are no new C++ heap
allocations or background service tasks. Construct controllers in stable storage
and call `open(Config)` explicitly after SDK startup. Pin selection, bus startup,
sampling and outputs belong to the application. The YAML sensor configuration
continues to configure the existing I2C sensors.

GPIO, LEDC, RMT and PCNT are code-only APIs. They add no Project Creator
controls, YAML keys or automatic boot initialization. Select pins and resources
in your application and check the target's capabilities before using them.

## Use from an ESP-OS application

Full-profile ESP-OS projects already include the `Drivers` component. A component
using these APIs directly can declare `REQUIRES Drivers` in its
`idf_component_register` call. Fresh Project Creator exports contain these
drivers. Regeneration upgrades owned sources and the known pristine older
Drivers CMake file, saves backups and preserves application code. Customized
incompatible driver sources need to be merged before regeneration.

For an ADC reading using an ADC1 GPIO selected for your board:

```cpp
#include <Peripherals.h>
#include "esp_check.h"

esp_err_t sample_adc1(int gpio, int& raw)
{
    espos::drivers::AdcDriver adc;
    ESP_RETURN_ON_ERROR(adc.open(), "adc", "open failed");
    adc_channel_t channel{};
    auto result = adc.configure_gpio(gpio, {}, &channel);
    if (result == ESP_OK) result = adc.read_raw(channel, raw);
    const auto cleanup = adc.close();
    return result == ESP_OK ? cleanup : result;
}
```

Channels must be configured before sampling. Millivolt readings require a
calibration handle; raw reads remain useful when calibration is disabled or
unavailable. A unit cannot simultaneously belong to this oneshot controller and
another ADC controller. Continuous ADC/DAC streaming is outside these APIs.

## Target and lifetime rules

Use `supported()` where provided and check every `esp_err_t`. Native DAC is
available on ESP32 and ESP32-S2; ESP32-S3 and ESP32-P4 do not have that peripheral.
Their DAC wrapper returns `ESP_ERR_NOT_SUPPORTED`. SDK capabilities determine
support on other targets. DAC channel numbering is zero-based and GPIO routing
is fixed by the chip.

Task-side lifecycle operations require external serialization. Keep callback
code and data valid until successful `close()`. GPTimer alarm callbacks execute
in interrupt context: notify a task for work that can block. TWAI's fixed receive
queue, transmit slot and callback state must be in internal RAM; the controller
checks its placement when opening. A `DRAM_ATTR static TwaiController` is suitable
when the application's BSS placement is configurable.

Call `close()` and check its result while the object and callback data still
exist. Failed teardown retains ownership where the SDK permits a retry. RMT and
PCNT deletion failures can invalidate native internals or shared clock state and
quarantine the controller; see their guides. See each guide
for destructor behavior and recovery states. Do not change lifecycle or callback
registration through a borrowed native handle.

TWAI uses classical CAN with up to eight data bytes per frame. An external CAN
transceiver is needed for a physical bus. The original abstract `TwaiDriver`
remains available for code that borrows an externally managed native node.

## Validation

[Native and SDK test instructions](../tests/peripherals/README.md) cover fake
SDK failure paths, target capability stubs, real SDK builds and a GPTimer QEMU
interrupt test. These do not replace physical ADC accuracy, DAC voltage or CAN
bus tests on a wired board.

Primary API references: [ADC oneshot](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/adc/adc_oneshot.html),
[DAC](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/peripherals/dac.html),
[GPTimer](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/gptimer.html),
[TWAI](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/twai.html).
Digital API references: [GPIO](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/gpio.html),
[LEDC](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/ledc.html),
[RMT](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/rmt.html),
[PCNT](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/pcnt.html).

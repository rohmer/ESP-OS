# Native DAC driver

`espos::drivers::DacDriver` owns an ESP-IDF DAC oneshot channel and holds an
eight-bit output voltage until its next write or release. Channel bookkeeping
is fixed storage; the SDK allocates and releases the channel resource. This
wrapper creates no C++ heap allocations.

Include `DAC/DacDriver/DacDriver.h` and depend on `Drivers`. A standalone
supported-target consumer compiling the source directly requires
`esp_driver_dac`. Serialize wrapper calls in task context; copy and move are
disabled. The wrapper does not claim an ISR/IRAM contract.

```cpp
#include "DAC/DacDriver/DacDriver.h"

espos::drivers::DacDriver dac;
espos::drivers::DacDriver::Config config;
config.channel = 0;
config.initial_value = 128;
esp_err_t result = dac.open(config);
if (result == ESP_OK) {
    ESP_ERROR_CHECK(dac.write(255));
    ESP_ERROR_CHECK(dac.close());
} else if (result == ESP_ERR_NOT_SUPPORTED) {
    // Select an external DAC for this target if analog output is required.
}
```

With the pinned ESP-IDF 6.1 target set, native DAC hardware is present on ESP32
and ESP32-S2. **ESP32-S3 and ESP32-P4 do not have this peripheral.** Their driver
remains usable as a capability stub: `supported()` is false, operational methods
return `ESP_ERR_NOT_SUPPORTED`, and `close()` succeeds without doing anything.
No PWM output is substituted for a DAC.

Channels use zero-based SDK numbering and fixed physical pins:

| Target | Channel 0 | Channel 1 |
| --- | --- | --- |
| ESP32 | GPIO25 | GPIO26 |
| ESP32-S2 | GPIO17 | GPIO18 |

The output code is 0..255; voltage depends on the target's analog reference and
supply. There is no arbitrary GPIO routing or exact millivolt promise. `open`
applies `initial_value` before it succeeds. Both the initial value and `write`
accept `int` so -1 or 256 is rejected with `ESP_ERR_INVALID_ARG` instead of
wrapping into an eight-bit value.

Repeated open calls return `ESP_ERR_INVALID_STATE`. `close` is idempotent and
returns the SDK's release error. If initialization or close cannot release an
allocated channel, the driver retains the handle for another `close` attempt
and rejects I/O in that partial state. The destructor attempts cleanup once;
explicit close lets applications handle SDK cleanup errors. `native_handle()`
is borrowed and must not be deleted or externally invalidated.

This first driver supports direct voltage output. Continuous/DMA waveforms and
the hardware cosine generator remain available through separate native SDK
APIs and are not exposed by this wrapper.

See the [ADC/DAC example](../../../examples/adc_dac/README.md),
[host contracts](../tests/adc_dac/README.md) and
[Espressif DAC reference](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/peripherals/dac.html).

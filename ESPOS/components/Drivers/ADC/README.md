# ADC oneshot driver

`espos::drivers::AdcDriver` owns a native ESP-IDF oneshot ADC unit. It supports
raw conversions, GPIO-to-channel resolution and optional calibrated millivolt
readings. It uses fixed channel bookkeeping; the SDK owns and frees its unit
and calibration handles. There are no C++ heap allocations in this wrapper.

Include `ADC/AdcDriver/AdcDriver.h` and depend on the ESP-OS `Drivers` component.
Standalone consumers compiling the source directly require `esp_adc`. Use C++20
for the ESP-OS component. All wrapper calls are task-context operations; serialize
access to each instance, including close. Copy and move are disabled.

```cpp
#include "ADC/AdcDriver/AdcDriver.h"

espos::drivers::AdcDriver adc;
espos::drivers::AdcDriver::Config unit;
unit.unit = ADC_UNIT_1;
ESP_ERROR_CHECK(adc.open(unit));

espos::drivers::AdcDriver::ChannelConfig channel;
channel.attenuation = ADC_ATTEN_DB_12;
channel.calibration = espos::drivers::AdcDriver::Calibration::optional;
adc_channel_t input{};
// Select a valid ADC1 GPIO for the actual target and board.
ESP_ERROR_CHECK(adc.configure_gpio(board_adc_gpio, channel, &input));
int raw = 0;
ESP_ERROR_CHECK(adc.read_raw(input, raw));
if (adc.channel_calibrated(input)) {
    int millivolts = 0;
    ESP_ERROR_CHECK(adc.read_millivolts(input, millivolts));
}
ESP_ERROR_CHECK(adc.close());
```

`configure_channel` accepts SDK channel numbers instead of a GPIO. GPIO mapping
uses `adc_oneshot_io_to_channel`, and rejects a pad on a different unit. Configure
each channel once per successful `open`; close and reopen before changing its
attenuation, width or calibration. Explicit widths are checked against the
target's `SOC_ADC_RTC_MIN_BITWIDTH`/`SOC_ADC_RTC_MAX_BITWIDTH` constants, including
17-bit targets. A width of zero preserves the SDK default. The SDK validates
clock sources, channel availability and conflicts with other ADC users.

Calibration modes:

- `disabled` creates no calibration resources; raw readings remain available.
- `optional` uses the target's curve-fitting or line-fitting scheme, and keeps
  raw readings available if the SDK reports `ESP_ERR_NOT_SUPPORTED` (for example,
  missing eFuse calibration data). Invalid arguments and allocation errors are
  returned, rather than silently treated as calibrated readings.
- `required` returns an error if calibration cannot be created. The channel is
  not marked configured, so a corrected configuration can be retried.

ESP32 line fitting accepts `default_vref_mv` for devices without suitable eFuse
data. Zero delegates reference selection to the SDK; provide a measured reference
when the SDK requires one. The wrapper never invents a millivolt conversion.
`read_millivolts` makes its own ADC conversion and then calls the SDK calibration
routine. On an uncalibrated configured channel it returns `ESP_ERR_NOT_SUPPORTED`.
All read output references, including resolved `channel_out`, remain unchanged
when their operation fails. ADC timeout/Wi-Fi contention errors are returned to
the application for its own retry policy.

`close` is idempotent and deletes calibration handles before releasing the unit.
If SDK cleanup fails, it retains the affected handles for another `close` call
and rejects further I/O. Destruction attempts cleanup once; explicitly close and
check its result when the application needs to handle a release error. Treat
`native_handle()` as borrowed; do not delete, reconfigure or externally invalidate
the resources owned by this object.

This initial driver covers single-ended oneshot sampling. Continuous/DMA, ADC
monitoring and differential/ULP sampling workflows are not wrapped here. A target
without ADC support returns `ESP_ERR_NOT_SUPPORTED` from operational methods.

The [standalone example](../../../examples/adc_dac/README.md) samples a configurable
GPIO. [Host contracts](../tests/adc_dac/README.md) exercise supported calibration
schemes, failure cleanup and the unsupported target path.

SDK references: [oneshot ADC](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/peripherals/adc/adc_oneshot.html)
and [ADC calibration](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/peripherals/adc/adc_calibration.html).

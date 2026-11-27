# ADC/DAC example

This standalone ESP-IDF example compiles the ESP-OS wrappers directly, so it
does not need the full keyboard, network or YAML startup stack. It reads ten ADC
samples and closes its handles. On ESP32/ESP32-S2 it also steps the selected
native DAC channel through codes 0..225. On targets without DAC, including
ESP32-S3 and ESP32-P4, it logs that capability and continues ADC sampling.

From an ESP-IDF 6.1 terminal:

```sh
cd ESPOS/examples/adc_dac
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p YOUR_PORT flash monitor
```

Select the input GPIO under **ESP-OS ADC/DAC example**. The initial defaults are
GPIO34 for ESP32, GPIO16 for ESP32-P4 and GPIO4 for other targets; choose a valid
ADC pad that is unused on your board. The example resolves its unit/channel using
the SDK rather than assuming that GPIO numbers are channel numbers. Native DAC
pins are fixed by the target; see the [DAC guide](../../components/Drivers/DAC/README.md).

Calibration is optional and disabled by default. If enabled, the SDK uses the
available eFuse curve/line-fitting scheme; raw samples remain available when the
scheme reports unsupported. ESP32 devices without suitable eFuse data may need
the **fallback reference in mV** setting. Use a measured reference rather than
assuming a precise supply/reference voltage. Invalid calibration configuration
and allocation failures are returned rather than disguised as valid voltages.

The driver interfaces are also available to ESP-OS applications through the
`Drivers` component. Its instances can live on the stack, as in this example,
or in static application storage; no per-sample wrapper allocation is used.

See [ADC](../../components/Drivers/ADC/README.md) and
[native contracts](../../components/Drivers/tests/adc_dac/README.md).

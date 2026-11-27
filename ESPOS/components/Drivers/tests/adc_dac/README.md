# ADC and DAC contracts

The tests compile the real wrappers against a bounded fake ESP-IDF backend.
They exercise curve-fitting, ESP32 line-fitting, unavailable calibration, and
unsupported peripheral builds (including the absent `SOC_DAC_SUPPORTED` macro
used by ESP32-S3/P4 headers). They do not emulate analog voltages or a board.
An additional wide-ADC build models a 17-bit-only SoC: default/17-bit settings
succeed, while settings outside its capability range are rejected before an SDK
configuration call.

Coverage includes invalid configuration and state, ADC GPIO/unit mismatch,
configure-once behavior, optional versus required calibration, raw and calibrated
read errors, preservation of caller outputs, DAC range rejection, initial-output
rollback, destructor cleanup, retry after SDK release failures, partial-close
state and zero live fake resources after each scenario. The fake rejects an ADC
unit release while its calibration resources are still live.

From a native C++20 compiler environment:

```sh
cmake -S ESPOS/components/Drivers/tests/adc_dac -B build/peripheral-adc-dac-native -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/peripheral-adc-dac-native --parallel 4
ctest --test-dir build/peripheral-adc-dac-native --output-on-failure --output-junit results.xml
```

Observed on 2026-11-26 with MSVC 14.44: **17 ADC/DAC cases passed** within the
**29/29** combined driver suite, with warnings treated as errors. Workspace
evidence is `build/peripheral-config-driver-tests.log` and
`build/peripherals-native/results.xml`. These contracts supplement the
parent driver's actual ESP-IDF compilation checks; electrical behavior requires
hardware validation.

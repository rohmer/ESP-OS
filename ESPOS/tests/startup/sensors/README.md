# Configured sensor startup contracts

These tests generate actual C++ startup code through `espos_config.cpp_source`,
then compile it with production `ConfiguredDrivers.cpp` and
`ConfigurationRuntime.h`. Only sensor hardware and the I2C SDK APIs are faked.

```sh
cmake -S ESPOS/tests/startup/sensors -B build/startup-sensors-native -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-sensors-native --config Release
ctest --test-dir build/startup-sensors-native -C Release --output-on-failure
```

Use a native C++20 compiler and Python 3 with PyYAML. Pass
`-DPython3_EXECUTABLE=/path/to/python` when selecting an interpreter explicitly.

Eight cases cover successful readiness, bus creation failure, device creation
failure, first/second sensor failure, registration failure, concurrent readiness
inspection, and an empty configuration. They verify:

- Status starts at `ESP_ERR_NOT_FINISHED` and stays pending while a sensor's
  `begin()` is still running. Readiness is published only after all selected
  buses and sensors have initialized and registered successfully.
- Generated code stops at the first failure; later sensors do not initialize.
  Device-removal errors do not replace the original startup error.
- Repeated checked calls and the legacy void entry point do not rerun hardware
  initialization. The exact result is cached for that boot.
- Duplicate registration leaves the original registry entry intact and releases
  the rejected sensor. Null/failed bus handles cannot create devices.

The existing registry and successful sensor/bus handles keep their process
lifetime. A partial failed configuration is reported as failed and is not retried
or rolled back automatically. This preserves the legacy ownership contract while
allowing Aspect to block dependent services accurately. These host tests do not
validate physical sensors or bus electrical behavior.

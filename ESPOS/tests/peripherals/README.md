# Peripheral driver tests

## Native contracts

The aggregate project compiles the production wrappers against deterministic SDK
fakes. It needs C++20, CMake, a native compiler and Python for destructor failure
subprocess checks. No SDK installation or device is needed for these tests.

```sh
cmake -S ESPOS/components/Drivers/tests -B build/peripherals-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/peripherals-native --parallel 4
ctest --test-dir build/peripherals-native --output-on-failure --output-junit results.xml
```

On Windows use an x64 Visual Studio developer terminal and a working Python
interpreter. `-DPython3_EXECUTABLE=/path/to/python` explicitly selects it if needed.
The native contracts cover ADC calibration schemes and failure cleanup, DAC
validation/rollback, timer lifecycle/recovery and ISR callback context, TWAI
asynchronous buffer lifetime, RX FIFO/overflow, filters, bus-off recovery and
teardown. Digital suites cover GPIO interrupt ownership/draining, LEDC resource
conflicts and rollback, RMT asynchronous symbol buffers/timeouts/capture, and
PCNT channels, watch points, accumulation and lifecycle failures.
Unsupported capabilities and disabled static queue allocation have
separate builds. Destructor failure tests deliberately abort only their child
processes and require a specific test marker before the failure.

## Actual ESP-IDF component builds

Activate an ESP-IDF 6.1 terminal and run from the workspace root:

```sh
python ESPOS/tests/peripherals/run.py --target esp32s3 --qemu
python ESPOS/tests/peripherals/run.py --target esp32p4
python ESPOS/tests/peripherals/run.py --target esp32
python ESPOS/tests/peripherals/run.py --target esp32c2
```

This builds the real `Drivers` CMake component, including its public SDK
dependencies and the aggregate header. The targets cover supported ADC/GPTimer,
ESP32's native DAC, S3/P4 without DAC and C2 without TWAI, RMT or PCNT. Builds use isolated
`build/peripherals-sdk-TARGET` directories, leaving application projects alone.
Use `--build-dir`, `--jobs` or `--no-build` as appropriate.

The Windows QEMU run uses ESP-OS's bundled emulator. On other hosts, install the
Espressif ESP32-S3 QEMU binary on PATH or use `--qemu-executable`. The test creates
and stops its own emulator and records its UART transcript as `qemu.log` in the
chosen build directory. It checks an actual GPTimer alarm interrupt notifying a
task, counter access, ordered shutdown, invalid TWAI configuration and digital
driver validation before hardware access. SDK heap
integrity is checked at the end. The emulator build omits ADC references because
the SDK's analog startup calibration otherwise waits on unimplemented hardware.
ADC/DAC remain covered by native contracts and complete SDK builds.

GPIO electrical behavior, PWM waveforms, RMT pulse timing, PCNT edge counting,
analog conversions/output and a physical CAN bus are not modeled by this smoke
test. The SDK build defaults to avoiding those accesses. For a correctly wired
real board, `--analog-hardware` compiles the ADC/DAC smoke path; flash it using
the SDK and inspect the UART output. This flag cannot be used with `--qemu`.
The dedicated [ADC/DAC](../../examples/adc_dac/README.md),
[GPTimer](../../examples/gptimer/README.md) and
[TWAI](../../examples/twai/README.md) examples provide normal application usage.
Code-only digital examples are available for
[GPIO/LEDC](../../examples/gpio_ledc/README.md),
[RMT](../../examples/rmt/README.md) and [PCNT](../../examples/pcnt/README.md).

## Project Creator regression

The `ESPOSNativePeripheralGeneration` CTest check in the Project Creator build
exercises fresh exports, ownership-based upgrades, known pristine legacy build
files in LF/CRLF, retained backups, application preservation and rejection of
incompatible custom code before any project mutation. Native test fakes are
excluded from exported application packages.

See [VALIDATION.md](VALIDATION.md) for observed results and their hardware limits.

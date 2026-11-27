# GPIO button and LEDC PWM

This standalone ESP-IDF example starts 1 kHz, 10-bit PWM at 25% duty and uses a
falling-edge button interrupt to advance duty by approximately 25%. It logs the
button level, edge count and duty from task context. Ten receive waits later,
it unregisters/waits for the callback and closes both drivers before the main
task returns. The shared GPIO ISR service remains installed.

**Check your board's schematic and edit `button_pin`/`pwm_pin` in
`main/main.cpp` before running.** The sample defaults to GPIO6 for a switch to
ground with an internal pull-up, and GPIO5 for PWM. Those are illustrative,
not assignments for the CrowPanel or any other specific display board. Observe
the processor's 3.3 V logic requirements; if connecting an external LED use a
suitable series resistor/driver. A mechanical switch produces bounce and may
need application debounce. The example intentionally counts raw edges.

From an exported ESP-IDF 6.1 environment:

```sh
cd ESPOS/examples/gpio_ledc
idf.py set-target esp32s3
idf.py build flash monitor
```

Select your actual chip with `set-target`. No firmware is flashed by the host
contract tests; the command above programs hardware only when you run it.
The standalone CMake links the native wrappers directly so it does not require
Project Creator's generated component source list.

Inside a full ESP-OS application, add `Drivers` to the consuming component's
dependencies, include the same headers, and call the configuration methods
explicitly in your application. No GUI or YAML configuration is added.
See the [GPIO guide](../../components/Drivers/GPIO/README.md),
[LEDC guide](../../components/Drivers/LEDC/README.md) and
[native contract tests](../../components/Drivers/tests/gpio_ledc/README.md).

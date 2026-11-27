# PCNT pulse counter / quadrature example

This standalone ESP-IDF example reads an external signal on GPIO4 for ten
seconds, logging the accumulated pulse count once per second. Rising edges
increment the count; falling edges are ignored. A watchpoint at 100 and each
hardware overflow notify the application task through an ISR-safe notification.
Logging stays in task context. The unit is closed before that task returns.

For quadrature, change `quadrature` in `main/main.cpp` to `true` and connect
the A/B encoder signals to `gpio_a`/`gpio_b`. It uses two channels on one unit
for four counts per cycle, with A leading B positive. Edit the source GPIO
constants for free input-capable pins on the board. Do not use flash/PSRAM,
USB, strapping or board-reserved pins. Use a voltage-compatible source and
external pull resistors if the source does not define an idle level. PCNT does
not enable pulls automatically. The 1 us glitch filter rejects valid pulses
shorter than that too; change or disable it to suit your signal.

There is no GUI or YAML configuration. From an exported ESP-IDF 6.1 shell:

```sh
cd ESPOS/examples/pcnt
idf.py set-target esp32s3
idf.py build flash monitor
```

Choose the actual chip with `set-target`. On chips without PCNT, this example
logs that the peripheral is unavailable and exits. Native fake tests do not
flash a board or verify electrical behavior. This example has not been used
to claim physical pulse rate, filter timing or encoder validation.

For use in an ESP-OS application, add `Drivers` to your component's dependencies
and call the wrapper explicitly from one owning task. See the
[driver guide](../../components/Drivers/PCNT/README.md) for state/error recovery,
callback lifetime, memory placement, count limits and test instructions.

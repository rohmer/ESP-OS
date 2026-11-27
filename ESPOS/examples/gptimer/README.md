# One-second GPTimer notification

This standalone ESP-IDF example creates a one-megahertz counter and an
auto-reloading alarm every 1,000,000 ticks. Its ISR callback notifies the main
task; logging runs in task context. After ten notification waits, the example
stops, disables and deletes the timer before the receiving task returns.

From an exported ESP-IDF 6.1 environment:

```sh
cd ESPOS/examples/gptimer
idf.py set-target esp32s3
idf.py build flash monitor
```

Choose the actual processor in `set-target`. No GPIO or external wiring is
needed for this timer example. Build/flash commands program the selected board
only when you run them; the native tests do not flash hardware.

For use inside an ESP-OS full application, include
`GPTimer/GpTimerDriver/GpTimerDriver.h` from the `Drivers` component, add
`Drivers` to the consuming component's dependencies, and start the timer
explicitly in your application. All wrapper calls must be serialized by one
owning task or an application mutex. Refer to the
[driver guide](../../components/Drivers/GPTimer/README.md) for states, alarm
direction, callback memory/lifetime requirements and error recovery.

# RMT TX/RX loopback

This standalone ESP-IDF example sends four 100 us high/100 us low symbols and
captures them on another GPIO using the code-only ESP-OS RMT wrappers. It chooses
no GPIO by default. Edit `tx_gpio` and `rx_gpio` in `main/main.cpp` for two free,
electrically safe pins on your board. Connect TX to RX with a jumper; never drive
a pin connected to another active output. Both use 1 MHz resolution and no DMA.

From an ESP-IDF 6.1 shell:

```powershell
cd ESPOS/examples/rmt
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

Select your actual board's target and serial port. Native RMT hardware is present
on ESP32, ESP32-S3 and ESP32-P4; ESP32-C2 returns the unsupported path. RX also
requires static FreeRTOS allocation. No peripheral YAML or Project Creator
configuration is needed. The example compiles the wrapper source directly, so it
does not need the rest of ESP-OS or a generated project.

The task arms RX before TX, waits for TX retirement, then copies completed RX
symbols. Captured terminal/idle symbol details vary by target; inspect durations
with an oscilloscope or logic analyzer before relying on hardware timing.
The example closes both channels, including when capture times out. It is not a
hardware certification or a substitute for protocol-level length/checksum checks.

See [the driver guide](../../components/Drivers/RMT/README.md) for DMA, memory
placement, lifecycle, timeout and fatal teardown contracts.

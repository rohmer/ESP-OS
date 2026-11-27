# Native one-bit SDMMC

```sh
cd ESPOS/examples/fat_filesystem/sdmmc
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
```

This example is disabled until you opt in under **FAT SDMMC example** and enter
the board's CLK, CMD and DAT0 GPIOs. All pins default to -1. Review the module's
schematic, voltage, external pull-ups, slot power control and conflicts with
flash/PSRAM/display pins before choosing them. No board pinout is inferred.
On fixed-IOMUX targets, configured pins must match the SDK default route.
Targets without a native SDMMC host log an unsupported message; use SDSPI there.

The example uses the SDK default logical host slot in one-bit mode. Adjust the
host slot/power-control configuration in the source for your board if needed.
ESP32-P4 boards that need an external/regulator power controller must configure
it according to that board's SDK example before calling the mount API.

When deliberately deployed/run, it mounts the existing card filesystem, reads
up to 127 bytes from optional `README.TXT`, reports free space and unmounts. It
does not create files or enable format-on-failure. It is not a hardware
write-protection mode; native filesystem/driver metadata semantics still apply.
The library owns the SDK mount/card handle; do not independently free or deinit
the borrowed `card()` pointer. Close all I/O handles before unmount/destruction.

Builds do not mount a physical card or flash a board. See the
[SDSPI example](../sdspi/README.md) and
[library guide](../../../docs/fat-filesystem.md).

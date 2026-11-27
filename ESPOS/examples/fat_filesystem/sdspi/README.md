# SD cards over an application-owned SPI bus

```sh
cd ESPOS/examples/fat_filesystem/sdspi
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
```

Enable **FAT SDSPI example** only after entering the board's MOSI, MISO, SCLK
and CS GPIOs. Pins default to -1. Review voltage, external pull-ups, power control,
reserved pins and other devices on the bus using the board schematic. The sample
uses the SDK's default SDSPI logical host; change it explicitly if the board
uses a different available SPI peripheral. No physical pinout is guessed.

The application initializes its SPI bus before `mountSdspi`, closes files and
unmounts the card/device before `spi_bus_free`. The library owns the mounted
device/card, **not the SPI bus**. For an existing shared bus, omit this example's
bus initialization/free and coordinate ownership with its actual owner.

When deployed/run, it reads optional `README.TXT` and creates no file. Mount
failure returns an SDK error without automatic formatting. This is not a card
write-protection mode. No build step flashes hardware or accesses an SD card.
See the [SDMMC example](../sdmmc/README.md) and
[library guide](../../../docs/fat-filesystem.md).

# ESP-IDF-native FAT filesystem examples

These standalone C++20 examples use the ESP-OS `fat_filesystem` component and
ESP-IDF's actual FatFs/VFS drivers. After mounting, application I/O uses normal
`fopen`/`fread`/`fwrite` or POSIX APIs. Every file and directory handle must be
closed before `format`, `unmount` or owner destruction.

- [SPI flash](flash/README.md): generated wear-levelled read/write image plus
  an immutable raw read-only image; no format-on-failure fallback.
- [SDMMC](sdmmc/README.md): operator-configured one-bit SD bus pins, no automatic
  card formatting.
- [SDSPI](sdspi/README.md): operator-configured SPI bus pins and explicit bus
  ownership, no automatic card formatting.

Use an ESP-IDF developer shell and configure the correct target before building.
The examples do not run a flasher or touch an SD card during build. SD pin defaults
are deliberately unconfigured. See the [library guide](../../docs/fat-filesystem.md)
for ownership, SDK allocation and format semantics.

# ESP-OS FAT filesystem

ESP-IDF-native C++20 mount ownership over the SDK's FatFs and VFS. Supports
wear-leveled read/write flash, raw read-only flash, SDMMC and SDSPI. Applications
use native stdio/POSIX file APIs and native `esp_err_t` results.

- [API, configuration and lifecycle](../../docs/fat-filesystem.md)
- [Examples](../../examples/fat_filesystem/README.md)
- [Tests](tests/README.md) and [validation](tests/VALIDATION.md)
- [License](LICENSE.md) and [SDK references](SPECIFICATION.json)

Include `<FatFilesystem.h>` and depend on ESP-IDF component `fat_filesystem`.
The SDK component `fatfs` supplies the actual engine and drivers. Production
builds require ESP-IDF; host SDK-contract tests use explicit fakes.

The **Fat filesystem** checkbox adds the component without mounting, formatting,
creating partitions or selecting Grasp automatically. Wrapper metadata uses
fixed storage; SDK allocations retain their native ownership contracts.

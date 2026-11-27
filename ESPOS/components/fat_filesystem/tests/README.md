# FAT filesystem tests

The production component is ESP-IDF-native. Host tests compile the production
mount owner against explicit SDK contract fakes; they do not implement or
simulate a desktop FAT filesystem. Actual FAT/VFS file behavior is checked by
the SDK firmware fixture in its own emulator image.

## Host contract tests

With CMake, Ninja, Python 3 and a C++20 compiler:

```powershell
./ESPOS/components/fat_filesystem/tests/run_native.ps1 -Jobs 3
```

```sh
python3 ESPOS/components/fat_filesystem/tests/run_native.py --sanitizers --build-dir ESPOS/build/fat-filesystem-linux-asan
```

The Windows wrapper initializes Visual Studio C++ tools. Linux sanitizer builds
use ASAN/UBSAN; assertions remain enabled in Release tests. SDK fakes test dispatch,
argument bounds, mount ownership, partial native failure, explicit formatting,
post-format probing, duplicate prevention and targets without an SDMMC peripheral.
Package checks validate native dependencies and local documentation links.

## Actual SDK fixture

With the ESP-IDF environment active, use the included `run_firmware` runner
to build and execute `tests/firmware` in the bundled ESP32-S3 QEMU. The runner
uses a disposable build directory and merges its own flash image. ESP32-P4 is
a build-only target. See [validation](VALIDATION.md) for the exact verified
commands/artifacts and supported target results.

```sh
python ESPOS/components/fat_filesystem/tests/run_firmware.py --target esp32s3 --jobs 3
python ESPOS/components/fat_filesystem/tests/run_firmware.py --target esp32p4 --build-only --jobs 3
```

The fixture mounts an SDK-generated raw read-only FAT image, checks read-only
file behavior, deliberately initializes only its disposable writable partition,
then performs real stdio/POSIX operations and persistent remount cycles. No
physical serial port, SD card or user flash partition is opened by this workflow.

Examples keep formatting disabled. The fixture's explicit format opt-in applies
only to its owned emulator partition. A failed native writable mount may still
initialize wear-leveling metadata; tests do not equate disabled FAT formatting
with zero flash writes.

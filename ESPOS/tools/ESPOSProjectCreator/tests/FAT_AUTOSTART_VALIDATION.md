# Configured FAT startup validation

This is a historical validation record. The alternate build integration noted
below has since been removed. Current builds, uploads and reproduction use
ESP-IDF directly; see [native FAT SDK checks](fat_storage_sdk/README.md).

Validated on Windows and Linux on 2026-11-26 with ESP-IDF 6.1.
Configured internal flash, SDMMC and SDSPI generate a startup component that
mounts with formatting disabled before application `app_main`. Disabled and
library-only configurations keep mounting manual. Application source is preserved.

The generated weak entry wrapper cooperates with tracing's strong wrapper
through a startup hook. Whole-archive retention keeps the hook active even when
application code references no FAT helper. Mount failures log the native error
and continue into the application. No background mount task is introduced.

Checks completed:

- Python: 58 tests, 57 passed and one Windows symlink-creation privilege skip.
  Deterministic link/reparse checks passed.
- Native generated-helper tests: Windows/MSVC 2/2 and Linux/GCC 3/3, including
  ordering, formatting disabled, error continuation/retry, already-mounted
  handling and the strong trace wrapper overriding the FAT fallback.
- Creator focused FAT tests: 2/2. Owned parsers and exact legacy LF/CRLF trace
  sources upgrade with backups. Incompatible customized startup code is rejected
  before mutation; custom application source and library-only behavior survive.
- Native SDK compile: six target/backend cases compile both helper and startup
  sources, totaling 12 objects. Targets are ESP32-S3 and ESP32-P4; backends are
  SDMMC 1-bit, SDMMC 4-bit and SDSPI.
- Native SDK/QEMU: blank storage fails its boot mount without formatting but
  reaches the application. Test-only explicit initialization, stdio, remount and
  reboot persistence pass. Reboot mounts persisted files automatically. A size
  mismatch rejects formatting and leaves storage SHA-256 unchanged.
- Seeded SDK/QEMU: root and nested long filenames are opened at application
  entry without a mount call or previous helper inspection. FAT plus tracing
  links correctly and the mount-success log precedes application entry.
- Inactive SDK configurations: disabled and library-only graphs omit the
  startup component/source and application wrap flag. These two cases configure
  the SDK graph only; they are not additional firmware runtime tests.
- Normal Project Creator GUI: export and regeneration pass. A stdio-only
  custom application and custom CMake file remain unchanged. An old trace
  implementation upgrades with its original backup. The SDK graph contains
  startup and trace, and builds the 512 KiB content image. All 135 protected
  application files plus desktop preferences remain unchanged.
- Real PlatformIO/QEMU: the strong trace wrapper retains FAT startup, the
  filesystem mounts once before application entry, and a stdio-only application
  reads root/nested files without any helper references. The normal 3584-byte
  main stack has minimum free 2560 bytes after startup and 2448 after file I/O.

The full PlatformIO build passed. Its incremental test produced valid firmware
and image artifacts before disk exhaustion interrupted SCons database sync;
QEMU verification subsequently passed using those verified artifacts. No
production source changes were needed for that environment issue. Physical
uploads and physical SD-card I/O were not performed. All test processes stopped.

Evidence is under `ESPOS/build/fat-autostart-sdk/results.json`,
`ESPOS/build/fat-autostart-inactive-sdk/results.json`,
`ESPOS/build/fat-autostart-pio/results.json`,
`ESPOS/build/fat-autostart-ui-qa/results.json`,
`ESPOS/build/fat-storage-creator-core/fat-autostart-results.xml`, and
`ESPOS/build/fat-autostart-generated-{native,linux}/results.xml`.
SDK/QEMU commands are in [fat_storage_sdk/README.md](fat_storage_sdk/README.md).

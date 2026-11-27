# FAT filesystem validation

Recorded on **2026-11-26**. This component uses ESP-IDF's native FatFs/VFS.
See [commands](README.md) and [API contracts](../../../docs/fat-filesystem.md).

## Final host results

| Configuration | Result |
| --- | --- |
| Windows, MSVC 19.51, Release | 3/3 CTests passed |
| Linux, GCC 15.2, ASAN and UBSAN | 3/3 CTests passed; no sanitizer findings |

These are SDK-contract tests with explicit fakes, not host FAT implementation
tests. Both targets compile the actual production `Volume.cpp` with exceptions
disabled and warnings as errors. They vary SDMMC capability to check both the
native-peripheral and unsupported-target paths.

The no-SDMMC suite passes **3,505 checks** and the SDMMC suite **3,561 checks**,
with 256 ownership cycles each. Coverage includes bounded configuration/paths,
backend dispatch, duplicate paths/media, registry release, partial mount failure,
residual native wear-leveling cleanup, destructive format/probe/teardown errors,
read-only policy and native error preservation. Non-FAT/missing partition tests
verify no writable SDK mount call occurs before rejecting the label.

Evidence: `ESPOS/build/fat-filesystem-windows-final.log`,
`ESPOS/build/fat-filesystem-native/results.xml`,
`ESPOS/build/fat-filesystem-linux-final.log` and
`ESPOS/build/fat-filesystem-linux-asan/results.xml`.

## Actual SDK and emulated storage

| ESP-IDF 6.1 configuration | Result |
| --- | --- |
| ESP32-S3, real SDK FatFs/VFS/WL, owned QEMU flash | 301 checks passed; 229,888-byte image |
| ESP32-P4 | Full firmware image compiled and linked; 261,280 bytes |

The S3 fixture uses a freshly merged image with a blank writable FAT partition
and an SDK-generated raw read-only FAT partition. It verifies:

- Default mounting does not perform FAT-format fallback, followed by explicit
  initialization of only the owned writable emulator partition.
- Real stdio/POSIX create/read/write/seek/append/flush/sync, directories, stat,
  rename, enumeration, delete and capacity queries.
- Sixteen unmount/remount cycles with persistent data. Internal free heap stays
  **384,076 bytes before and after** those cycles.
- Explicit mounted-volume format and destructor cleanup.
- A second owned QEMU boot restores saved value 99 from the same flash image.
- Both boots leave the raw read-only 64 KiB partition's SHA-256 unchanged.
- An attempted writable mount of the NVS label with formatting opted in still
  returns `ESP_ERR_NOT_FOUND`; NVS partition hashes remain unchanged on both boots.

This is actual SDK filesystem code, not a mock disk or host-POSIX substitute.
The image contains live wrapper, SDK mount, wear-leveling and FatFs file/format
symbols. Records include production/fixture/object/image hashes and unchanged
SDK FatFs/VFS/disk-driver source hashes.

Evidence: `ESPOS/build/fat-filesystem-esp32s3/validation.json`,
`qemu-fresh.log`, `qemu-reboot.log`,
`ESPOS/build/fat-filesystem-esp32p4/validation.json`, and
`ESPOS/build/fat-filesystem-s3-final.log` / `fat-filesystem-p4-final.log`.
Both owned QEMU children and all build/inspection processes stopped.

## Examples

All three example entry points (flash, SDMMC and SDSPI) compile using actual
S3 and P4 SDK flags; proofs are each target build's
`example-compile/validation.json`. Standalone SDK configuration passes for all
three S3 example projects, including the flash example's native WL/raw FAT
image generators. Evidence is
`ESPOS/build/fat-filesystem-examples-config-proof.json`.

SD examples keep hardware activation disabled and pins unset until the operator
configures the board. No card, pinout or physical SD I/O is inferred from these
compile checks. Application examples keep format-on-failure disabled.

## Project Creator and integration

The rebuilt normal Project Creator passes **12/12 CTests**, including 1,536
saved-settings combinations. YAML/configuration tests pass **34/34**. An actual
UI export selects only **Fat filesystem**, with Grasp and networking unchecked,
and produces 29 source-exact module/guide/example files. Component test workspaces
are excluded; no native SDK FatFs source is copied or shadowed.

The actual exported minimal S3 project configures with 66 SDK dependencies,
including native `fatfs`, VFS, wear leveling, SD drivers and `esp_partition`.
Grasp, lwIP, ESP-TLS and unrelated application libraries are absent from the
build closure. No mount, format or partition creation is triggered by selection.

Evidence: `ESPOS/build/fat-filesystem-creator-tests.log`,
`ESPOS/build/project-creator/fat-filesystem-creator-results.xml`,
`ESPOS/build/fat-filesystem-config-tests.log`, and
`ESPOS/build/fat-filesystem-creator-qa/{export-verification.json,sdk-configure-verification.json,libraries-final.bmp}`.

Existing-project integration verifies 29 files, with previous-byte backups if
needed, and leaves all 135 protected application/settings files unchanged.
The solution contains 54 FAT library/example/test browsing items and parses
successfully. Evidence: `ESPOS/build/fat-filesystem-existing-project-proof.json`.

## Scope

No physical board, SD card or user flash partition was accessed. Physical
SDMMC/SDSPI behavior, hot-plug, power-failure tolerance and PSRAM performance
remain unmeasured. SDK file/driver limitations and allocator contracts remain
native. The wrapper owns fixed metadata/registry storage, not open files; all
native file handles must close before format or teardown. Native teardown errors
can follow partial resource release, so wrapper ownership is consumed even when
the SDK reports an error. No filesystem rollback guarantee is claimed.

# FAT storage configuration validation

This is a historical validation record. The alternate build integration noted
below has since been removed. Current builds, uploads and reproduction use
ESP-IDF directly; see [native FAT SDK checks](fat_storage_sdk/README.md).

Validated on Windows on 2026-11-26 with ESP-IDF 6.1.0, the normal Release
Project Creator executable and test-owned build/flash images. Physical SD card
I/O and physical-device flashing were not performed.

- Creator core: **14/14 CTests passed**. A final **4/4 focused tests** passed
  after review fixes to custom partition preservation and metadata loading.
  Coverage includes all storage choices, GPIO capability validation, partition
  alignment/capacity, native/PlatformIO configuration, inactive-setting
  persistence, backups and build-setting mismatch detection.
- Python configuration: **57 tests**, **56 passed**, **1 skipped** because this
  Windows user cannot create a symbolic link. Deterministic link/reparse guards
  passed. Tests cover active/inactive image manifests, relative/absolute host
  paths, filename restrictions, collisions, quota checks and regeneration.
- Generated SDSPI helper: native C++20 fault tests passed for bus ownership,
  failed initialization/mount/unmount, cleanup retries, reserved GPIOs and
  explicit formatting policy.
- Native SDK compile: generated SDMMC 1-bit, SDMMC 4-bit and SDSPI helpers
  compiled for both ESP32-S3 and ESP32-P4 (**six cases**).
- SDK/QEMU flash: blank media rejects `mount(false)`; explicit initialization,
  stdio writes, remount and reboot persistence pass. A partition-size mismatch
  rejects both formatting flags without changing storage bytes.
- SDK/QEMU seeded image: the native generator built an exact **512 KiB** image;
  the normal SDK flash manifests include it. QEMU read root and nested files
  with `mount(false)`, including a long filename with spaces. The source
  directory also contains spaces. Adding an invalid filename after configure
  stops the next build before replacing the image.
- Desktop: the normal Win32 application exported all three storage choices
  and regenerated the content-image project. UI interaction checks exercised
  backend switching, hidden pin preservation, the host folder browser and
  **Load project FAT settings**. Saved desktop preferences and **135 protected
  application/settings files** remained unchanged.
- Actual UI export to SDK: the generated helper exposes the UI-selected
  `/assets` mount, uses native SDK FatFs, and builds a **524288-byte** content
  image at `0x110000` with the root/nested host payloads present.
- PlatformIO: **nine bridge tests passed** and the real pinned PlatformIO/SCons
  build passed. Its actual `FLASH_EXTRA_IMAGES` list includes the same 512 KiB
  image/offset as the SDK flash manifest. A second ordinary build after editing
  a host file produced a new image containing the new payload and no old
  payload. Missing `construct` was prepared automatically in the SDK's dedicated
  Python environment; dependency failures stop image generation/upload setup.

Reproduce the current native SDK integration checks using the commands in
[fat_storage_sdk/README.md](fat_storage_sdk/README.md). Configuration tests use:

```powershell
python -m unittest discover -s ESPOS/tests/python -p "test*config.py"
python ESPOS/tests/python/run_fat_storage_native.py
python ESPOS/tools/python/generate_fat_storage_targets.py --check --verify-sdk C:/esp/v6.1/esp-idf
```

Use an SDK Python environment with PyYAML, and a C++20 developer shell for the
native fault tests. On Windows, use a short workspace TEMP/TMP directory if the
host filesystem's atomic-replace or path-length limits affect test fixtures.

Local evidence is kept in `ESPOS/build/fat-storage-sdk/results.json`,
`ESPOS/build/fat-config-creator-qa/ui-verification.json`,
`ESPOS/build/fat-config-creator-qa/sdk-export-verification.json` and
`ESPOS/build/fat-storage-generated-native/results.xml`. Creator core outputs
are under `ESPOS/build/fat-storage-creator-core`.
The real PlatformIO proof is `build/fat-config-pio/results.json` at the workspace
root, with its first-build and changed-content build logs alongside it.

Host image provisioning is currently for internal flash and requires matching
4096-byte FAT/WL sectors. SDK 6.1's host generator requires ASCII names inside
the source tree; file bytes and the selected host directory path may be Unicode.
SDMMC/SDSPI cases validate SDK code generation/compilation, not board wiring,
card power or physical-card interoperability.

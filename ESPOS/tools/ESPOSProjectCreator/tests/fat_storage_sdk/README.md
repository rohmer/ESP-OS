This isolated fixture validates the component generated from Project Creator's
top-level `fat_filesystem` YAML configuration against real ESP-IDF headers and
the native FatFs/VFS implementation. It never flashes a physical board.

Run with an installed ESP-IDF 6.1 toolchain:

```powershell
python ESPOS/tools/ESPOSProjectCreator/tests/fat_storage_sdk/run_sdk_validation.py
```

The defaults match this workspace's SDK installation; use `--help` to override
them. Output is confined to `ESPOS/build/fat-autostart-sdk`. The SDMMC (1/4 bit)
and SDSPI matrix compiles both generated mount and startup C++ sources with each existing ESP32-S3/P4 SDK build's
actual compiler flags. Override `--s3-sdk-build` and `--p4-sdk-build` for another
workspace. These are compile checks, not physical SD-card I/O tests.

The flash fixture builds an ESP32-S3 application with an exact 512 KiB FAT
partition. Automatic startup mounting of its fresh, test-owned QEMU flash image
must fail with formatting disabled and still reach application code. Only the
test application explicitly opts into formatting. It writes using stdio,
unmounts, remounts, verifies the file, reboots, and verifies that startup mounts
the persistent files before application entry. A second
QEMU boot uses a deliberately mismatched 256 KiB partition table and verifies
that both `mount(false)` and `mount(true)` reject the size before modifying media.
The runner hashes the entire storage region around that check. It terminates
every QEMU process it starts and writes finite JSON/log evidence under the build
directory. No external volume, user project or hardware is formatted.

The seeded case sets `content_directory`, includes the generated image CMake
hook, and builds the native wear-levelled FAT image. It checks both SDK upload
manifests, exact partition size and merged flash bytes, then boots QEMU and reads
host-packed files at the root and in a subdirectory without any application
mount call. Its first file read also precedes any reference to `volume()`. Both
the source directory path and a nested filename contain spaces; the fixture
selects native FatFs long filename support on the heap. It also adds a filename
containing DEL after configure and verifies that build-time validation fails
before replacing the image.
The temporary invalid file is removed in all outcomes. Use `--mode seeded` to
rerun that case after an initial full run.

The disabled and library-only cases build/boot real SDK applications without a
configured helper. They verify the ELF contains no FAT startup hook/wrapper and
the application still runs; the optional manual library remains available in
library-only mode. Use `--mode unconfigured` to rerun them.
For a faster configure-only check, use `--mode unconfigured-graph`; it verifies
the real SDK component graph and Ninja link plan contain no startup component,
startup source or `--wrap=app_main` in either inactive configuration.

The trace case enables ESP-OS's native trace recorder alongside the seeded FAT
filesystem. It verifies the trace component's strong `__wrap_app_main` wins over
the FAT fallback, links without duplicate entry points, and mounts storage
before application file access. Use `--mode trace` to rerun it.

To validate a complete Project Creator export, run from an activated ESP-IDF
6.1 terminal:

```powershell
python ESPOS/tools/ESPOSProjectCreator/tests/fat_storage_sdk/run_native_export_validation.py
```

That exports a project using the normal Creator executable to the workspace's
`build/fat-config-native` directory, outside the ESPOS source tree. It configures
and builds with the exported native CMake presets, then verifies that the FAT
image appears in both `flasher_args.json` and `flash_args` and contains current
host data. A second ordinary build after editing a source file must repack the
changed contents. Use `--sdk`, `--sdk-python`, `--tools` and `--cmake` for explicit
tool paths. No upload command or serial port is used.

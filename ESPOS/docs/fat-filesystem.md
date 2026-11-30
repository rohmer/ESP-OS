# ESP-IDF-native FAT filesystem

`fat_filesystem` integrates ESP-IDF's native FatFs, VFS, SD-card and wear-leveling
APIs into ESP-OS. Include `<FatFilesystem.h>` and use `espos::fat::Volume` for
mount ownership. File access uses the SDK's standard C/POSIX interfaces directly.
The implementation is an ESP-IDF component and requires C++20.

The SDK remains the filesystem implementation. FAT source, disk drivers and VFS
are resolved from the installed ESP-IDF; this component does not copy or replace
them. ESP-OS currently targets ESP-IDF 6.1.x. See the SDK's
[FAT filesystem reference](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/storage/fatfs.html)
for its native API and configuration contracts.

## Add to ESP-OS

Select **Fat filesystem** in Project Creator, use `--fat-filesystem`, or set:

```yaml
libraries:
  fat_filesystem: true
```

For a standalone SDK application, add `fat_filesystem` to your component's
`REQUIRES` and add its source directory to `EXTRA_COMPONENT_DIRS`.
The SDK `fatfs` component retains its own name; `fat_filesystem` is the ESP-OS
integration component. Native public headers and `esp_err_t` are used throughout.
There is no desktop filesystem backend in the production component. Host tests
compile it against explicit SDK contract fakes.

The library checkbox makes the API available. Project Creator's **FAT FS** tab
can additionally generate a partition table and mount helper from the selected
backend settings, as described below. The **Library only** setting keeps the
application in charge of all device configuration. Configured storage mounts
automatically through the startup graph (or the legacy pre-`app_main` wrapper),
with formatting disabled. The FAT adapter itself does not require Grasp: it uses fixed storage and owns
no dynamic allocation. SDK/FatFs/driver allocations keep the SDK's native
allocation and release contracts.

## Configure storage in Project Creator

Enable **FAT filesystem**, then open **FAT FS** and choose:

| Storage | Settings |
| --- | --- |
| Internal flash | Mount path, partition label and partition size in KiB |
| SDMMC | Mount path, native/default slot, 1-bit or 4-bit width, CLK, CMD and DAT0; DAT1–DAT3 for 4-bit mode |
| SDSPI | Mount path, SPI2 or SPI3 host, CLK, MOSI, MISO and CS |
| Library only | Manual configuration through `Volume` |

SD GPIOs start unset. Supply your board's wiring; there is no generic SD pinout.
Validation uses the selected processor's SDK capabilities, including fixed
SDMMC routes on processors without the GPIO matrix. Active signals must use
distinct valid pins, and output signals need output-capable pins. Default flash
pins and configured I2C conflicts are rejected. The generated SD helper also
checks the SDK's runtime reserved-GPIO state before initializing the interface.
Card power, external pull-ups, voltage and board-specific wiring remain part of
the board integration.

Internal flash requires a size of at least 64 KiB, in multiples of 4 KiB. The
default is 512 KiB. `partitions.fat.csv` appends a `data,fat` partition after the
existing partitions, retaining their offsets and sizes. The generator rejects
layouts that exceed its configured flash capacity; it does not enlarge the
flash setting or shrink an application partition. This table is used by both
ESP-IDF. A changed layout must be deployed with the firmware;
moving/resizing storage does not migrate its contents. With no host content
directory selected, uploads leave the FAT partition's existing bytes untouched.

The settings are saved with the desktop preferences and project metadata.
**Load project FAT settings** restores them from an existing generated project.
**Regenerate project** applies changes and backs up replaced configuration;
manually customized managed partition tables require an explicit merge.

For example, the following YAML configures internal flash. The `libraries`
selection and top-level storage settings serve separate purposes:

```yaml
libraries:
  fat_filesystem: true
fat_filesystem:
  backend: internal_flash
  mount_path: /fat
  partition_label: storage
  partition_size_kib: 512
```

For SDMMC, replace the storage map with your actual wiring, for example on an
ESP32-S3 using GPIOs 4, 5 and 6:

```yaml
fat_filesystem:
  backend: sdmmc
  mount_path: /sdcard
  sdmmc:
    slot: -1  # SDK default slot
    width: 1
    clk: 4
    cmd: 5
    d0: 6
```

For SDSPI on SPI2, an example ESP32-S3 map is:

```yaml
fat_filesystem:
  backend: sdspi
  mount_path: /sdcard
  sdspi:
    host: 2
    clk: 12
    mosi: 11
    miso: 13
    cs: 10
```

CLI generation supports `--fat-filesystem --fat-backend internal_flash
--fat-mount-path /fat --fat-partition-label storage --fat-partition-size-kib 512`.
For SDMMC use `--fat-backend sdmmc`, `--fat-sdmmc-width`, `--fat-sdmmc-slot`, and
`--fat-sdmmc-clk/cmd/d0/d1/d2/d3` as individual flags. SDSPI uses
`--fat-backend sdspi`, `--fat-sdspi-host`, and individual
`--fat-sdspi-clk/mosi/miso/cs` flags. Add `--regenerate` to update an existing
generated project. Run `--help` for the complete option list.

## Populate internal flash from a host directory

In **FAT FS**, select **Internal flash** and use **Browse** beside **Host content
directory (optional)**. After **Generate** or **Regenerate project**, **Build**
recursively packs that directory into a FAT image sized to the selected
partition. **Upload** flashes it alongside the firmware and partition table.
Subdirectories are retained. The firmware accesses the files under the chosen
mount path as soon as `app_main` starts, after the automatic mount succeeds.

For example, a host folder containing `hello.txt` and `config/settings.txt`,
with mount path `/fat`, becomes `/fat/hello.txt` and `/fat/config/settings.txt`.
The host directory itself is the image root; its name is not an extra device
subdirectory. The directory is read on every build, including file additions,
edits and removals. It is referenced in the project settings, rather than copied
into the exported source tree. A different build machine must provide that
directory or select another one and regenerate.

**Uploading an image replaces that FAT partition, including files modified by
the device.** Clear the host directory field and regenerate to upload firmware
without a filesystem image. Rebuilding alone writes only the host build output;
it does not contact the device. The library's default mount keeps formatting
disabled, including when opening the populated image.

The YAML equivalent adds `content_directory` to the internal-flash map:

```yaml
fat_filesystem:
  backend: internal_flash
  mount_path: /fat
  partition_label: storage
  partition_size_kib: 512
  content_directory: "C:/MyProject/device-files"
```

Absolute paths are accepted; relative YAML paths resolve against the YAML
file's directory. CLI generation accepts `--fat-content-directory PATH` and
`--no-fat-content` to clear it. The GUI remembers the directory across launches.

The build uses ESP-IDF's `fatfs_create_spiflash_image(... FLASH_IN_PROJECT)`
with native wear leveling. The SDK builds the image and includes it in its
flash manifest for upload. QEMU combines
the image using the SDK flash manifest. See the SDK's
[image generation reference](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/api-reference/storage/fatfs.html#fatfs-partition-generator).

The current native image integration requires matching 4096-byte FatFs and wear
leveling sectors. Unsupported sector settings fail at configuration rather than
creating an incompatible image. The build checks FAT filename limits, case
collisions and the current contents before generating the image. Symlinks,
junctions and other reparse points are rejected. Insufficient partition space
or names unsupported by the selected SDK filename settings stop the build;
increase the partition size or adjust the content/configuration.

Project Creator enables long filenames for content-image projects. SDK 6.1's
host image generator has a Unicode short-name alias limitation, so names inside
the selected tree must currently be ASCII; long ASCII filenames and spaces are
supported. The host directory's path and file contents may contain Unicode.

This upload option applies to internal flash. The SDK firmware uploader cannot
write a physical SD card through SDMMC or SDSPI. Prepare that card on the host
or use an application-specific transfer, then mount it using its configured pins.

## Use the generated mount helper

With a configured backend, YAML generation creates the IDF component
`espos_fat_storage` and its public header `espos_fat_storage.h`. New ESP-OS
projects wire it into `main` automatically. A custom application component that
uses this header should add `espos_fat_storage` to its `REQUIRES`.

When FAT is enabled and an internal-flash, SDMMC or SDSPI backend is configured,
the built-in Minimal/Full [Aspect startup graph](startup.md) mounts it after
SDK/cron readiness, before starting dependent services. Custom entry points that
do not opt into Aspect retain the SDK-main-task pre-`app_main` mount wrapper.
Library-only and disabled FAT configurations have no automatic mount.

The boot mount always disables formatting. Success logs the mount path;
failure logs the native error. In the managed graph it fails startup and blocks
dependent services; legacy custom wrappers continue into the application with
the volume unmounted. Check `volume().mounted()` before file access. Blank/unformatted media,
an absent SD card or a wrong partition layout require application recovery;
boot does not erase files or format media to hide the failure. Uploaded content
images are already formatted on the host and mount directly. As with any native
writable flash mount, the SDK may update wear-leveling metadata.

Existing generated projects need **Regenerate project**, rebuild and upload to
receive this behavior. Application source is preserved. Projects with a locally
modified configuration generator or trace startup implementation must merge
startup support before regeneration can enable it. The generated FAT startup
hook cooperates with tracing and defers to Aspect for managed entry points.

```cpp
#include <espos_fat_storage.h>
#include <cstdio>

void useStorage()
{
    namespace storage = espos::fat::configured;
    if (!storage::volume().mounted()) return; // Inspect boot failure/recover here.

    // mountPath is the path selected in Project Creator.
    char path[64];
    std::snprintf(path, sizeof(path), "%s/hello.txt", storage::mountPath);
    if (FILE* file = std::fopen(path, "ab")) {
        std::fputs("Hello from ESP-OS\n", file);
        std::fclose(file); // Production code should handle write/close errors.
    }
    // Keep the boot-mounted volume available for the rest of the application.
}
```

`mount(bool formatIfMountFailed = false)` uses the chosen native backend and
returns `esp_err_t`. The volume is normally already mounted at application entry;
a second `mount()` returns `ESP_ERR_INVALID_STATE`. Use it to retry after a boot
failure or after an explicit unmount. Only an explicit `mount(true)` permits native formatting
when a mount fails; use it only when deliberate initialization of that media is
appropriate. Flash mounting verifies that the deployed `data,fat` partition
matches the configured size before acquiring wear leveling. A mismatched size
returns `ESP_ERR_INVALID_SIZE`.

`volume()` returns a const view for status, `space()` and borrowed card metadata.
Use the helper's `unmount()` for teardown. The SDSPI helper owns the SPI bus it
initializes, frees it after unmount and rejects an already initialized bus. Use
the manual `Volume` API below when the application needs to share a SPI bus.
As with `Volume`, serialize helper lifecycle calls with file access and close
all files/directories before unmounting.

## Wear-leveled flash volume

Define a `data,fat` partition named `storage` in the application's partition
table. Its location and size must match that application's flash layout. Then:

```cpp
#include <FatFilesystem.h>
#include <cstdio>
#include <cstring>

espos::fat::Volume volume;
esp_err_t result = volume.mountFlash("/data", "storage");
if (result != ESP_OK) return; // Formatting is disabled by default.

FILE* file = std::fopen("/data/hello.txt", "wb");
if (file) {
    constexpr char message[] = "Hello from ESP-OS\n";
    const auto written = std::fwrite(message, 1, sizeof(message)-1, file);
    const int closed = std::fclose(file);
    if (written != sizeof(message)-1 || closed != 0) {
        // Handle the application's file-write error.
    }
}
result = volume.unmount(); // Check and handle native teardown errors.
```

Writable flash mounts preflight the label as `data,fat`. Missing labels and
non-FAT data partitions return `ESP_ERR_NOT_FOUND` before wear-leveling setup.
This prevents the native writable helper's broader subtype matching from
initializing an unrelated NVS or custom data partition.

This opens a file for replacement, as standard `wb` specifies. Applications
choose append, read or exclusive-create semantics using the SDK's normal file
modes and POSIX flags. For durable writes check `fflush()`, `fsync(fileno(file))`
and `fclose()` separately; formatting or power loss is not a transaction boundary.
FAT/VFS behavior and filesystem limitations remain those of the SDK.

For deliberate initialization of known disposable/blank media, the caller may
set `format_if_mount_failed=true` in `defaultMountConfig()` before mounting.
This is an explicit destructive policy. Examples keep it false. A failed
wear-leveled mount can still initialize/write wear-leveling metadata; disabling
FAT formatting is not a guarantee that a writable mount performs zero writes.

## Raw read-only flash

Generate a raw FAT image with the SDK's `fatfs_create_rawflash_image()` helper
and place it in a matching `data,fat` partition. Use:

```cpp
espos::fat::Volume assets;
esp_err_t result = assets.mountFlashReadOnly("/assets", "assets", 3);
if (result != ESP_OK) return;
// fopen("/assets/SEED.TXT", "rb"), then close it before unmounting.
result = assets.unmount();
```

Raw read-only and wear-leveled read/write layouts are distinct. Use the matching
image generator and mount method. The read-only backend rejects `format()`.
Read-only enforcement for native file calls belongs to the SDK VFS/FatFs driver.

## SDMMC and SDSPI

For a target with an SDMMC peripheral, create native `sdmmc_host_t` and
`sdmmc_slot_config_t` values, set the board's actual pins/bus width and call
`mountSdmmc("/sdcard", host, slot)`. The native mount/unmount helpers own the
card/host lifecycle acquired for that mount. On targets without the peripheral,
the SDK-shaped pointer overload reports `ESP_ERR_NOT_SUPPORTED`.

For SDSPI, the application first configures and initializes the SPI bus with
`spi_bus_initialize()`. Supply matching native `sdmmc_host_t` and
`sdspi_device_config_t` values to `mountSdspi()`. The volume owns the attached
native card/device; the shared SPI bus remains application-owned. Unmount before
the application frees that bus. The library never guesses a board pinout or
reconfigures another peripheral's bus.

The [SDMMC](../examples/fat_filesystem/sdmmc/README.md) and
[SDSPI](../examples/fat_filesystem/sdspi/README.md) examples require operator pin
configuration and use formatting disabled. Physical card removal, card power
and hot-plug policy belong to the application and board driver.

## API and limits

| Operation | Native behavior |
| --- | --- |
| `mountFlash(path, label, config)` | SDK writable SPI-flash mount with wear leveling |
| `mountFlashReadOnly(path, label, maxFiles)` | SDK raw read-only FAT mount |
| `mountSdmmc(path, host, slot, config)` | Native SDMMC card mount |
| `mountSdspi(path, host, device, config)` | Native device attachment on an initialized SPI bus |
| `space(Usage&)` | SDK byte counts in `totalBytes` and `freeBytes` |
| `format()` | Explicit destructive formatting of a mounted writable volume |
| `unmount()` | Matching native backend teardown |
| `card()` | Borrowed native SD card handle; null for flash |

`defaultMountConfig()` uses the SDK default: formatting disabled, five open
files, default allocation unit and the remaining native option defaults.
The wrapper validates open-file requests against the SDK descriptor limit;
native memory/descriptor availability can impose a lower practical limit.
Allocation-unit and other native settings are forwarded for SDK interpretation.

Mount prefixes must be absolute, non-root paths without trailing/repeated
slashes, `.`/`..` segments, embedded NUL or control characters. This SDK's FatFs
bookkeeping truncates prefixes near the generic VFS maximum; the wrapper uses
the conservative `MaximumBasePathBytes=ESP_VFS_PATH_MAX-2` limit, **13 bytes** on
SDK 6.1. Partition labels are explicit and limited to 16 bytes. These limits
apply to mount metadata, not to the complete file path or file data.

`Volume` is noncopyable and nonmovable. Its metadata and bounded mount registry
use fixed storage. Wrapper instances reject duplicate mounts they can identify;
they cannot police independently mounted SDK volumes. Do not mount, format or
unmount the same media behind a Volume through separate native lifecycle calls.
Metadata views borrow the owner's fixed storage and change with its lifecycle.
Native host power-control resources and callback contexts retain their SDK
lifetime requirements; keep application-owned dependencies alive until unmount.

## Lifecycle, errors and concurrency

All Volume mount/unmount/format/destruction operations must be externally
serialized globally, including any independent native mount calls. Coordinate
them with file I/O. File-call concurrency and locking follow the SDK's FatFs/VFS
configuration; the wrapper adds no background worker or implicit global I/O lock.

**Close every `FILE*`, descriptor, `DIR*` and native FatFs file handle before
format, unmount or Volume destruction.** Volume does not own or count those
native handles. Its destructor attempts teardown, but only explicit `unmount()`
lets an application inspect the returned SDK error. Do not let a file outlive
its volume. Borrowed card handles become invalid on teardown or failed format.

Native teardown can release resources before reporting an error. Every unmount
attempt therefore consumes the wrapper's ownership and clears its state;
automatic retry with stale native handles is unsafe. A format operation also
checks that the SDK reports a usable filesystem afterward. Format/probe failure
performs one best-effort teardown and clears the owner. Handle the returned error
and inspect/recover native storage explicitly rather than assuming a rollback.

Mount failure leaves the wrapper unmounted. A writable-flash mount can return a
partially acquired native wear-leveling handle on failure; the wrapper releases
that handle with the SDK release function. SDK errors remain native `esp_err_t`;
file errors remain the SDK's stdio return values and `errno`.

## SDK configuration and scope

Configure long filenames, filename encoding, per-file caches, volume count,
sync policy and external-RAM preferences through FatFs menuconfig. File content
is byte-oriented. Unicode filename behavior depends on the SDK's configured
encoding and LFN settings, independently of UTF-8 content stored inside a file.
The wrapper does not replace SDK allocation hooks or force filesystem settings.

The tested SDK 6.1 engine is FatFs R0.16 and supports FAT12/FAT16/FAT32 with
exFAT disabled in its supplied `ffconf.h`. This library does not add another
on-disk format. Use media formatted for the selected SDK capabilities.

See the [flash example](../examples/fat_filesystem/flash/README.md),
[test commands](../components/fat_filesystem/tests/README.md) and
[validation record](../components/fat_filesystem/tests/VALIDATION.md). Firmware
runtime tests use an owned QEMU flash image; no user SD card or physical flash
is formatted by the test workflow.

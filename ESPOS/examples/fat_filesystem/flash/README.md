# Wear-levelled flash and read-only assets

With an ESP-IDF developer shell:

```sh
cd ESPOS/examples/fat_filesystem/flash
idf.py set-target esp32s3
idf.py build
```

Use `esp32p4` for that target. The supplied standalone 2 MiB partition map has
`storage` for writable FAT with wear levelling and `assets` for raw read-only FAT.
The SDK generators build correctly matched images from `seed_rw` and `seed_ro`;
neither mounts nor formats hardware during compilation.

The CMake `FLASH_IN_PROJECT` option includes those data images in the flashing
manifest. Deploying that manifest replaces the corresponding existing data
partitions. Keep the example separate from an existing application's partition
map and data; use your normal explicit deployment process. To preserve existing
data in a production project, omit initial data images from subsequent flashes.

When run, the application reads `/assets/SEED.TXT`, appends one line to
`/fat/log.txt`, reports capacity and unmounts both owners. `mountFlash` keeps
`format_if_mount_failed=false`; a malformed/missing filesystem produces an error.
The native wear-levelling mount can still initialize/update its own metadata.
It is not a promise of zero physical writes. Raw read-only mounts provide no
write/format operation; raw images and wear-levelled images are not interchangeable.

The library does not own the files opened through VFS. Close every file,
descriptor, directory and direct FatFs handle before formatting or unmounting.
See the [library guide](../../../docs/fat-filesystem.md).

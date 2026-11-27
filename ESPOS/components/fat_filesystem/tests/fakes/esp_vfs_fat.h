#pragma once
#include "esp_err.h"
#include "ff.h"
#include "wear_levelling.h"
#include "sd_protocol_types.h"
#include "driver/sdspi_host.h"
#include <cstddef>
#include <cstdint>
struct esp_vfs_fat_mount_config_t {
    bool format_if_mount_failed;
    int max_files;
    std::size_t allocation_unit_size;
    bool disk_status_check_enable;
    bool use_one_fat;
};
#define VFS_FAT_MOUNT_DEFAULT_CONFIG() { .format_if_mount_failed=false, .max_files=5, .allocation_unit_size=0, .disk_status_check_enable=false, .use_one_fat=false }
extern "C" {
esp_err_t esp_vfs_fat_spiflash_mount_rw_wl(const char* path,const char* label,const esp_vfs_fat_mount_config_t* config,wl_handle_t* handle);
esp_err_t esp_vfs_fat_spiflash_unmount_rw_wl(const char* path,wl_handle_t handle);
esp_err_t esp_vfs_fat_spiflash_mount_ro(const char* path,const char* label,const esp_vfs_fat_mount_config_t* config);
esp_err_t esp_vfs_fat_spiflash_unmount_ro(const char* path,const char* label);
esp_err_t esp_vfs_fat_spiflash_format_rw_wl(const char* path,const char* label);
esp_err_t esp_vfs_fat_sdmmc_mount(const char* path,const sdmmc_host_t* host,const void* slot,const esp_vfs_fat_mount_config_t* config,sdmmc_card_t** card);
esp_err_t esp_vfs_fat_sdspi_mount(const char* path,const sdmmc_host_t* host,const sdspi_device_config_t* slot,const esp_vfs_fat_mount_config_t* config,sdmmc_card_t** card);
esp_err_t esp_vfs_fat_sdcard_unmount(const char* path,sdmmc_card_t* card);
esp_err_t esp_vfs_fat_sdcard_format(const char* path,sdmmc_card_t* card);
esp_err_t esp_vfs_fat_info(const char* path,std::uint64_t* total,std::uint64_t* free);
}

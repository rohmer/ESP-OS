#pragma once

#if !defined(ESP_PLATFORM)
#error "ESP-OS FAT filesystem uses ESP-IDF's native FatFs/VFS component."
#endif

#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "esp_err.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#if SOC_SDMMC_HOST_SUPPORTED
#include "driver/sdmmc_host.h"
#endif
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace espos::fat {
// ESP-IDF 6.1's FatFs VFS bookkeeping copies at most ESP_VFS_PATH_MAX-2
// characters. Keep every supported path round-trippable for info/unmount.
inline constexpr std::size_t MaximumBasePathBytes=ESP_VFS_PATH_MAX-2;
inline constexpr std::size_t MaximumPartitionLabelBytes=16;

[[nodiscard]] inline esp_vfs_fat_mount_config_t defaultMountConfig() noexcept {
    return VFS_FAT_MOUNT_DEFAULT_CONFIG();
}

enum class Backend : std::uint8_t { None,Flash,FlashReadOnly,Sdmmc,Sdspi };
struct Usage { std::uint64_t totalBytes{0},freeBytes{0}; };

// Owns only native mount handles and fixed metadata, not files. Externally
// serialize ALL Volume lifecycle operations, including different instances and
// native FatFs/VFS lifecycle calls sharing those registries;
// the fixed ownership registry has no implicit lock. File I/O concurrency is
// governed by SDK/FatFs configuration, and must stop during lifecycle changes.
// Close EVERY FILE*, fd,
// DIR* and direct FatFs handle before format(), unmount() or destruction. Do not
// change this mount behind the owner through separate native SDK lifecycle APIs.
class Volume {
    std::array<char,ESP_VFS_PATH_MAX+1> path_{};
    std::array<char,MaximumPartitionLabelBytes+1> label_{};
    Backend backend_{Backend::None};
    wl_handle_t wlHandle_{WL_INVALID_HANDLE};
    sdmmc_card_t* card_{nullptr};
    void clear() noexcept;
public:
    Volume() noexcept=default;
    ~Volume() noexcept;
    Volume(const Volume&)=delete; Volume& operator=(const Volume&)=delete;
    Volume(Volume&&)=delete; Volume& operator=(Volume&&)=delete;

    [[nodiscard]] esp_err_t mountFlash(std::string_view basePath,std::string_view partitionLabel,
                                      const esp_vfs_fat_mount_config_t& config=defaultMountConfig()) noexcept;
    [[nodiscard]] esp_err_t mountFlashReadOnly(std::string_view basePath,std::string_view partitionLabel,
                                              int maxFiles=5) noexcept;
    // The pointer overload mirrors the SDK's native slot-config argument. On
    // targets without an SDMMC peripheral it returns ESP_ERR_NOT_SUPPORTED.
    [[nodiscard]] esp_err_t mountSdmmc(std::string_view basePath,const sdmmc_host_t& host,
                                      const void* slotConfig,
                                      const esp_vfs_fat_mount_config_t& config=defaultMountConfig()) noexcept;
#if SOC_SDMMC_HOST_SUPPORTED
    [[nodiscard]] esp_err_t mountSdmmc(std::string_view basePath,const sdmmc_host_t& host,
                                      const sdmmc_slot_config_t& slot,
                                      const esp_vfs_fat_mount_config_t& config=defaultMountConfig()) noexcept {
        return mountSdmmc(basePath,host,&slot,config);
    }
#endif
    // The application initializes/frees the SPI bus. Native mount/unmount owns
    // the attached SDSPI device/card, not that shared bus.
    [[nodiscard]] esp_err_t mountSdspi(std::string_view basePath,const sdmmc_host_t& host,
                                      const sdspi_device_config_t& slot,
                                      const esp_vfs_fat_mount_config_t& config=defaultMountConfig()) noexcept;
    // Every attempt consumes the wrapper ownership, including native teardown
    // errors which may already have released resources. No automatic retry.
    [[nodiscard]] esp_err_t unmount() noexcept;
    // Explicit destructive operation on a mounted writable volume. On format
    // or post-format probe failure, best-effort teardown clears this owner.
    [[nodiscard]] esp_err_t format() noexcept;
    [[nodiscard]] esp_err_t space(Usage& output) const noexcept;
    [[nodiscard]] bool mounted() const noexcept { return backend_!=Backend::None; }
    [[nodiscard]] Backend backend() const noexcept { return backend_; }
    [[nodiscard]] std::string_view basePath() const noexcept { return path_.data(); }
    [[nodiscard]] std::string_view partitionLabel() const noexcept { return label_.data(); }
    // Borrowed; valid only until unmount/format failure/destruction. Never free
    // or independently unmount it. Flash backends return nullptr.
    [[nodiscard]] sdmmc_card_t* card() const noexcept { return card_; }
};
} // namespace espos::fat

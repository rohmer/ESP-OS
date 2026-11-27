#pragma once
#include <cstdint>

// Explicit test doubles, never installed or used by a firmware build.
using esp_err_t = int;
using gpio_num_t = int;
using spi_host_device_t = int;
inline constexpr int ESP_OK = 0, ESP_ERR_INVALID_STATE = -1, ESP_ERR_INVALID_ARG = -2;
inline constexpr int SPI2_HOST = 1, SPI3_HOST = 2, SPI_DMA_CH_AUTO = 3;
struct esp_vfs_fat_mount_config_t { bool format_if_mount_failed = false; };
struct sdmmc_host_t { int slot = 1; };
struct sdspi_device_config_t { int host_id = SPI2_HOST; gpio_num_t gpio_cs = -1; };
inline sdmmc_host_t SDSPI_HOST_DEFAULT() { return {}; }
inline sdspi_device_config_t SDSPI_DEVICE_CONFIG_DEFAULT() { return {}; }
struct spi_bus_config_t {
    int iocfg[9]{};
    // Fields are references to array elements to model native SDK's union.
    int& mosi_io_num = iocfg[0]; int& miso_io_num = iocfg[1]; int& sclk_io_num = iocfg[2];
    int& quadwp_io_num = iocfg[3]; int& quadhd_io_num = iocfg[4];
    int max_transfer_sz = 0;
};
struct FakeSdk {
    int initializeResult = ESP_OK, freeResult = ESP_OK, mountResult = ESP_OK, unmountResult = ESP_OK;
    int initializeCalls = 0, freeCalls = 0, mountCalls = 0, unmountCalls = 0;
    int host = -1, deviceHost = -1, deviceCs = -1;
    bool reserved = false, format = false, unusedPinsDisabled = false;
    std::uint64_t reservationMask = 0;
};
inline FakeSdk fake;
inline esp_err_t spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t* bus, int) {
    ++fake.initializeCalls; fake.host = host;
    fake.unusedPinsDisabled = true;
    for (int i = 3; i < 9; ++i) fake.unusedPinsDisabled &= bus->iocfg[i] == -1;
    return fake.initializeResult;
}
inline esp_err_t spi_bus_free(spi_host_device_t) { ++fake.freeCalls; return fake.freeResult; }
inline bool esp_gpio_is_reserved(std::uint64_t mask) { fake.reservationMask = mask; return fake.reserved; }
namespace espos::fat {
inline esp_vfs_fat_mount_config_t defaultMountConfig() { return {}; }
class Volume {
    bool mounted_ = false;
public:
    bool mounted() const { return mounted_; }
    esp_err_t mountSdspi(const char*, const sdmmc_host_t& host, const sdspi_device_config_t& device,
                        const esp_vfs_fat_mount_config_t& config) {
        ++fake.mountCalls; fake.format = config.format_if_mount_failed;
        fake.host = host.slot; fake.deviceHost = device.host_id; fake.deviceCs = device.gpio_cs;
        mounted_ = fake.mountResult == ESP_OK; return fake.mountResult;
    }
    esp_err_t unmount() { ++fake.unmountCalls; mounted_ = false; return fake.unmountResult; }
};
}

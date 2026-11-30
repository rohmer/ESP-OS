#pragma once

#include <memory>
#include <new>

#include "ConfiguredDrivers.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

namespace espos::detail {
struct I2cBus {
    i2c_master_bus_handle_t handle;
    uint32_t frequency;
    esp_err_t status = ESP_OK;
};

I2cBus create_i2c_bus(const char *id, int sda, int scl, uint32_t frequency, bool pullups);
bool register_driver(const char *id, std::unique_ptr<Driver> driver);
void publish_configured_drivers_status(esp_err_t status) noexcept;

template <typename Sensor>
esp_err_t add_i2c_driver(const char *id, Driver::Uuid uuid, const I2cBus &bus, uint8_t address)
{
    if (bus.status != ESP_OK) return bus.status;
    if (!bus.handle) {
        return ESP_ERR_INVALID_STATE;
    }

    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = address;
    config.scl_speed_hz = bus.frequency;
    i2c_master_dev_handle_t device = nullptr;
    esp_err_t result = i2c_master_bus_add_device(bus.handle, &config, &device);
    if (result != ESP_OK) {
        ESP_LOGW("config", "Cannot add %s at 0x%02x: %s", id, address, esp_err_to_name(result));
        return result;
    }

    auto sensor = std::unique_ptr<Sensor>(new (std::nothrow) Sensor(uuid, device));
    result = sensor ? sensor->begin() : ESP_ERR_NO_MEM;
    if (result == ESP_OK) {
        if (register_driver(id, std::move(sensor))) {
            ESP_LOGI("config", "Registered %s at 0x%02x", id, address);
            return ESP_OK;
        }
        result = ESP_ERR_INVALID_STATE;
    }

    ESP_LOGW("config", "Cannot initialize or register %s: %s", id, esp_err_to_name(result));
    const esp_err_t startup_error = result;
    sensor.reset();
    result = i2c_master_bus_rm_device(device);
    if (result != ESP_OK) {
        ESP_LOGW("config", "Cannot remove %s: %s", id, esp_err_to_name(result));
    }
    // Cleanup failure is secondary: preserve the error that prevented startup.
    return startup_error;
}
}  // namespace espos::detail

#pragma once

#include <type_traits>

#include "Driver.h"
#include "driver/i2c_master.h"

class I2cDriver : public Driver {
public:
    static constexpr int default_timeout_ms = 100;

    virtual ~I2cDriver() override = 0;

    // Send the configured 7-bit device address and check for an ACK.
    esp_err_t probe(int timeout_ms = default_timeout_ms)
    {
        i2c_operation_job_t operations[2]{};
        operations[0].command = I2C_MASTER_CMD_START;
        operations[1].command = I2C_MASTER_CMD_STOP;
        return i2c_master_execute_defined_operations(device_, operations, 2, timeout_ms);
    }

    esp_err_t write(const uint8_t *data, size_t size, int timeout_ms = default_timeout_ms)
    {
        return i2c_master_transmit(device_, data, size, timeout_ms);
    }

    esp_err_t read(uint8_t *data, size_t size, int timeout_ms = default_timeout_ms)
    {
        return i2c_master_receive(device_, data, size, timeout_ms);
    }

    // Combined transfer with a repeated START, e.g. to read a device register.
    esp_err_t write_read(const uint8_t *tx, size_t tx_size, uint8_t *rx, size_t rx_size,
                         int timeout_ms = default_timeout_ms)
    {
        return i2c_master_transmit_receive(device_, tx, tx_size, rx, rx_size, timeout_ms);
    }

    esp_err_t write_byte(uint8_t byte, int timeout_ms = default_timeout_ms)
    {
        return write(&byte, 1, timeout_ms);
    }

    esp_err_t read_byte(uint8_t &byte, int timeout_ms = default_timeout_ms)
    {
        return read(&byte, 1, timeout_ms);
    }

    // Register address bytes are supplied in the device's wire order.
    esp_err_t write_register(const uint8_t *address, size_t address_size,
                             const uint8_t *data, size_t size, int timeout_ms = default_timeout_ms)
    {
        if (!address || address_size == 0 || !data || size == 0) {
            return ESP_ERR_INVALID_ARG;
        }

        i2c_master_transmit_multi_buffer_info_t buffers[] = {
            {address, address_size},
            {data, size},
        };
        return i2c_master_multi_buffer_transmit(device_, buffers, 2, timeout_ms);
    }

    esp_err_t read_register(const uint8_t *address, size_t address_size,
                            uint8_t *data, size_t size, int timeout_ms = default_timeout_ms)
    {
        if (!address || address_size == 0 || !data || size == 0) {
            return ESP_ERR_INVALID_ARG;
        }

        return write_read(address, address_size, data, size, timeout_ms);
    }

    esp_err_t write_register(uint8_t address, const uint8_t *data, size_t size,
                             int timeout_ms = default_timeout_ms)
    {
        return write_register(&address, 1, data, size, timeout_ms);
    }

    esp_err_t read_register(uint8_t address, uint8_t *data, size_t size,
                            int timeout_ms = default_timeout_ms)
    {
        return read_register(&address, 1, data, size, timeout_ms);
    }

    esp_err_t write_register(uint8_t address, uint8_t value, int timeout_ms = default_timeout_ms)
    {
        return write_register(address, &value, 1, timeout_ms);
    }

    // Keep integer zero unambiguous with the buffer overload's default timeout.
    template <typename Integer, std::enable_if_t<std::is_integral_v<Integer>, int> = 0>
    esp_err_t write_register(uint8_t address, Integer value, int timeout_ms = default_timeout_ms)
    {
        return write_register(address, static_cast<uint8_t>(value), timeout_ms);
    }

    esp_err_t read_register(uint8_t address, uint8_t &value, int timeout_ms = default_timeout_ms)
    {
        return read_register(address, &value, 1, timeout_ms);
    }

protected:
    // Borrow a configured device on a synchronous bus (no async callbacks).
    I2cDriver(std::string name, Uuid uuid, i2c_master_dev_handle_t device)
        : Driver(std::move(name), uuid), device_(device)
    {
    }

private:
    i2c_master_dev_handle_t device_;
};

inline I2cDriver::~I2cDriver() = default;

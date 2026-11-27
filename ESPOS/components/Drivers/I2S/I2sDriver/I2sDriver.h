#pragma once

#include "Driver.h"
#include "driver/i2s_common.h"

class I2sDriver : public Driver {
public:
    virtual ~I2sDriver() override = 0;

    esp_err_t write(const void *samples, size_t size, size_t &bytes_written, uint32_t timeout_ms)
    {
        bytes_written = 0;
        return tx_ ? i2s_channel_write(tx_, samples, size, &bytes_written, timeout_ms)
                   : ESP_ERR_INVALID_STATE;
    }

    esp_err_t read(void *samples, size_t size, size_t &bytes_read, uint32_t timeout_ms)
    {
        bytes_read = 0;
        return rx_ ? i2s_channel_read(rx_, samples, size, &bytes_read, timeout_ms)
                   : ESP_ERR_INVALID_STATE;
    }

protected:
    // The configured bus resource is borrowed and must outlive this driver.
    I2sDriver(std::string name, Uuid uuid, i2s_chan_handle_t tx, i2s_chan_handle_t rx)
        : Driver(std::move(name), uuid), tx_(tx), rx_(rx)
    {
    }

private:
    i2s_chan_handle_t tx_;
    i2s_chan_handle_t rx_;
};

inline I2sDriver::~I2sDriver() = default;

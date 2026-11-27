#pragma once

#include "Driver.h"
#include "driver/spi_master.h"

class SpiDriver : public Driver {
public:
    virtual ~SpiDriver() override = 0;

    esp_err_t transfer(spi_transaction_t &transaction)
    {
        return spi_device_transmit(device_, &transaction);
    }

    esp_err_t write(const void *data, size_t size)
    {
        spi_transaction_t transaction{};
        transaction.length = size * 8;
        transaction.tx_buffer = data;
        return transfer(transaction);
    }

    esp_err_t read(void *data, size_t size)
    {
        spi_transaction_t transaction{};
        transaction.length = size * 8;
        transaction.rxlength = transaction.length;
        transaction.rx_buffer = data;
        return transfer(transaction);
    }

    esp_err_t write_byte(uint8_t byte)
    {
        spi_transaction_t transaction{};
        transaction.length = 8;
        transaction.flags = SPI_TRANS_USE_TXDATA;
        transaction.tx_data[0] = byte;
        return transfer(transaction);
    }

    esp_err_t read_byte(uint8_t &byte)
    {
        spi_transaction_t transaction{};
        transaction.length = 8;
        transaction.rxlength = 8;
        transaction.flags = SPI_TRANS_USE_RXDATA;
        const esp_err_t result = transfer(transaction);
        if (result == ESP_OK) {
            byte = transaction.rx_data[0];
        }
        return result;
    }

protected:
    // The configured bus resource is borrowed and must outlive this driver.
    SpiDriver(std::string name, Uuid uuid, spi_device_handle_t device)
        : Driver(std::move(name), uuid), device_(device)
    {
    }

private:
    spi_device_handle_t device_;
};

inline SpiDriver::~SpiDriver() = default;

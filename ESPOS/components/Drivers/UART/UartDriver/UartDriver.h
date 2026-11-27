#pragma once

#include "Driver.h"
#include "driver/uart.h"

class UartDriver : public Driver {
public:
    virtual ~UartDriver() override = 0;

    int write(const void *data, size_t size) { return uart_write_bytes(port_, data, size); }
    int read(void *data, uint32_t size, TickType_t timeout)
    {
        return uart_read_bytes(port_, data, size, timeout);
    }

    int write_byte(uint8_t byte) { return write(&byte, 1); }
    int read_byte(uint8_t &byte, TickType_t timeout) { return read(&byte, 1, timeout); }
    esp_err_t wait_tx_done(TickType_t timeout) { return uart_wait_tx_done(port_, timeout); }

protected:
    // The configured bus resource is borrowed and must outlive this driver.
    UartDriver(std::string name, Uuid uuid, uart_port_t port)
        : Driver(std::move(name), uuid), port_(port)
    {
    }

private:
    uart_port_t port_;
};

inline UartDriver::~UartDriver() = default;

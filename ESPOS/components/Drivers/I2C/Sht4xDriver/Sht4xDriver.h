#pragma once

#include "I2C/I2cDriver/I2cDriver.h"

class Sht4xDriver final : public I2cDriver {
public:
    static constexpr uint8_t default_address = 0x44;

    enum class Precision : uint8_t { high, medium, low };
    enum class Heater : uint8_t {
        off,
        low_100ms, low_1s,
        medium_100ms, medium_1s,
        high_100ms, high_1s,
    };

    struct Reading {
        float temperature_c;
        float relative_humidity_percent;
    };

    // The borrowed device must be configured for the sensor's I2C address.
    Sht4xDriver(Uuid uuid, i2c_master_dev_handle_t device);

    // Use from one task at a time. begin resets the sensor and verifies its serial reply.
    esp_err_t begin();
    esp_err_t reset();
    esp_err_t read_serial(uint32_t &serial);

    // Heater modes use high precision and report conditions at the heated sensor.
    // Space heater pulses to stay below 10% duty cycle.
    esp_err_t read_measurement(Reading &reading, Precision precision = Precision::high,
                               Heater heater = Heater::off);

private:
    esp_err_t read_words(uint8_t command, uint32_t wait_ms, uint16_t (&words)[2]);

    bool initialized_ = false;
};

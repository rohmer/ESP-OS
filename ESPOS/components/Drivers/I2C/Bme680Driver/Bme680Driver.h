#pragma once

#include <memory>

#include "I2C/I2cDriver/I2cDriver.h"

class Bme680Driver final : public I2cDriver {
public:
    static constexpr uint8_t default_address = 0x77;
    static constexpr uint8_t alternate_address = 0x76;

    enum class Oversampling : uint8_t { x1 = 1, x2, x4, x8, x16 };
    enum class Filter : uint8_t { off, size_1, size_3, size_7, size_15, size_31, size_63, size_127 };

    struct Config {
        Oversampling temperature = Oversampling::x8;
        Oversampling pressure = Oversampling::x4;
        Oversampling humidity = Oversampling::x2;
        Filter filter = Filter::size_3;
        uint16_t heater_temperature_c = 320;
        uint16_t heater_duration_ms = 150;  // Zero disables gas measurements.
    };

    struct Reading {
        float temperature_c;
        float pressure_pa;
        float relative_humidity_percent;
        float gas_resistance_ohms;  // Zero when gas_valid is false.
        bool gas_valid;
    };

    // The borrowed device must be configured for the sensor's I2C address.
    Bme680Driver(Uuid uuid, i2c_master_dev_handle_t device);
    ~Bme680Driver() override;

    // Use from one task at a time. begin resets the sensor and applies the settings.
    esp_err_t begin();
    esp_err_t begin(const Config &config);

    // Triggers one forced-mode measurement and waits for it to complete.
    esp_err_t read_measurement(Reading &reading);

private:
    struct State;
    std::unique_ptr<State> state_;
};

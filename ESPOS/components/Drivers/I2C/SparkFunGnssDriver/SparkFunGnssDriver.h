#pragma once

#include <memory>

#include "I2C/I2cDriver/I2cDriver.h"

class SparkFunGnssDriver final : public I2cDriver {
public:
    static constexpr uint8_t default_address = 0x42;
    static constexpr uint16_t default_response_wait_ms = 1100;

    struct Position {
        int32_t latitude_e7;
        int32_t longitude_e7;
        int32_t altitude_msl_mm;
        uint8_t fix_type;
        uint8_t satellites_used;
        bool fix_valid;
    };

    // The borrowed device must be configured for the receiver's 7-bit address.
    SparkFunGnssDriver(Uuid uuid, i2c_master_dev_handle_t device);
    ~SparkFunGnssDriver() override;

    // Call begin and read_position from the same task, or serialize calls externally.
    esp_err_t begin(uint16_t response_wait_ms = default_response_wait_ms);

    // A received position report can have fix_valid == false.
    esp_err_t read_position(Position &position, uint16_t response_wait_ms = default_response_wait_ms);

private:
    struct State;
    std::unique_ptr<State> state_;
};

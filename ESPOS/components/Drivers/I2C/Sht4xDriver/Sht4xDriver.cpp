#include "Sht4xDriver.h"

#include <algorithm>
#include <array>

#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
struct Command {
    uint8_t code;
    uint16_t wait_ms;
};

// Indexed by Precision and Heater respectively.
constexpr std::array<Command, 3> precision_commands{{{0xFD, 10}, {0xF6, 5}, {0xE0, 2}}};
constexpr std::array<Command, 7> heater_commands{{
    {}, {0x15, 110}, {0x1E, 1100}, {0x24, 110}, {0x2F, 1100}, {0x32, 110}, {0x39, 1100},
}};

void wait_for_sensor(uint32_t milliseconds)
{
    const uint32_t scaled = milliseconds * configTICK_RATE_HZ;
    if (scaled < 1000) {
        esp_rom_delay_us(milliseconds * 1000);
    } else {
        // Round up and allow for the partial tick at the start of the delay.
        vTaskDelay((scaled + 999) / 1000 + 1);
    }
}

uint8_t word_crc(const uint8_t *bytes)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < 2; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit) {
            const bool high_bit = (crc & 0x80) != 0;
            crc <<= 1;
            if (high_bit) {
                crc ^= 0x31;
            }
        }
    }
    return crc;
}
}  // namespace

Sht4xDriver::Sht4xDriver(Uuid uuid, i2c_master_dev_handle_t device)
    : I2cDriver("SHT4x", uuid, device)
{
}

esp_err_t Sht4xDriver::begin()
{
    initialized_ = false;
    esp_err_t result = reset();
    if (result != ESP_OK) {
        return result;
    }
    uint32_t serial;
    result = read_serial(serial);
    initialized_ = result == ESP_OK;
    return result;
}

esp_err_t Sht4xDriver::reset()
{
    constexpr uint8_t soft_reset = 0x94;
    const esp_err_t result = write_byte(soft_reset);
    if (result == ESP_OK) {
        wait_for_sensor(1);
    }
    return result;
}

esp_err_t Sht4xDriver::read_serial(uint32_t &serial)
{
    constexpr uint8_t serial_command = 0x89;
    uint16_t words[2];
    const esp_err_t result = read_words(serial_command, 10, words);
    if (result == ESP_OK) {
        serial = (static_cast<uint32_t>(words[0]) << 16) | words[1];
    }
    return result;
}

esp_err_t Sht4xDriver::read_measurement(Reading &reading, Precision precision, Heater heater)
{
    if (!initialized_) {
        return ESP_ERR_INVALID_STATE;
    }

    const auto precision_index = static_cast<size_t>(precision);
    const auto heater_index = static_cast<size_t>(heater);
    if (precision_index >= precision_commands.size() || heater_index >= heater_commands.size()) {
        return ESP_ERR_INVALID_ARG;
    }
    const Command command = heater == Heater::off ? precision_commands[precision_index]
                                                   : heater_commands[heater_index];
    uint16_t words[2];
    const esp_err_t result = read_words(command.code, command.wait_ms, words);
    if (result != ESP_OK) {
        return result;
    }

    reading = {-45.0F + 175.0F * words[0] / 65535.0F,
               std::clamp(-6.0F + 125.0F * words[1] / 65535.0F, 0.0F, 100.0F)};
    return ESP_OK;
}

esp_err_t Sht4xDriver::read_words(uint8_t command, uint32_t wait_ms, uint16_t (&words)[2])
{
    esp_err_t result = write_byte(command);
    if (result != ESP_OK) {
        return result;
    }
    wait_for_sensor(wait_ms);

    uint8_t reply[6];
    result = read(reply, sizeof(reply));
    if (result != ESP_OK) {
        return result;
    }
    if (word_crc(reply) != reply[2] || word_crc(reply + 3) != reply[5]) {
        return ESP_ERR_INVALID_CRC;
    }

    words[0] = (static_cast<uint16_t>(reply[0]) << 8) | reply[1];
    words[1] = (static_cast<uint16_t>(reply[3]) << 8) | reply[4];
    return ESP_OK;
}

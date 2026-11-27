#include "Bme680Driver.h"

#include <new>

#include "bme68x.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
void delay_us(uint32_t duration_us, void *)
{
    constexpr uint32_t microseconds_per_second = 1'000'000;
    const uint64_t scaled = static_cast<uint64_t>(duration_us) * configTICK_RATE_HZ;
    if (scaled < microseconds_per_second) {
        esp_rom_delay_us(duration_us);
    } else {
        const TickType_t ticks = (scaled + microseconds_per_second - 1) / microseconds_per_second;
        // Account for the partial tick at the start of the delay.
        vTaskDelay(ticks + 1);
    }
}
}  // namespace

struct Bme680Driver::State {
    explicit State(Bme680Driver &driver)
    {
        sensor.intf = BME68X_I2C_INTF;
        sensor.intf_ptr = &driver;
        sensor.amb_temp = 25;
        sensor.delay_us = delay_us;
        sensor.read = [](uint8_t address, uint8_t *data, uint32_t size, void *context) {
            return static_cast<Bme680Driver *>(context)->read_register(address, data, size);
        };
        sensor.write = [](uint8_t address, const uint8_t *data, uint32_t size, void *context) {
            // Bosch supplies any subsequent register address/value pairs in data.
            return static_cast<Bme680Driver *>(context)->write_register(address, data, size);
        };
    }

    esp_err_t error(int8_t status) const
    {
        switch (status) {
        case BME68X_OK: return ESP_OK;
        case BME68X_E_COM_FAIL: return sensor.intf_rslt;
        case BME68X_E_DEV_NOT_FOUND: return ESP_ERR_NOT_FOUND;
        case BME68X_W_NO_NEW_DATA: return ESP_ERR_TIMEOUT;
        default: return ESP_FAIL;
        }
    }

    bme68x_dev sensor{};
    bme68x_conf settings{};
    bme68x_heatr_conf heater{};
};

Bme680Driver::Bme680Driver(Uuid uuid, i2c_master_dev_handle_t device)
    : I2cDriver("BME680", uuid, device)
{
}

Bme680Driver::~Bme680Driver() = default;

esp_err_t Bme680Driver::begin()
{
    return begin(Config{});
}

esp_err_t Bme680Driver::begin(const Config &config)
{
    const uint8_t temperature = static_cast<uint8_t>(config.temperature);
    const uint8_t pressure = static_cast<uint8_t>(config.pressure);
    const uint8_t humidity = static_cast<uint8_t>(config.humidity);
    const uint8_t filter = static_cast<uint8_t>(config.filter);
    if (temperature < BME68X_OS_1X || temperature > BME68X_OS_16X ||
        pressure < BME68X_OS_1X || pressure > BME68X_OS_16X ||
        humidity < BME68X_OS_1X || humidity > BME68X_OS_16X ||
        filter > BME68X_FILTER_SIZE_127 || config.heater_duration_ms > 4032 ||
        (config.heater_duration_ms != 0 &&
         (config.heater_temperature_c < 200 || config.heater_temperature_c > 400))) {
        return ESP_ERR_INVALID_ARG;
    }

    auto state = std::unique_ptr<State>(new (std::nothrow) State(*this));
    if (!state) {
        return ESP_ERR_NO_MEM;
    }

    // Other sensors share these addresses. Verify the chip before resetting it.
    uint8_t chip_id = 0;
    esp_err_t result = read_register(BME68X_REG_CHIP_ID, chip_id);
    if (result != ESP_OK) {
        return result;
    }
    if (chip_id != BME68X_CHIP_ID) {
        return ESP_ERR_NOT_FOUND;
    }

    state_.reset();  // A reset can invalidate previously applied settings.
    result = state->error(bme68x_init(&state->sensor));
    if (result != ESP_OK) {
        return result;
    }

    state->settings.os_temp = temperature;
    state->settings.os_pres = pressure;
    state->settings.os_hum = humidity;
    state->settings.filter = filter;
    state->settings.odr = BME68X_ODR_NONE;
    result = state->error(bme68x_set_conf(&state->settings, &state->sensor));
    if (result != ESP_OK) {
        return result;
    }

    state->heater.enable = config.heater_duration_ms ? BME68X_ENABLE : BME68X_DISABLE;
    state->heater.heatr_temp = config.heater_temperature_c;
    state->heater.heatr_dur = config.heater_duration_ms;
    result = state->error(bme68x_set_heatr_conf(BME68X_FORCED_MODE, &state->heater, &state->sensor));
    if (result != ESP_OK) {
        return result;
    }

    state_ = std::move(state);
    return ESP_OK;
}

esp_err_t Bme680Driver::read_measurement(Reading &reading)
{
    if (!state_) {
        return ESP_ERR_INVALID_STATE;
    }

    auto &state = *state_;
    esp_err_t result = state.error(bme68x_set_op_mode(BME68X_FORCED_MODE, &state.sensor));
    if (result != ESP_OK) {
        return result;
    }

    const uint32_t measurement_us = bme68x_get_meas_dur(BME68X_FORCED_MODE, &state.settings, &state.sensor);
    delay_us(measurement_us + state.heater.heatr_dur * 1000U, nullptr);

    bme68x_data data{};
    uint8_t fields = 0;
    result = state.error(bme68x_get_data(BME68X_FORCED_MODE, &data, &fields, &state.sensor));
    if (result != ESP_OK) {
        return result;
    }
    if (fields == 0) {
        return ESP_ERR_TIMEOUT;
    }

    constexpr uint8_t gas_status = BME68X_GASM_VALID_MSK | BME68X_HEAT_STAB_MSK;
    const bool gas_valid = state.heater.enable == BME68X_ENABLE && (data.status & gas_status) == gas_status;
    reading = {data.temperature, data.pressure, data.humidity,
               gas_valid ? data.gas_resistance : 0.0F, gas_valid};
    return ESP_OK;
}

#include "SparkFunGnssDriver.h"

#include <new>

#include "u-blox_GNSS.h"

namespace {
class GnssI2cBus final : public SparkFun_UBLOX_GNSS::GNSSDeviceBus {
public:
    explicit GnssI2cBus(I2cDriver &driver) : driver_(driver) {}

    bool ping() override
    {
        last_error = driver_.probe();
        return last_error == ESP_OK;
    }

    uint16_t available() override
    {
        constexpr uint8_t byte_count_register = 0xFD;
        uint8_t count[2];
        last_error = driver_.read_register(byte_count_register, count, sizeof(count));
        return last_error == ESP_OK ? (static_cast<uint16_t>(count[0]) << 8) | count[1] : 0;
    }

    uint8_t writeBytes(uint8_t *data, uint8_t length) override
    {
        last_error = driver_.write(data, length);
        return last_error == ESP_OK ? length : 0;
    }

    uint8_t readBytes(uint8_t *data, uint8_t length) override
    {
        // Reading the count advances the receiver's register pointer to its data stream.
        last_error = driver_.read(data, length);
        return last_error == ESP_OK ? length : 0;
    }

    // The upstream interface also includes SPI full-duplex operations.
    uint8_t writeReadBytes(const uint8_t *, uint8_t *, uint8_t) override { return 0; }
    void startWriteReadByte() override {}
    void writeReadByte(const uint8_t *, uint8_t *) override {}
    void writeReadByte(uint8_t, uint8_t *) override {}
    void endWriteReadByte() override {}

    esp_err_t last_error = ESP_OK;

private:
    I2cDriver &driver_;
};

class GnssReceiver final : public DevUBLOXGNSS {
public:
    bool begin(GnssI2cBus &bus, uint16_t response_wait_ms)
    {
        setCommunicationBus(bus);
        if (init(response_wait_ms, false)) {
            return true;
        }
        // Older receivers may support NAV-PVT polling without supporting CFG-VALGET.
        return bus.last_error == ESP_OK && getNAVPVT(response_wait_ms);
    }
};
}  // namespace

struct SparkFunGnssDriver::State {
    explicit State(I2cDriver &driver) : bus(driver) {}

    GnssI2cBus bus;
    GnssReceiver receiver;
};

SparkFunGnssDriver::SparkFunGnssDriver(Uuid uuid, i2c_master_dev_handle_t device)
    : I2cDriver("SparkFun u-blox GNSS", uuid, device)
{
}

SparkFunGnssDriver::~SparkFunGnssDriver() = default;

esp_err_t SparkFunGnssDriver::begin(uint16_t response_wait_ms)
{
    if (state_) {
        return ESP_OK;
    }
    if (response_wait_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    auto state = std::unique_ptr<State>(new (std::nothrow) State(*this));
    if (!state) {
        return ESP_ERR_NO_MEM;
    }

    if (!state->receiver.begin(state->bus, response_wait_ms)) {
        const esp_err_t error = state->bus.last_error;
        return error == ESP_OK ? ESP_ERR_NOT_FOUND : error;
    }

    state_ = std::move(state);
    return ESP_OK;
}

esp_err_t SparkFunGnssDriver::read_position(Position &position, uint16_t response_wait_ms)
{
    if (!state_) {
        return ESP_ERR_INVALID_STATE;
    }
    if (response_wait_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    auto &receiver = state_->receiver;
    state_->bus.last_error = ESP_OK;
    if (!receiver.getNAVPVT(response_wait_ms)) {
        const esp_err_t error = state_->bus.last_error;
        return error == ESP_OK ? ESP_ERR_TIMEOUT : error;
    }

    const uint8_t fix_type = receiver.getFixType();
    position = {receiver.getLatitude(), receiver.getLongitude(), receiver.getAltitudeMSL(),
                fix_type, receiver.getSIV(),
                receiver.getGnssFixOk() && !receiver.getInvalidLlh() &&
                    fix_type >= 2 && fix_type <= 4};
    return ESP_OK;
}

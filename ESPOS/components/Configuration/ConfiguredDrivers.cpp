#include "ConfigurationRuntime.h"

#include <mutex>
#include <string>
#include <vector>

namespace {
struct Entry {
    std::string id;
    std::unique_ptr<Driver> driver;
};

struct ConfigurationState {
    std::mutex mutex;
    std::vector<Entry> entries;
    DriverManager registry;
};

ConfigurationState &configuration_state()
{
    static ConfigurationState state;
    return state;
}
}  // namespace

namespace espos {
DriverManager &driver_manager()
{
    return configuration_state().registry;
}

Driver *driver_by_id(std::string_view id)
{
    auto &state = configuration_state();
    std::lock_guard<std::mutex> lock(state.mutex);
    for (const auto &entry : state.entries) {
        if (entry.id == id) {
            return entry.driver.get();
        }
    }
    return nullptr;
}

namespace detail {
I2cBus create_i2c_bus(const char *id, int sda, int scl, uint32_t frequency, bool pullups)
{
    i2c_master_bus_config_t config{};
    config.i2c_port = -1;
    config.sda_io_num = static_cast<gpio_num_t>(sda);
    config.scl_io_num = static_cast<gpio_num_t>(scl);
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = pullups;

    I2cBus bus{nullptr, frequency};
    const esp_err_t result = i2c_new_master_bus(&config, &bus.handle);
    if (result != ESP_OK) {
        ESP_LOGW("config", "Cannot initialize I2C bus %s: %s", id, esp_err_to_name(result));
    }
    return bus;
}

bool register_driver(const char *id, std::unique_ptr<Driver> driver)
{
    auto &state = configuration_state();
    std::lock_guard<std::mutex> lock(state.mutex);
    for (const auto &entry : state.entries) {
        if (entry.id == id) {
            return false;
        }
    }

    state.entries.push_back({id, std::move(driver)});
    if (!state.registry.register_driver(*state.entries.back().driver)) {
        state.entries.pop_back();
        return false;
    }
    return true;
}
}  // namespace detail
}  // namespace espos

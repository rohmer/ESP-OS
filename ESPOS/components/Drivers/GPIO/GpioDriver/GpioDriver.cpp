#include "GpioDriver.h"
#include "PinOwnership.h"

#include <atomic>
#include <cstdlib>
#include <cstdint>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
struct CallbackSlot {
    portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    gpio_isr_t callback = nullptr;
    void* context = nullptr;
    unsigned active = 0;
};

// ISR metadata never depends on the allocation or lifetime of a C++ object.
DRAM_ATTR CallbackSlot callbacks[SOC_GPIO_PIN_COUNT];
std::atomic<const void*> owners[SOC_GPIO_PIN_COUNT]{};

void IRAM_ATTR dispatch_interrupt(void* argument)
{
    auto& slot = *static_cast<CallbackSlot*>(argument);
    portENTER_CRITICAL_ISR(&slot.lock);
    const auto callback = slot.callback;
    void* const context = slot.context;
    if (callback) ++slot.active;
    portEXIT_CRITICAL_ISR(&slot.lock);
    if (!callback) return;
    callback(context);
    portENTER_CRITICAL_ISR(&slot.lock);
    --slot.active;
    portEXIT_CRITICAL_ISR(&slot.lock);
}

void clear_callback(CallbackSlot& slot)
{
    portENTER_CRITICAL(&slot.lock);
    slot.callback = nullptr;
    slot.context = nullptr;
    portEXIT_CRITICAL(&slot.lock);
    for (;;) {
        portENTER_CRITICAL(&slot.lock);
        const bool finished = slot.active == 0;
        portEXIT_CRITICAL(&slot.lock);
        if (finished) return;
        vTaskDelay(1);
    }
}

bool has_input(gpio_mode_t mode) { return (mode & GPIO_MODE_DEF_INPUT) != 0; }
bool has_output(gpio_mode_t mode) { return (mode & GPIO_MODE_DEF_OUTPUT) != 0; }
bool valid_mode(gpio_mode_t mode)
{
    return mode == GPIO_MODE_INPUT || mode == GPIO_MODE_OUTPUT ||
           mode == GPIO_MODE_OUTPUT_OD || mode == GPIO_MODE_INPUT_OUTPUT ||
           mode == GPIO_MODE_INPUT_OUTPUT_OD;
}
} // namespace

namespace espos::drivers::detail {
bool reserve_gpio(gpio_num_t pin, const void* owner) noexcept
{
    if (!owner || !GPIO_IS_VALID_GPIO(pin)) return false;
    const void* expected = nullptr;
    return owners[pin].compare_exchange_strong(expected, owner);
}
void release_gpio(gpio_num_t pin, const void* owner) noexcept
{
    if (!GPIO_IS_VALID_GPIO(pin)) return;
    const void* expected = owner;
    (void)owners[pin].compare_exchange_strong(expected, nullptr);
}
} // namespace espos::drivers::detail

namespace espos::drivers {
GpioDriver::~GpioDriver() noexcept
{
    if (close() != ESP_OK && is_open()) std::abort();
}

esp_err_t GpioDriver::open(const Config& config)
{
    if (is_open()) return ESP_ERR_INVALID_STATE;
    if (!GPIO_IS_VALID_GPIO(config.pin) || static_cast<int>(config.pin) >= 64 ||
        !valid_mode(config.mode) ||
        (has_output(config.mode) && (!GPIO_IS_VALID_OUTPUT_GPIO(config.pin) ||
          config.drive < GPIO_DRIVE_CAP_0 || config.drive >= GPIO_DRIVE_CAP_MAX)))
        return ESP_ERR_INVALID_ARG;
#if CONFIG_IDF_TARGET_ESP32
    // Classic ESP32 GPIO34..39 have no integrated pulls.
    if (!GPIO_IS_VALID_OUTPUT_GPIO(config.pin) && (config.pull_up || config.pull_down))
        return ESP_ERR_INVALID_ARG;
#endif
    if (!detail::reserve_gpio(config.pin, this)) return ESP_ERR_INVALID_STATE;
    config_ = config;
    recovery_ = true;
    esp_err_t result = ESP_OK;
    // Preload the latch before output enable to avoid a startup pulse.
    if (has_output(config.mode)) {
        result = gpio_set_level(config.pin, config.initial_high ? 1U : 0U);
        if (result == ESP_OK) result = gpio_set_drive_capability(config.pin, config.drive);
    }
    if (result == ESP_OK) {
        gpio_config_t native{};
        native.pin_bit_mask = std::uint64_t{1} << config.pin;
        native.mode = config.mode;
        native.pull_up_en = config.pull_up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
        native.pull_down_en = config.pull_down ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
        native.intr_type = GPIO_INTR_DISABLE;
        result = gpio_config(&native);
    }
    if (result == ESP_OK) recovery_ = false;
    else (void)close(); // Keep original error; failed rollback remains inspectable.
    return result;
}

esp_err_t GpioDriver::close()
{
    if (!is_open()) return ESP_OK;
    const auto interrupt_result = unregister_interrupt();
    if (interrupt_result != ESP_OK) { recovery_ = true; return interrupt_result; }
    const auto result = gpio_reset_pin(config_.pin);
    if (result != ESP_OK) { recovery_ = true; return result; }
    detail::release_gpio(config_.pin, this);
    config_ = {};
    recovery_ = false;
    return ESP_OK;
}

esp_err_t GpioDriver::write(bool high)
{
    if (!is_open() || recovery_ || !has_output(config_.mode)) return ESP_ERR_INVALID_STATE;
    return gpio_set_level(config_.pin, high ? 1U : 0U);
}

esp_err_t GpioDriver::read(bool& high) const
{
    if (!is_open() || recovery_ || !has_input(config_.mode)) return ESP_ERR_INVALID_STATE;
    high = gpio_get_level(config_.pin) != 0;
    return ESP_OK;
}

esp_err_t GpioDriver::install_isr_service(int allocation_flags)
{
    return gpio_install_isr_service(allocation_flags);
}

esp_err_t GpioDriver::register_interrupt(gpio_int_type_t trigger, gpio_isr_t handler, void* context)
{
    if (!is_open() || recovery_ || !has_input(config_.mode) || interrupt_registered_)
        return ESP_ERR_INVALID_STATE;
    if (!handler || trigger <= GPIO_INTR_DISABLE || trigger >= GPIO_INTR_MAX)
        return ESP_ERR_INVALID_ARG;
    auto result = gpio_set_intr_type(config_.pin, trigger);
    if (result != ESP_OK) return result;
    auto& slot = callbacks[config_.pin];
    portENTER_CRITICAL(&slot.lock);
    slot.callback = handler;
    slot.context = context;
    portEXIT_CRITICAL(&slot.lock);
    result = gpio_isr_handler_add(config_.pin, dispatch_interrupt, &slot);
    if (result != ESP_OK) {
        clear_callback(slot);
        (void)gpio_set_intr_type(config_.pin, GPIO_INTR_DISABLE);
        return result;
    }
    interrupt_registered_ = true;
    return ESP_OK;
}

esp_err_t GpioDriver::unregister_interrupt()
{
    if (!is_open()) return ESP_ERR_INVALID_STATE;
    if (!interrupt_registered_) return ESP_OK;
    const auto result = gpio_isr_handler_remove(config_.pin);
    if (result != ESP_OK) return result;
    clear_callback(callbacks[config_.pin]);
    interrupt_registered_ = false;
    return gpio_set_intr_type(config_.pin, GPIO_INTR_DISABLE);
}
} // namespace espos::drivers

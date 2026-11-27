#pragma once

#include "driver/gpio.h"

namespace espos::drivers {

/** One exclusively owned GPIO. No wrapper-owned dynamic allocations.
 * All methods require task context and external serialization for this object.
 * Direct SDK/peripheral use of the same pin is prohibited while open.
 */
class GpioDriver final {
public:
    struct Config {
        gpio_num_t pin = GPIO_NUM_NC;
        gpio_mode_t mode = GPIO_MODE_INPUT;
        bool pull_up = false;
        bool pull_down = false;
        gpio_drive_cap_t drive = GPIO_DRIVE_CAP_DEFAULT;
        bool initial_high = false;
    };

    GpioDriver() noexcept = default;
    // Fails fast if a live resource cannot be closed. Use close() explicitly
    // to inspect and retry an SDK shutdown failure before destroying the object.
    ~GpioDriver() noexcept;
    GpioDriver(const GpioDriver&) = delete;
    GpioDriver& operator=(const GpioDriver&) = delete;
    GpioDriver(GpioDriver&&) = delete;
    GpioDriver& operator=(GpioDriver&&) = delete;

    static constexpr bool supported() noexcept { return true; }
    esp_err_t open(const Config& config);
    // Idempotent; removes/waits for callbacks, then resets the pad. A failure
    // retains the pin reservation for close() retry, never hands it to a peer.
    esp_err_t close();
    esp_err_t write(bool high);
    esp_err_t read(bool& high) const;

    // Install once at application startup, or use an already installed SDK
    // service. Returns the SDK result unchanged, including INVALID_STATE when
    // already installed. The wrapper NEVER uninstalls the shared ISR service.
    static esp_err_t install_isr_service(int allocation_flags = 0);
    // Requires an input mode and installed ISR service. Handler runs in ISR
    // context. Its context remains borrowed until unregister/close succeeds.
    // Explicitly unregister before replacing a callback. No ISR may call these
    // task-context methods or wait for unregister/close to finish.
    esp_err_t register_interrupt(gpio_int_type_t trigger, gpio_isr_t handler,
                                 void* context = nullptr);
    // Disables/removes the handler and waits for an in-flight callback on the
    // other core. Application callbacks must return promptly.
    esp_err_t unregister_interrupt();

    bool is_open() const noexcept { return config_.pin != GPIO_NUM_NC; }
    bool needs_recovery() const noexcept { return recovery_; }
    bool interrupt_registered() const noexcept { return interrupt_registered_; }
    gpio_num_t pin() const noexcept { return config_.pin; }

private:
    Config config_{};
    bool interrupt_registered_ = false;
    bool recovery_ = false;
};

} // namespace espos::drivers

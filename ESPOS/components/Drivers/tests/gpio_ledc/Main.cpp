#include "GPIO/GpioDriver/GpioDriver.h"
#include "LEDC/LedcDriver/LedcDriver.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <type_traits>
#ifdef _WIN32
#include <crtdbg.h>
#include <windows.h>
#endif

using Gpio = espos::drivers::GpioDriver;
using Pwm = espos::drivers::LedcDriver;
static unsigned checks = 0;
#define CHECK(value) do { ++checks; if (!(value)) { std::fprintf(stderr, "CHECK line %d: %s\n", __LINE__, #value); std::abort(); } } while(false)

namespace fake {
struct Pin {
    bool configured = false;
    unsigned level = 0;
    gpio_drive_cap_t drive = GPIO_DRIVE_CAP_DEFAULT;
    gpio_config_t config{};
    gpio_int_type_t trigger = GPIO_INTR_DISABLE;
    gpio_isr_t handler = nullptr;
    void* context = nullptr;
};
Pin pins[SOC_GPIO_PIN_COUNT]{};
unsigned config_calls = 0, reset_calls = 0, level_calls = 0, drive_calls = 0;
unsigned install_calls = 0, remove_calls = 0, add_calls = 0, operation = 0;
unsigned level_order = 0, drive_order = 0, config_order = 0;
int allocation_flags = 0;
bool isr_installed = false;
esp_err_t config_error = ESP_OK, reset_error = ESP_OK, level_error = ESP_OK,
          drive_error = ESP_OK, add_error = ESP_OK, remove_error = ESP_OK,
          trigger_error = ESP_OK;
std::atomic<unsigned> delay_calls{0};
#if SOC_LEDC_SUPPORTED
struct Timer { bool configured = false, paused = false; ledc_timer_config_t config{}; };
struct Channel { bool configured = false, running = false; ledc_channel_config_t config{}; std::uint32_t idle = 0; };
Timer timers[LEDC_SPEED_MODE_MAX][SOC_LEDC_TIMER_NUM]{};
Channel channels[LEDC_SPEED_MODE_MAX][SOC_LEDC_CHANNEL_NUM]{};
esp_err_t timer_error = ESP_OK, channel_error = ESP_OK, stop_error = ESP_OK,
          pause_error = ESP_OK, timer_delete_error = ESP_OK, channel_delete_error = ESP_OK,
          duty_error = ESP_OK, frequency_error = ESP_OK;
bool timer_partial_failure = false, channel_partial_failure = false;
bool duty_read_error = false, frequency_read_error = false, group_present = false;
unsigned timer_calls = 0, channel_calls = 0, timer_deletes = 0, channel_deletes = 0,
         stop_calls = 0, pause_calls = 0, duty_calls = 0, frequency_calls = 0;
unsigned channel_delete_order = 0, timer_delete_order = 0;
#endif
}

void vTaskDelay(unsigned) { ++fake::delay_calls; std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
esp_err_t gpio_config(const gpio_config_t* config)
{
    ++fake::config_calls; fake::config_order = ++fake::operation;
    if (fake::config_error != ESP_OK) return fake::config_error;
    for (unsigned i = 0; i < SOC_GPIO_PIN_COUNT; ++i) if (config->pin_bit_mask & (std::uint64_t{1} << i)) {
        fake::pins[i].configured = true; fake::pins[i].config = *config;
    }
    return ESP_OK;
}
esp_err_t gpio_set_level(gpio_num_t pin, std::uint32_t level)
{
    ++fake::level_calls; fake::level_order = ++fake::operation;
    if (fake::level_error != ESP_OK) return fake::level_error;
    fake::pins[pin].level = level;
    return ESP_OK;
}
int gpio_get_level(gpio_num_t pin) { return static_cast<int>(fake::pins[pin].level); }
esp_err_t gpio_set_drive_capability(gpio_num_t pin, gpio_drive_cap_t drive)
{
    ++fake::drive_calls; fake::drive_order = ++fake::operation;
    if (fake::drive_error != ESP_OK) return fake::drive_error;
    fake::pins[pin].drive = drive;
    return ESP_OK;
}
esp_err_t gpio_reset_pin(gpio_num_t pin)
{
    ++fake::reset_calls;
    if (fake::reset_error != ESP_OK) return fake::reset_error;
    fake::pins[pin].configured = false;
    return ESP_OK;
}
esp_err_t gpio_install_isr_service(int flags)
{
    ++fake::install_calls; fake::allocation_flags = flags;
    if (fake::isr_installed) return ESP_ERR_INVALID_STATE;
    fake::isr_installed = true; return ESP_OK;
}
esp_err_t gpio_set_intr_type(gpio_num_t pin, gpio_int_type_t trigger)
{
    if (fake::trigger_error != ESP_OK) return fake::trigger_error;
    fake::pins[pin].trigger = trigger;
    return ESP_OK;
}
esp_err_t gpio_isr_handler_add(gpio_num_t pin, gpio_isr_t handler, void* context)
{
    ++fake::add_calls;
    if (fake::add_error != ESP_OK) return fake::add_error;
    if (!fake::isr_installed) return ESP_ERR_INVALID_STATE;
    fake::pins[pin].handler = handler; fake::pins[pin].context = context;
    return ESP_OK;
}
esp_err_t gpio_isr_handler_remove(gpio_num_t pin)
{
    ++fake::remove_calls;
    if (fake::remove_error != ESP_OK) return fake::remove_error;
    fake::pins[pin].handler = nullptr; fake::pins[pin].context = nullptr;
    return ESP_OK;
}

#if SOC_LEDC_SUPPORTED
esp_err_t ledc_timer_config(const ledc_timer_config_t* config)
{
    auto& timer = fake::timers[config->speed_mode][config->timer_num];
    if (config->deconfigure) {
        ++fake::timer_deletes; fake::timer_delete_order = ++fake::operation;
        if (fake::timer_delete_error != ESP_OK) return fake::timer_delete_error;
        if (!timer.configured || !timer.paused) return ESP_ERR_INVALID_STATE;
        timer.configured = false; return ESP_OK;
    }
    ++fake::timer_calls;
    if (fake::timer_error != ESP_OK && !fake::timer_partial_failure) return fake::timer_error;
    fake::group_present = timer.configured = true;
    timer.paused = false; timer.config = *config;
    return fake::timer_error;
}
esp_err_t ledc_channel_config(const ledc_channel_config_t* config)
{
    auto& channel = fake::channels[config->speed_mode][config->channel];
    if (config->deconfigure) {
        ++fake::channel_deletes; fake::channel_delete_order = ++fake::operation;
        if (fake::channel_delete_error != ESP_OK) return fake::channel_delete_error;
        if (!fake::group_present) return ESP_ERR_INVALID_STATE;
        channel.configured = channel.running = false;
        return ESP_OK;
    }
    ++fake::channel_calls;
    if (fake::channel_error != ESP_OK && !fake::channel_partial_failure) return fake::channel_error;
    channel.config = *config; channel.configured = channel.running = true;
    return fake::channel_error;
}
esp_err_t ledc_stop(ledc_mode_t mode, ledc_channel_t index, std::uint32_t idle)
{
    ++fake::stop_calls;
    if (fake::stop_error != ESP_OK) return fake::stop_error;
    fake::channels[mode][index].running = false;
    fake::channels[mode][index].idle = idle;
    return ESP_OK;
}
esp_err_t ledc_timer_pause(ledc_mode_t mode, ledc_timer_t index)
{
    ++fake::pause_calls;
    if (fake::pause_error != ESP_OK) return fake::pause_error;
    if (!fake::group_present) return ESP_ERR_INVALID_STATE;
    fake::timers[mode][index].paused = true;
    return ESP_OK;
}
esp_err_t ledc_set_duty_and_update(ledc_mode_t mode, ledc_channel_t index, std::uint32_t duty, std::uint32_t hpoint)
{
    ++fake::duty_calls;
    if (fake::duty_error != ESP_OK) return fake::duty_error;
    fake::channels[mode][index].config.duty = duty;
    fake::channels[mode][index].config.hpoint = static_cast<int>(hpoint);
    fake::channels[mode][index].running = true;
    return ESP_OK;
}
std::uint32_t ledc_get_duty(ledc_mode_t mode, ledc_channel_t index)
{
    return fake::duty_read_error ? LEDC_ERR_DUTY : fake::channels[mode][index].config.duty;
}
esp_err_t ledc_set_freq(ledc_mode_t mode, ledc_timer_t index, std::uint32_t frequency)
{
    ++fake::frequency_calls;
    if (fake::frequency_error != ESP_OK) return fake::frequency_error;
    fake::timers[mode][index].config.freq_hz = frequency;
    return ESP_OK;
}
std::uint32_t ledc_get_freq(ledc_mode_t mode, ledc_timer_t index)
{
    return fake::frequency_read_error ? 0U : fake::timers[mode][index].config.freq_hz;
}
#endif

Gpio::Config gpio_config(gpio_num_t pin = GPIO_NUM_4, gpio_mode_t mode = GPIO_MODE_INPUT_OUTPUT)
{
    Gpio::Config config;
    config.pin = pin; config.mode = mode;
    return config;
}
Pwm::Config pwm_config(gpio_num_t pin = GPIO_NUM_5)
{
    Pwm::Config config; config.pin = pin; return config;
}

void gpio_lifecycle()
{
    Gpio pin;
    bool level = true;
    CHECK(pin.close() == ESP_OK && !pin.is_open());
    CHECK(pin.read(level) == ESP_ERR_INVALID_STATE && level);
    CHECK(pin.write(true) == ESP_ERR_INVALID_STATE);
    auto config = gpio_config(); config.initial_high = true; config.pull_up = true;
    config.pull_down = true; config.drive = GPIO_DRIVE_CAP_3;
    CHECK(pin.open(config) == ESP_OK && pin.is_open() && !pin.needs_recovery());
    CHECK(pin.pin() == GPIO_NUM_4);
    CHECK(fake::level_order < fake::drive_order && fake::drive_order < fake::config_order);
    CHECK(fake::pins[4].level == 1 && fake::pins[4].drive == GPIO_DRIVE_CAP_3);
    CHECK(fake::pins[4].config.pin_bit_mask == (std::uint64_t{1} << 4));
    CHECK(fake::pins[4].config.mode == GPIO_MODE_INPUT_OUTPUT);
    CHECK(fake::pins[4].config.pull_up_en == GPIO_PULLUP_ENABLE);
    CHECK(fake::pins[4].config.pull_down_en == GPIO_PULLDOWN_ENABLE);
    CHECK(fake::pins[4].config.intr_type == GPIO_INTR_DISABLE);
    CHECK(pin.open(config) == ESP_ERR_INVALID_STATE);
    CHECK(pin.read(level) == ESP_OK && level);
    CHECK(pin.write(false) == ESP_OK && fake::pins[4].level == 0);
    CHECK(pin.close() == ESP_OK && !pin.is_open());
    CHECK(!fake::pins[4].configured && fake::reset_calls == 1);
    CHECK(pin.close() == ESP_OK && fake::reset_calls == 1);
    config.mode = GPIO_MODE_OUTPUT_OD;
    CHECK(pin.open(config) == ESP_OK);
    CHECK(pin.read(level) == ESP_ERR_INVALID_STATE);
    CHECK(pin.close() == ESP_OK);
    config.mode = GPIO_MODE_INPUT;
    CHECK(pin.open(config) == ESP_OK);
    CHECK(pin.write(true) == ESP_ERR_INVALID_STATE);
}

void gpio_validation()
{
    Gpio pin;
    CHECK(pin.open(Gpio::Config{}) == ESP_ERR_INVALID_ARG);
    auto config = gpio_config(GPIO_NUM_24);
    CHECK(pin.open(config) == ESP_ERR_INVALID_ARG);
    config.pin = static_cast<gpio_num_t>(200);
    CHECK(pin.open(config) == ESP_ERR_INVALID_ARG);
    config = gpio_config(); config.mode = GPIO_MODE_DISABLE;
    CHECK(pin.open(config) == ESP_ERR_INVALID_ARG);
    config = gpio_config(); config.drive = GPIO_DRIVE_CAP_MAX;
    CHECK(pin.open(config) == ESP_ERR_INVALID_ARG);
#if CONFIG_IDF_TARGET_ESP32
    config = gpio_config(GPIO_NUM_34, GPIO_MODE_OUTPUT);
    CHECK(pin.open(config) == ESP_ERR_INVALID_ARG);
    config.mode = GPIO_MODE_INPUT; config.pull_up = true;
    CHECK(pin.open(config) == ESP_ERR_INVALID_ARG);
    config.pull_up = false;
    CHECK(pin.open(config) == ESP_OK);
#else
    // GPIO46 is NOT input-only on ESP32-S3. SDK capability masks decide.
    config = gpio_config(GPIO_NUM_46, GPIO_MODE_OUTPUT);
    CHECK(pin.open(config) == ESP_OK);
#endif
}

void gpio_ownership()
{
    Gpio first, second;
    const auto config = gpio_config();
    CHECK(first.open(config) == ESP_OK);
    CHECK(second.open(config) == ESP_ERR_INVALID_STATE && !second.is_open());
    fake::reset_error = ESP_FAIL;
    CHECK(first.close() == ESP_FAIL && first.is_open() && first.needs_recovery());
    CHECK(second.open(config) == ESP_ERR_INVALID_STATE);
    CHECK(first.write(true) == ESP_ERR_INVALID_STATE);
    fake::reset_error = ESP_OK;
    CHECK(first.close() == ESP_OK);
    CHECK(second.open(config) == ESP_OK);
}

void gpio_rollback()
{
    Gpio pin, contender;
    const auto config = gpio_config();
    fake::level_error = ESP_FAIL;
    CHECK(pin.open(config) == ESP_FAIL && !pin.is_open());
    CHECK(fake::config_calls == 0 && fake::reset_calls == 1);
    fake::level_error = ESP_OK; fake::drive_error = ESP_FAIL;
    CHECK(pin.open(config) == ESP_FAIL && !pin.is_open());
    CHECK(fake::config_calls == 0);
    fake::drive_error = ESP_OK; fake::config_error = ESP_FAIL; fake::reset_error = ESP_ERR_NO_MEM;
    CHECK(pin.open(config) == ESP_FAIL && pin.is_open() && pin.needs_recovery());
    CHECK(contender.open(config) == ESP_ERR_INVALID_STATE);
    fake::reset_error = ESP_OK; fake::config_error = ESP_OK;
    CHECK(pin.close() == ESP_OK);
    CHECK(contender.open(config) == ESP_OK);
}

void counted_callback(void* value) { ++*static_cast<unsigned*>(value); }

void gpio_interrupts()
{
    Gpio pin;
    unsigned counter = 0;
    CHECK(pin.open(gpio_config()) == ESP_OK);
    CHECK(pin.register_interrupt(GPIO_INTR_ANYEDGE, counted_callback, &counter) == ESP_ERR_INVALID_STATE);
    CHECK(!pin.interrupt_registered());
    CHECK(fake::pins[4].trigger == GPIO_INTR_DISABLE);
    CHECK(Gpio::install_isr_service(123) == ESP_OK && fake::allocation_flags == 123);
    CHECK(Gpio::install_isr_service() == ESP_ERR_INVALID_STATE);
    CHECK(pin.register_interrupt(GPIO_INTR_DISABLE, counted_callback) == ESP_ERR_INVALID_ARG);
    CHECK(pin.register_interrupt(GPIO_INTR_POSEDGE, nullptr) == ESP_ERR_INVALID_ARG);
    CHECK(pin.register_interrupt(GPIO_INTR_ANYEDGE, counted_callback, &counter) == ESP_OK);
    fake::pins[4].handler(fake::pins[4].context);
    CHECK(counter == 1 && pin.interrupt_registered());
    CHECK(pin.register_interrupt(GPIO_INTR_ANYEDGE, counted_callback, &counter) == ESP_ERR_INVALID_STATE);
    fake::remove_error = ESP_FAIL;
    CHECK(pin.close() == ESP_FAIL && pin.is_open() && pin.interrupt_registered());
    fake::pins[4].handler(fake::pins[4].context);
    CHECK(counter == 2);
    fake::remove_error = ESP_OK;
    CHECK(pin.close() == ESP_OK && !pin.interrupt_registered());
    CHECK(fake::pins[4].handler == nullptr && fake::isr_installed);
    CHECK(fake::pins[4].trigger == GPIO_INTR_DISABLE);
}

struct BlockingCallback { std::atomic<bool> entered{false}, release{false}; };
void blocking_callback(void* argument)
{
    auto& state = *static_cast<BlockingCallback*>(argument);
    state.entered = true;
    while (!state.release.load()) std::this_thread::yield();
}
void gpio_cross_core_drain()
{
    Gpio pin; BlockingCallback state;
    CHECK(Gpio::install_isr_service() == ESP_OK);
    CHECK(pin.open(gpio_config()) == ESP_OK);
    CHECK(pin.register_interrupt(GPIO_INTR_POSEDGE, blocking_callback, &state) == ESP_OK);
    const auto handler = fake::pins[4].handler; void* const argument = fake::pins[4].context;
    std::thread isr([&] { handler(argument); });
    while (!state.entered.load()) std::this_thread::yield();
    std::atomic<bool> closed{false};
    esp_err_t result = ESP_FAIL;
    std::thread closer([&] { result = pin.close(); closed = true; });
    while (!fake::delay_calls.load() && !closed.load()) std::this_thread::yield();
    CHECK(!closed.load());
    state.release = true;
    isr.join(); closer.join();
    CHECK(result == ESP_OK && closed.load() && !pin.is_open());
    // Even a stale captured trampoline cannot call released application data.
    handler(argument);
}

#if SOC_LEDC_SUPPORTED
void pwm_lifecycle()
{
    Pwm pwm; std::uint32_t value = 123;
    CHECK(pwm.close() == ESP_OK);
    CHECK(pwm.set_duty(1) == ESP_ERR_INVALID_STATE);
    CHECK(pwm.get_duty(value) == ESP_ERR_INVALID_STATE && value == 123);
    auto config = pwm_config(); config.initial_duty = 333; config.hpoint = 12;
    CHECK(pwm.open(config) == ESP_OK && pwm.is_running() && pwm.max_duty() == 1023);
    const auto& timer = fake::timers[LEDC_LOW_SPEED_MODE][0].config;
#if SOC_LEDC_SUPPORT_XTAL_CLOCK
    CHECK(timer.clk_cfg == LEDC_USE_XTAL_CLK);
#else
    CHECK(timer.clk_cfg == LEDC_USE_APB_CLK);
#endif
    CHECK(timer.freq_hz == 5000 && timer.duty_resolution == LEDC_TIMER_10_BIT);
    CHECK(pwm.open(config) == ESP_ERR_INVALID_STATE);
    CHECK(pwm.get_duty(value) == ESP_OK && value == 333);
    CHECK(pwm.set_duty(1023, 1023) == ESP_OK);
    CHECK(pwm.get_duty(value) == ESP_OK && value == 1023);
    CHECK(pwm.set_duty(1024) == ESP_ERR_INVALID_ARG);
    CHECK(pwm.set_duty(0, 1024) == ESP_ERR_INVALID_ARG);
    CHECK(pwm.set_inverted(true) == ESP_OK);
    CHECK(fake::channels[LEDC_LOW_SPEED_MODE][0].config.flags.output_invert == 1);
    CHECK(fake::channels[LEDC_LOW_SPEED_MODE][0].config.duty == 1023);
    CHECK(pwm.stop(true) == ESP_OK && !pwm.is_running());
    CHECK(fake::channels[LEDC_LOW_SPEED_MODE][0].idle == 1);
    CHECK(pwm.set_inverted(false) == ESP_ERR_INVALID_STATE);
    CHECK(pwm.set_duty(100) == ESP_OK && pwm.is_running());
    CHECK(pwm.set_frequency(1234) == ESP_OK);
    CHECK(pwm.get_frequency(value) == ESP_OK && value == 1234);
    value = 456; fake::duty_read_error = fake::frequency_read_error = true;
    CHECK(pwm.get_duty(value) == ESP_FAIL && value == 456);
    CHECK(pwm.get_frequency(value) == ESP_FAIL && value == 456);
    CHECK(pwm.close() == ESP_OK && !pwm.is_open());
    CHECK(fake::channel_delete_order < fake::timer_delete_order);
    CHECK(!fake::timers[LEDC_LOW_SPEED_MODE][0].configured);
    CHECK(!fake::channels[LEDC_LOW_SPEED_MODE][0].configured);
    CHECK(pwm.close() == ESP_OK && fake::timer_deletes == 1 && fake::channel_deletes == 1);
}

void pwm_validation()
{
    Pwm pwm;
    CHECK(pwm.open(Pwm::Config{}) == ESP_ERR_INVALID_ARG);
    auto config = pwm_config(); config.frequency_hz = 0;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config.frequency_hz = 0xFFFFFFFF;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.resolution_bits = 0;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config.resolution_bits = SOC_LEDC_TIMER_BIT_WIDTH + 1;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.initial_duty = 1024;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.hpoint = 1024;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.timer = LEDC_TIMER_MAX;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.channel = LEDC_CHANNEL_MAX;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.speed_mode = LEDC_SPEED_MODE_MAX;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config = pwm_config(); config.clock = static_cast<ledc_clk_cfg_t>(123);
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    CHECK(fake::timer_calls == 0 && fake::channel_calls == 0);
    config = pwm_config(); config.resolution_bits = SOC_LEDC_TIMER_BIT_WIDTH;
    config.initial_duty = (std::uint32_t{1} << config.resolution_bits) - 1U;
    CHECK(pwm.open(config) == ESP_OK && pwm.max_duty() == config.initial_duty);
    CHECK(pwm.set_duty(config.initial_duty + 1U) == ESP_ERR_INVALID_ARG);
    CHECK(pwm.close() == ESP_OK);
#if SOC_LEDC_SUPPORT_HS_MODE
    config = pwm_config(); config.speed_mode = LEDC_HIGH_SPEED_MODE;
    config.clock = LEDC_USE_RC_FAST_CLK;
    CHECK(pwm.open(config) == ESP_ERR_INVALID_ARG);
    config.clock = LEDC_USE_APB_CLK;
    CHECK(pwm.open(config) == ESP_OK);
#endif
}

void pwm_ownership()
{
    Pwm a, b, c; Gpio gpio;
    auto first = pwm_config();
    CHECK(a.open(first) == ESP_OK);
    auto second = pwm_config(GPIO_NUM_6); second.channel = LEDC_CHANNEL_1;
    CHECK(b.open(second) == ESP_ERR_INVALID_STATE); // shared timer forbidden
    second.timer = LEDC_TIMER_1; second.channel = LEDC_CHANNEL_0;
    CHECK(b.open(second) == ESP_ERR_INVALID_STATE); // same channel forbidden
    second.channel = LEDC_CHANNEL_1; second.pin = GPIO_NUM_5;
    CHECK(b.open(second) == ESP_ERR_INVALID_STATE); // shared pin forbidden
    CHECK(gpio.open(gpio_config(GPIO_NUM_5)) == ESP_ERR_INVALID_STATE);
    second.pin = GPIO_NUM_6;
    CHECK(b.open(second) == ESP_OK);
    auto third = pwm_config(GPIO_NUM_7); third.timer = LEDC_TIMER_2; third.channel = LEDC_CHANNEL_2;
    third.clock = LEDC_USE_RC_FAST_CLK;
    CHECK(c.open(third) == ESP_ERR_INVALID_STATE); // shared source mux conflict
    CHECK(a.set_frequency(1111) == ESP_OK);
    std::uint32_t value = 0;
    CHECK(b.get_frequency(value) == ESP_OK && value == 5000);
    CHECK(a.close() == ESP_OK && b.close() == ESP_OK);
    CHECK(c.open(third) == ESP_OK); // source may change after all prior timers close
    CHECK(c.close() == ESP_OK);
    CHECK(gpio.open(gpio_config(GPIO_NUM_5)) == ESP_OK);
    CHECK(a.open(first) == ESP_ERR_INVALID_STATE);
}

void pwm_rollback()
{
    Pwm pwm, contender;
    auto config = pwm_config();
    fake::timer_error = ESP_ERR_NO_MEM;
    CHECK(pwm.open(config) == ESP_ERR_NO_MEM && !pwm.is_open());
    CHECK(fake::channel_calls == 0);
    fake::timer_error = ESP_FAIL; fake::timer_partial_failure = true;
    CHECK(pwm.open(config) == ESP_FAIL && !pwm.is_open());
    CHECK(!fake::timers[LEDC_LOW_SPEED_MODE][0].configured);
    fake::timer_partial_failure = false; fake::timer_error = ESP_OK;
    fake::channel_error = ESP_FAIL; fake::channel_partial_failure = true;
    fake::timer_delete_error = ESP_ERR_NO_MEM;
    CHECK(pwm.open(config) == ESP_FAIL && pwm.is_open() && pwm.needs_recovery());
    CHECK(contender.open(config) == ESP_ERR_INVALID_STATE);
    CHECK(!fake::channels[LEDC_LOW_SPEED_MODE][0].configured);
    CHECK(fake::timers[LEDC_LOW_SPEED_MODE][0].configured);
    const auto deletes = fake::channel_deletes;
    fake::timer_delete_error = ESP_OK;
    CHECK(pwm.close() == ESP_OK);
    CHECK(fake::channel_deletes == deletes); // completed shutdown stages not repeated
    fake::channel_error = ESP_OK;
    CHECK(contender.open(config) == ESP_OK);
}

void pwm_close_retry(const char* failure)
{
    Pwm pwm, contender;
    auto config = pwm_config();
    CHECK(pwm.open(config) == ESP_OK);
    esp_err_t* error = nullptr;
    if (std::strcmp(failure, "stop") == 0) error = &fake::stop_error;
    if (std::strcmp(failure, "channel") == 0) error = &fake::channel_delete_error;
    if (std::strcmp(failure, "gpio") == 0) error = &fake::reset_error;
    if (std::strcmp(failure, "pause") == 0) error = &fake::pause_error;
    if (std::strcmp(failure, "timer") == 0) error = &fake::timer_delete_error;
    CHECK(error); *error = ESP_FAIL;
    CHECK(pwm.close() == ESP_FAIL && pwm.is_open() && pwm.needs_recovery());
    CHECK(pwm.set_duty(1) == ESP_ERR_INVALID_STATE);
    CHECK(contender.open(config) == ESP_ERR_INVALID_STATE);
    *error = ESP_OK;
    CHECK(pwm.close() == ESP_OK && !pwm.is_open());
    CHECK(contender.open(config) == ESP_OK);
}

void pwm_operation_failure()
{
    Pwm pwm; const auto config = pwm_config();
    CHECK(pwm.open(config) == ESP_OK);
    fake::duty_error = ESP_FAIL;
    CHECK(pwm.set_duty(100) == ESP_FAIL && pwm.needs_recovery());
    CHECK(pwm.close() == ESP_OK);
    fake::duty_error = ESP_OK;
    CHECK(pwm.open(config) == ESP_OK);
    CHECK(pwm.set_frequency(0) == ESP_ERR_INVALID_ARG && !pwm.needs_recovery());
    fake::frequency_error = ESP_FAIL;
    CHECK(pwm.set_frequency(1) == ESP_FAIL && pwm.needs_recovery());
    CHECK(pwm.close() == ESP_OK);
    fake::frequency_error = ESP_OK;
    CHECK(pwm.open(config) == ESP_OK);
    fake::channel_error = ESP_FAIL;
    CHECK(pwm.set_inverted(true) == ESP_FAIL && pwm.needs_recovery());
    CHECK(pwm.close() == ESP_OK);
}
#else
void pwm_unsupported()
{
    Pwm pwm; std::uint32_t value = 42;
    CHECK(!Pwm::supported() && !pwm.is_open());
    CHECK(pwm.close() == ESP_OK);
    CHECK(pwm.open(pwm_config()) == ESP_ERR_NOT_SUPPORTED);
    CHECK(pwm.set_duty(1) == ESP_ERR_NOT_SUPPORTED);
    CHECK(pwm.get_duty(value) == ESP_ERR_NOT_SUPPORTED && value == 42);
    CHECK(pwm.set_frequency(1) == ESP_ERR_NOT_SUPPORTED);
    CHECK(pwm.get_frequency(value) == ESP_ERR_NOT_SUPPORTED && value == 42);
    CHECK(pwm.set_inverted(true) == ESP_ERR_NOT_SUPPORTED);
    CHECK(pwm.stop() == ESP_ERR_NOT_SUPPORTED);
    CHECK(pwm.max_duty() == 0 && !pwm.needs_recovery());
}
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    static_assert(!std::is_copy_constructible_v<Gpio> && !std::is_move_constructible_v<Gpio>);
    static_assert(!std::is_copy_constructible_v<Pwm> && !std::is_move_constructible_v<Pwm>);
    CHECK(argc == 2);
    const char* test = argv[1];
    if (std::strcmp(test, "gpio_lifecycle") == 0) gpio_lifecycle();
    else if (std::strcmp(test, "gpio_validation") == 0) gpio_validation();
    else if (std::strcmp(test, "gpio_ownership") == 0) gpio_ownership();
    else if (std::strcmp(test, "gpio_rollback") == 0) gpio_rollback();
    else if (std::strcmp(test, "gpio_interrupts") == 0) gpio_interrupts();
    else if (std::strcmp(test, "gpio_cross_core_drain") == 0) gpio_cross_core_drain();
    else if (std::strcmp(test, "destructor_gpio") == 0) {
        Gpio pin; CHECK(pin.open(gpio_config()) == ESP_OK);
        CHECK(Gpio::install_isr_service() == ESP_OK);
        unsigned count = 0;
        CHECK(pin.register_interrupt(GPIO_INTR_POSEDGE, counted_callback, &count) == ESP_OK);
        fake::remove_error = ESP_FAIL;
        std::fputs("DESTRUCTOR_FAILURE_READY\n", stderr); std::fflush(stderr);
    }
#if SOC_LEDC_SUPPORTED
    else if (std::strcmp(test, "pwm_lifecycle") == 0) pwm_lifecycle();
    else if (std::strcmp(test, "pwm_validation") == 0) pwm_validation();
    else if (std::strcmp(test, "pwm_ownership") == 0) pwm_ownership();
    else if (std::strcmp(test, "pwm_rollback") == 0) pwm_rollback();
    else if (std::strncmp(test, "pwm_close_", 10) == 0) pwm_close_retry(test + 10);
    else if (std::strcmp(test, "pwm_operation_failure") == 0) pwm_operation_failure();
    else if (std::strcmp(test, "destructor_pwm") == 0) {
        Pwm pwm; CHECK(pwm.open(pwm_config()) == ESP_OK);
        fake::timer_delete_error = ESP_FAIL;
        std::fputs("DESTRUCTOR_FAILURE_READY\n", stderr); std::fflush(stderr);
    }
#else
    else if (std::strcmp(test, "pwm_unsupported") == 0) pwm_unsupported();
#endif
    else CHECK(false);
    std::printf("%s: %u checks passed\n", test, checks);
    return 0;
}

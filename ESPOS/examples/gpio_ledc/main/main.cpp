#include "GPIO/GpioDriver/GpioDriver.h"
#include "LEDC/LedcDriver/LedcDriver.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
// Example pins only. Change these after checking YOUR board's schematic.
constexpr auto button_pin = GPIO_NUM_6;
constexpr auto pwm_pin = GPIO_NUM_5;
espos::drivers::GpioDriver button;
espos::drivers::LedcDriver pwm;

void IRAM_ATTR button_pressed(void* context)
{
    BaseType_t higher_priority_woken = pdFALSE;
    vTaskNotifyGiveFromISR(static_cast<TaskHandle_t>(context), &higher_priority_woken);
    if (higher_priority_woken) portYIELD_FROM_ISR();
}
}

extern "C" void app_main()
{
    if (!pwm.supported()) {
        ESP_LOGW("gpio_ledc", "This processor does not provide LEDC PWM");
        return;
    }
    // The example owns application startup. A larger application should
    // install this shared service once and choose its allocation flags there.
    ESP_ERROR_CHECK(espos::drivers::GpioDriver::install_isr_service());
    espos::drivers::GpioDriver::Config input;
    input.pin = button_pin;
    input.mode = GPIO_MODE_INPUT;
    input.pull_up = true;
    ESP_ERROR_CHECK(button.open(input));
    ESP_ERROR_CHECK(button.register_interrupt(GPIO_INTR_NEGEDGE, button_pressed,
                                            xTaskGetCurrentTaskHandle()));
    espos::drivers::LedcDriver::Config output;
    output.pin = pwm_pin;
    output.frequency_hz = 1'000;
    output.resolution_bits = 10;
    output.initial_duty = 256;
    ESP_ERROR_CHECK(pwm.open(output));
    std::uint32_t duty = output.initial_duty;
    for (unsigned sample = 0; sample < 10; ++sample) {
        const auto presses = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1'000));
        if (presses) {
            duty = (duty + 256) % (pwm.max_duty() + 1);
            ESP_ERROR_CHECK(pwm.set_duty(duty));
        }
        bool released = false;
        ESP_ERROR_CHECK(button.read(released));
        ESP_LOGI("gpio_ledc", "button=%s, edges=%lu, duty=%lu/%lu",
                 released ? "released" : "pressed",
                 static_cast<unsigned long>(presses), static_cast<unsigned long>(duty),
                 static_cast<unsigned long>(pwm.max_duty() + 1));
    }
    // Keep the receiving task alive until its ISR context is fully detached.
    ESP_ERROR_CHECK(button.close());
    ESP_ERROR_CHECK(pwm.stop(false));
    ESP_ERROR_CHECK(pwm.close());
    // The shared ISR service remains installed for any other application user.
}

#include "GPTimer/GpTimerDriver/GpTimerDriver.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
espos::drivers::GpTimerDriver timer;

bool IRAM_ATTR on_alarm(gptimer_handle_t, const gptimer_alarm_event_data_t*, void* context)
{
    auto task = static_cast<TaskHandle_t>(context);
    BaseType_t higher_priority_woken = pdFALSE;
    vTaskNotifyGiveFromISR(task, &higher_priority_woken);
    return higher_priority_woken == pdTRUE;
}
}

extern "C" void app_main()
{
    if (!timer.supported()) {
        ESP_LOGW("gptimer_example", "This target does not provide GPTimer");
        return;
    }
    ESP_ERROR_CHECK(timer.open());
    ESP_ERROR_CHECK(timer.register_alarm_callback(on_alarm, xTaskGetCurrentTaskHandle()));
    ESP_ERROR_CHECK(timer.set_raw_count(0));
    ESP_ERROR_CHECK(timer.set_alarm({1'000'000, 0, true}));
    ESP_ERROR_CHECK(timer.enable());
    ESP_ERROR_CHECK(timer.start());
    for (unsigned tick = 1; tick <= 10; ++tick) {
        const auto notifications = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1500));
        ESP_LOGI("gptimer_example", "Tick %u: %lu timer notification(s)",
                 tick, static_cast<unsigned long>(notifications));
    }
    // The callback's receiving task remains alive until the interrupt is
    // disabled and the SDK handle has been released successfully.
    ESP_ERROR_CHECK(timer.close());
}

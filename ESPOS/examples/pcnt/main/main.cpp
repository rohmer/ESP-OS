#include "PCNT/PcntDriver/PcntDriver.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
using Counter = espos::drivers::PcntDriver;
Counter counter;
// Change these source constants for your board and rebuild. Choose unused,
// input-capable pins, compatible voltage and external idle-level resistors.
constexpr int gpio_a = 4;
constexpr int gpio_b = 5;
constexpr bool quadrature = false;

bool IRAM_ATTR on_watch(pcnt_unit_handle_t, const pcnt_watch_event_data_t*, void* context) {
    auto task = static_cast<TaskHandle_t>(context);
    BaseType_t higher_priority_woken = pdFALSE;
    vTaskNotifyGiveFromISR(task, &higher_priority_woken);
    return higher_priority_woken == pdTRUE;
}
}

extern "C" void app_main() {
    if (!Counter::supported()) {
        ESP_LOGW("pcnt_example", "This target does not provide PCNT");
        return;
    }
    Counter::Config config;
    config.low_limit = -10000;
    config.high_limit = 10000;
    config.accumulate_count = true;
    ESP_ERROR_CHECK(counter.open(config));
    Counter::ChannelConfig input;
    input.edge_gpio = gpio_a;
    if (quadrature) {
        input.level_gpio = gpio_b;
        input.rising_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE;
        input.falling_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE;
        input.high_action = PCNT_CHANNEL_LEVEL_ACTION_KEEP;
        input.low_action = PCNT_CHANNEL_LEVEL_ACTION_INVERSE;
    }
    Counter::ChannelId channel_a = Counter::invalid_channel;
    ESP_ERROR_CHECK(counter.add_channel(input, channel_a));
    if (quadrature) {
        input.edge_gpio = gpio_b;
        input.level_gpio = gpio_a;
        input.rising_action = PCNT_CHANNEL_EDGE_ACTION_INCREASE;
        input.falling_action = PCNT_CHANNEL_EDGE_ACTION_DECREASE;
        Counter::ChannelId channel_b = Counter::invalid_channel;
        ESP_ERROR_CHECK(counter.add_channel(input, channel_b));
    }
    ESP_ERROR_CHECK(counter.set_glitch_filter(1000));
    ESP_ERROR_CHECK(counter.add_watch_point(100));
    ESP_ERROR_CHECK(counter.register_watch_callback(on_watch, xTaskGetCurrentTaskHandle()));
    ESP_ERROR_CHECK(counter.clear_count());
    ESP_ERROR_CHECK(counter.enable());
    ESP_ERROR_CHECK(counter.start());
    for (unsigned second = 1; second <= 10; ++second) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int count = 0;
        ESP_ERROR_CHECK(counter.get_count(count));
        const auto events = ulTaskNotifyTake(pdTRUE, 0);
        ESP_LOGI("pcnt_example", "Second %u: count=%d watch events=%lu", second, count,
                 static_cast<unsigned long>(events));
    }
    // Main task and callback context remain alive until successful IRQ release.
    ESP_ERROR_CHECK(counter.close());
}

#include "espos_keyboard/Startup.h"
#include "espos_keyboard/detail/StartupController.h"

#include <algorithm>
#include <cstdint>

#include "esp_log.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "espos/TaskScheduler.h"
#include "freertos/FreeRTOS.h"

#include "espos_keyboard/DisplayPort.h"
#include "espos_keyboard/TypingView.h"

namespace espos::keyboard {
namespace {

constexpr char tag[] = "keyboard";
constexpr std::uint32_t task_stack_bytes = 8192;
DRAM_ATTR detail::StartupController startup;

std::uint32_t tick_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

esp_err_t initialize_keyboard()
{
    auto* display = create_default_typing_display();
    if (display == nullptr) return ESP_ERR_NO_MEM;
    if (create_en_us_typing_view(lv_display_get_screen_active(display)) == nullptr) return ESP_ERR_NO_MEM;
    return configure_board_display(display);
}

void keyboard_task(TaskContext& task, void*)
{
    if (task.stop_requested()) { startup.finished(ESP_OK); return; }
    lv_init();
    lv_tick_set_cb(tick_ms);

    const auto status = initialize_keyboard();
    if (status != ESP_OK) {
        ESP_LOGE(tag, "Could not start the keyboard: %s", esp_err_to_name(status));
        lv_deinit();
        startup.finished(status);
        return;
    }

    if (task.stop_requested() || !startup.ready()) {
        lv_deinit();
        startup.finished(ESP_OK);
        return;
    }

    ESP_LOGI(tag, "1024x600 keyboard started");
    while (!task.stop_requested()) {
        const auto delay_ms = std::min<std::uint32_t>(lv_timer_handler(), 20);
        if (!task.delay(std::max<TickType_t>(1, pdMS_TO_TICKS(delay_ms)))) break;
    }
    lv_deinit();
    startup.finished(ESP_OK);
}

}  // namespace

esp_err_t begin_startup()
{
    TaskOptions options;
    options.name = "keyboard";
    options.stack_bytes = task_stack_bytes;
    options.priority = tskIDLE_PRIORITY + 2;
    return startup.begin(options, keyboard_task);
}

StartupStatus startup_status() { return startup.status(); }
esp_err_t stop_startup(std::uint32_t timeout_ms) { return startup.stop(timeout_ms); }

void start_keyboard()
{
    const auto result = begin_startup();
    if (result != ESP_OK) {
        ESP_LOGE(tag, "Could not create the keyboard task: %s", esp_err_to_name(result));
    }
}

}  // namespace espos::keyboard

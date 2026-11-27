#include "espos_keyboard/Startup.h"

#include <algorithm>
#include <cstdint>

#include "esp_log.h"
#include "esp_timer.h"
#include "espos/TaskScheduler.h"
#include "freertos/FreeRTOS.h"
#include "espos_keyboard/DisplayPort.h"
#include "ui.h"

namespace espos::keyboard {
namespace {
constexpr char tag[] = "generated_ui";

std::uint32_t tick_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

void generated_ui_task(TaskContext& task, void*)
{
    if (task.stop_requested()) return;
    lv_init();
    lv_tick_set_cb(tick_ms);
#ifdef ESPOS_QEMU_DISPLAY
    auto* display = lv_display_create(800, 480);
#else
    auto* display = lv_display_create(1024, 600);
#endif
    auto status = display ? configure_board_display(display) : ESP_ERR_NO_MEM;
    if (status == ESP_OK && !ui_init()) status = ESP_FAIL;
    if (status != ESP_OK) {
        ESP_LOGE(tag, "Could not start the sent UI: %s", esp_err_to_name(status));
        ui_deinit();
        lv_deinit();
        return;
    }
    ESP_LOGI(tag, "ESPOS_UI_READY: sent UI loaded");
#ifdef ESPOS_QEMU_DISPLAY
    ESP_LOGI(tag, "ESP_QEMU_UI_READY: generated UI on the virtual display");
#endif
    while (!task.stop_requested()) {
        // Application bindings are borrowed by the generated UI. Synchronize
        // them on this same LVGL task before processing timers and touch.
        ui_sync_variables();
        const auto delay_ms = std::min<std::uint32_t>(lv_timer_handler(), 20);
        if (!task.delay(std::max<TickType_t>(1, pdMS_TO_TICKS(delay_ms)))) break;
    }
    ui_deinit();
    lv_deinit();
}
} // namespace

void start_keyboard()
{
    TaskOptions options;
    options.name = "generated_ui";
    // The optional Protobuf renderer decodes typed properties on this task.
    options.stack_bytes = 16384;
    options.priority = tskIDLE_PRIORITY + 2;
    TaskId task_id{};
    const auto status = TaskScheduler::instance().create(options, generated_ui_task, nullptr, task_id);
    if (status != ESP_OK) ESP_LOGE(tag, "Could not create the generated UI task: %s", esp_err_to_name(status));
}
} // namespace espos::keyboard

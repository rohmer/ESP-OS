#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef ESPOS_USE_WIFI
void start_wifi();
#endif

namespace {

constexpr char tag[] = "ESP-OS";
constexpr unsigned worker_stack_bytes = 2048;
alignas(portBYTE_ALIGNMENT) StackType_t worker_stack[worker_stack_bytes / sizeof(StackType_t)];
StaticTask_t worker_control;

void worker(void*)
{
    bool announced = false;
    for (;;) {
        // Block instead of busy-waiting, leaving the CPU to IDF's idle/system tasks.
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!announced) {
            ESP_LOGI(tag, "ESP_OS_READY: delayed application task is running");
            announced = true;
        }
    }
}

} // namespace

extern "C" void app_main()
{
    ESP_LOGI(tag, "ESP-OS: minimal profile, one static application task");
    // ESP-IDF specifies task stack sizes in bytes and starts the scheduler itself.
    const auto task = xTaskCreateStatic(worker, "espos_main", sizeof(worker_stack), nullptr,
                                       tskIDLE_PRIORITY + 1, worker_stack, &worker_control);
    if (!task) esp_system_abort("Could not create the ESP-OS application task");
#ifdef ESPOS_USE_WIFI
    start_wifi();
#endif
}

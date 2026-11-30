#include "espos_keyboard/Startup.h"
#include "espos_keyboard/detail/StartupController.h"
#include "espos_keyboard/detail/UiRuntime.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "ui.h"

namespace espos::keyboard {
namespace {
constexpr char tag[]="generated_ui";
DRAM_ATTR detail::StartupController startup;
std::uint32_t tick_ms() {return static_cast<std::uint32_t>(esp_timer_get_time()/1000);}
void ui_task(TaskContext& task,void*) {
#ifdef ESPOS_LVGL_WIDTH
    constexpr int width=ESPOS_LVGL_WIDTH,height=ESPOS_LVGL_HEIGHT;
#elif defined(ESPOS_QEMU_DISPLAY)
    constexpr int width=800,height=480;
#else
    constexpr int width=1024,height=600;
#endif
    detail::run_ui(task,startup,width,height,tick_ms,tag,
        [](lv_display_t*) {return ui_init()?ESP_OK:ESP_FAIL;},
        [] {ui_deinit();}, [] {ui_sync_variables();}, [] {
            ESP_LOGI(tag,"ESPOS_UI_READY: sent UI loaded");
#ifdef ESPOS_QEMU_DISPLAY
            ESP_LOGI(tag,"ESP_QEMU_UI_READY: generated UI on the virtual display");
#endif
        });
}
TaskOptions options() {
    TaskOptions value;value.name="generated_ui";value.stack_bytes=16384;
    value.priority=tskIDLE_PRIORITY+2;return value;
}
}
esp_err_t begin_boot_screen() {return startup.begin(options(),ui_task,true);}
StartupStatus boot_screen_status() {return startup.display_status();}
void update_boot_progress(unsigned percent,const char* text,bool failed) {startup.update(percent,text,failed);}
void finish_boot_screen() {startup.complete();}
esp_err_t begin_startup() {return startup.begin(options(),ui_task);}
StartupStatus startup_status() {return startup.status();}
esp_err_t stop_application_startup(std::uint32_t timeout_ms) {return startup.stop_application(timeout_ms);}
esp_err_t stop_startup(std::uint32_t timeout_ms) {return startup.stop(timeout_ms);}
void start_keyboard() {
    const auto result=begin_startup();
    if(result!=ESP_OK) ESP_LOGE(tag,"Could not start application UI: %s",esp_err_to_name(result));
}
}

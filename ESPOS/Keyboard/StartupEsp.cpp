#include "espos_keyboard/Startup.h"
#include "espos_keyboard/detail/StartupController.h"
#include "espos_keyboard/detail/UiRuntime.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "espos_keyboard/TypingView.h"

namespace espos::keyboard {
namespace {
constexpr char tag[]="keyboard";
DRAM_ATTR detail::StartupController startup;
std::uint32_t tick_ms() {return static_cast<std::uint32_t>(esp_timer_get_time()/1000);}
void ui_task(TaskContext& task,void*) {
#ifdef ESPOS_LVGL_WIDTH
    constexpr int width=ESPOS_LVGL_WIDTH,height=ESPOS_LVGL_HEIGHT;
#else
    constexpr int width=1024,height=600;
#endif
    lv_obj_t* application=nullptr;
    detail::run_ui(task,startup,width,height,tick_ms,tag,
        [&](lv_display_t* display) {
            application=lv_obj_create(lv_display_get_screen_active(display));
            if(!application) return ESP_ERR_NO_MEM;
            lv_obj_remove_style_all(application);
            lv_obj_set_size(application,lv_pct(100),lv_pct(100));
            lv_obj_clear_flag(application,LV_OBJ_FLAG_SCROLLABLE);
            auto* view=create_en_us_typing_view(application);
            if(!view) return ESP_ERR_NO_MEM;
            return ESP_OK;
        }, [&] {if(application) {lv_obj_delete(application);application=nullptr;}}, [] {}, [] {
            ESP_LOGI(tag,"%dx%d keyboard started",width,height);
        });
}
TaskOptions options() {
    TaskOptions value;value.name="keyboard";value.stack_bytes=8192;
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

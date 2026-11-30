#include "Fake.h"
#include "espos/TaskScheduler.h"
#include "espos_keyboard/Startup.h"
#include "espos_keyboard/TypingView.h"
#include "espos_keyboard/DisplayPort.h"
#include "espos_keyboard/WifiSetup.h"
#include "ui.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <memory>
#include <vector>
#include <algorithm>
#include <cstdlib>
namespace {
std::mutex mutex;
std::condition_variable changed;
std::thread worker;
bool allow_run=false,stop=false,done=false,board_blocked=false;
espos::TaskId current_id=0,next_id=1;
lv_display_t display;
lv_obj_t view;
std::recursive_mutex gui;
std::thread::id gui_thread;
std::vector<std::unique_ptr<lv_obj_t>> objects;
lv_obj_t* overlay=nullptr;
lv_obj_t* generated=nullptr;
unsigned boot_labels=0;
std::string status_text;
std::atomic<int> resize_width{},resize_height{};
const auto epoch=std::chrono::steady_clock::now();
void gui_check() {if(gui_thread!=std::this_thread::get_id()) fake::wrong_lvgl_thread=true;}
lv_obj_t* object(lv_obj_t* parent) {
 auto item=std::make_unique<lv_obj_t>();item->parent=parent;auto* result=item.get();
 objects.push_back(std::move(item));if(parent) parent->children.push_back(result);return result;
}

}
namespace fake {
esp_err_t create_error=ESP_OK,board_error=ESP_OK;
bool fail_display=false,fail_ui=false,fail_boot_alloc=false,popup_on_init=false;
bool fail_logo_alloc=false;
esp_err_t input_error=ESP_OK;
std::atomic<bool> boot_visible{},boot_error{},overlay_foreground{},wrong_lvgl_thread{};
std::atomic<unsigned> input_calls{},refresh_calls{},app_deletes{},max_percent{};
std::string boot_text() {std::lock_guard lock(gui);return status_text;}
void resize(int width,int height) {resize_width=width;resize_height=height;}
ThemeSnapshot theme() {
 std::lock_guard lock(gui);ThemeSnapshot result;
 result.width=display.width;result.height=display.height;
 if(!overlay||overlay->deleted) return result;
 result.background=overlay->color;
 for(const auto* item:overlay->children) {
  if(item->role==0) {
   result.title=item->text;result.title_color=item->text_color;result.title_y=item->y;
   result.title_width=item->width;result.title_height=item->height;
   result.title_max_lines=item->max_lines;result.title_long_mode=item->long_mode;
  }
  else if(item->role==1) result.muted=item->text_color;
  else if(item->role==2) {result.text_color=item->text_color;result.status_y=item->y;}
  else if(item->role==3) {result.percent_color=item->text_color;result.percent_y=item->y;}
  else if(item->image) {
   result.has_logo=true;result.logo_scale=item->scale;result.logo_width=item->image->header.w;
   result.logo_height=item->image->header.h;result.logo_x=item->x;result.logo_y=item->y;result.logo_data=item->image->data;
  } else if(!item->children.empty()) {
   result.bar_background=item->color;result.bar_y=item->y;result.rail_width=item->width;
   result.bar=item->children.front()->color;result.fill_width=item->children.front()->width;
  }
 }
 return result;
}

std::atomic<unsigned> creates{},inits{},deinits{},board_calls{},ui_calls{},releases{},timer_calls{};
void reset() {
 if(worker.joinable()) worker.join();
 std::lock_guard lock(mutex);
 allow_run=stop=done=board_blocked=false;current_id=0;
 create_error=board_error=ESP_OK;fail_display=fail_ui=false;
 creates=inits=deinits=board_calls=ui_calls=releases=timer_calls=0;
 input_calls=refresh_calls=app_deletes=max_percent=0;
 boot_visible=boot_error=wrong_lvgl_thread=false;overlay_foreground=true;
 fail_boot_alloc=popup_on_init=false;input_error=ESP_OK;
 fail_logo_alloc=false;resize_width=resize_height=0;
 {std::lock_guard graphics(gui);objects.clear();display={};overlay=generated=nullptr;boot_labels=0;status_text.clear();}

}
void run() { std::lock_guard lock(mutex);allow_run=true;changed.notify_all(); }
void block_board() { std::lock_guard lock(mutex);board_blocked=true; }
void unblock_board() { std::lock_guard lock(mutex);board_blocked=false;changed.notify_all(); }
bool wait(const std::function<bool()>& predicate) {
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
 while(std::chrono::steady_clock::now()<deadline) {
  if(predicate()) return true;
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
 }
 return predicate();
}
}
namespace espos {
TaskScheduler& TaskScheduler::instance() { static TaskScheduler scheduler;return scheduler; }
esp_err_t TaskScheduler::create(const TaskOptions&,TaskFunction function,void* argument,TaskId& id) {
 ++fake::creates;
 if(fake::create_error!=ESP_OK) { id=invalid_task_id;return fake::create_error; }
 {
  std::lock_guard lock(mutex);id=current_id=next_id++;done=stop=false;
 }
 worker=std::thread([function,argument] {
  {
   std::unique_lock lock(mutex);changed.wait(lock,[]{return allow_run||stop;});
  }
  TaskContext task;function(task,argument);
  {
   std::lock_guard lock(mutex);done=true;changed.notify_all();
  }
 });
 return ESP_OK;
}
esp_err_t TaskScheduler::request_stop(TaskId id) {
 std::lock_guard lock(mutex);
 if(id!=current_id) return ESP_ERR_INVALID_ARG;
 stop=true;changed.notify_all();return ESP_OK;
}
esp_err_t TaskScheduler::join(TaskId id,TickType_t ticks) {
 std::unique_lock lock(mutex);
 if(id!=current_id) return ESP_ERR_INVALID_ARG;
 return changed.wait_for(lock,std::chrono::milliseconds(ticks),[]{return done;})?ESP_OK:ESP_ERR_TIMEOUT;
}
esp_err_t TaskScheduler::release(TaskId id) {
 {
  std::lock_guard lock(mutex);
  if(id!=current_id||!done) return ESP_ERR_INVALID_STATE;
  current_id=0;
 }
 worker.join();++fake::releases;return ESP_OK;
}
bool TaskContext::stop_requested() const { std::lock_guard lock(mutex);return stop; }
bool TaskContext::delay(TickType_t ticks) const {
 std::unique_lock lock(mutex);changed.wait_for(lock,std::chrono::milliseconds(ticks? ticks:1),[]{return stop;});return !stop;
}
}
TickType_t xTaskGetTickCount() {
 return static_cast<TickType_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-epoch).count());
}
void vTaskDelay(TickType_t ticks) {std::this_thread::sleep_for(std::chrono::milliseconds(ticks));}
void lv_init() {std::lock_guard lock(gui);gui_thread=std::this_thread::get_id();++fake::inits;}
void lv_deinit() {std::lock_guard lock(gui);gui_check();++fake::deinits;fake::boot_visible=false;}
void lv_tick_set_cb(std::uint32_t (*)()) {gui_check();}
lv_display_t* lv_display_create(int width,int height) {gui_check();display.width=width;display.height=height;return fake::fail_display?nullptr:&display;}
lv_obj_t* lv_display_get_screen_active(lv_display_t* d) {gui_check();return &d->screen;}
lv_obj_t* lv_display_get_layer_top(lv_display_t* d) {gui_check();return &d->top;}
int lv_display_get_horizontal_resolution(lv_display_t* d) {gui_check();return d->width;}
int lv_display_get_vertical_resolution(lv_display_t* d) {gui_check();return d->height;}
std::uint32_t lv_timer_handler() {
 std::lock_guard lock(gui);gui_check();++fake::timer_calls;
 if(const auto w=resize_width.exchange(0)) display.width=w;
 if(const auto h=resize_height.exchange(0)) display.height=h;
 return 10;
}
void lv_refr_now(lv_display_t*) {gui_check();++fake::refresh_calls;}
void* lv_event_get_target(lv_event_t*) {gui_check();return &view;}
const char* lv_textarea_get_text(lv_obj_t*) {gui_check();return "";}
void* lv_obj_add_event_cb(lv_obj_t*,void (*)(lv_event_t*),unsigned,void*) {gui_check();return nullptr;}
lv_obj_t* lv_obj_create(lv_obj_t* parent) {
 std::lock_guard lock(gui);gui_check();
 if(parent==&display.top && fake::fail_boot_alloc) return nullptr;
 auto* result=object(parent);
 if(parent==&display.top) {overlay=result;boot_labels=0;fake::boot_visible=true;}
 return result;
}
lv_obj_t* lv_label_create(lv_obj_t* parent) {
 std::lock_guard lock(gui);gui_check();auto* result=object(parent);
 if(parent==overlay) result->role=static_cast<int>(boot_labels++);
 return result;
}
lv_obj_t* lv_image_create(lv_obj_t* parent) {std::lock_guard lock(gui);gui_check();return fake::fail_logo_alloc?nullptr:object(parent);}
void lv_image_set_src(lv_obj_t* o,const void* source) {
 std::lock_guard lock(gui);gui_check();o->image=static_cast<const lv_image_dsc_t*>(source);
 o->width=static_cast<int>(o->image->header.w);o->height=static_cast<int>(o->image->header.h);
}
void lv_image_set_scale(lv_obj_t* o,std::uint32_t scale) {std::lock_guard lock(gui);gui_check();o->scale=scale;}
void lv_image_set_pivot(lv_obj_t*,std::int32_t,std::int32_t) {gui_check();}
void lv_obj_delete(lv_obj_t* obj) {
 std::lock_guard lock(gui);gui_check();if(!obj||obj->deleted) return;
 for(auto* child:obj->children) lv_obj_delete(child);
 obj->deleted=true;
 if(obj==overlay) {fake::boot_visible=false;overlay=nullptr;}
 if(obj->parent==&display.screen) ++fake::app_deletes;
}
void lv_obj_remove_style_all(lv_obj_t*) {gui_check();}
void lv_obj_set_size(lv_obj_t* o,int w,int h) {std::lock_guard lock(gui);gui_check();o->width=w;o->height=h;}
void lv_obj_set_width(lv_obj_t* o,int w) {std::lock_guard lock(gui);gui_check();o->width=w;}
void lv_obj_set_height(lv_obj_t* o,int h) {std::lock_guard lock(gui);gui_check();o->height=h;}
void lv_obj_set_pos(lv_obj_t* o,int x,int y) {std::lock_guard lock(gui);gui_check();o->x=x;o->y=y;}
void lv_obj_align(lv_obj_t* o,unsigned,int x,int y) {std::lock_guard lock(gui);gui_check();o->x=x;o->y=y;}
void lv_obj_add_flag(lv_obj_t*,unsigned) {gui_check();}
void lv_obj_clear_flag(lv_obj_t*,unsigned) {gui_check();}
void lv_obj_set_style_bg_color(lv_obj_t* o,lv_color_t c,unsigned) {std::lock_guard lock(gui);gui_check();o->color=c;}
void lv_obj_set_style_bg_opa(lv_obj_t*,unsigned,unsigned) {gui_check();}
void lv_obj_set_style_radius(lv_obj_t*,int,unsigned) {gui_check();}
void lv_obj_set_style_text_color(lv_obj_t* o,lv_color_t color,unsigned) {std::lock_guard lock(gui);gui_check();o->text_color=color;}
void lv_obj_set_style_text_font(lv_obj_t*,const void*,unsigned) {gui_check();}
void lv_obj_set_style_text_letter_space(lv_obj_t*,int,unsigned) {gui_check();}
void lv_obj_set_style_text_align(lv_obj_t*,unsigned,unsigned) {gui_check();}
void lv_label_set_long_mode(lv_obj_t* o,unsigned mode) {std::lock_guard lock(gui);gui_check();o->long_mode=mode;}
void lv_label_set_max_lines(lv_obj_t* o,std::int32_t lines) {std::lock_guard lock(gui);gui_check();o->max_lines=lines;}
void lv_label_set_text(lv_obj_t* o,const char* text) {
 std::lock_guard lock(gui);gui_check();o->text=text;
 if(o->role==2) status_text=text;
 if(o->role==1) fake::boot_error=o->text=="STARTUP FAILED";
 if(o->role==3) {const auto n=static_cast<unsigned>(std::strtoul(text,nullptr,10));if(n>fake::max_percent) fake::max_percent=n;}
}
void lv_obj_move_to_index(lv_obj_t* o,int) {gui_check();if(o==overlay) fake::overlay_foreground=true;}
namespace espos::keyboard {
void configure_wifi_setup_backend(const WifiSetupBackend&) {}
esp_err_t wifi_setup_status() {return ESP_OK;}
bool poll_wifi_setup(lv_display_t*) {return false;}
void close_wifi_setup() {}
esp_err_t configure_boot_display(lv_display_t*) {
 ++fake::board_calls;
 std::unique_lock lock(mutex);changed.wait(lock,[]{return !board_blocked;});return fake::board_error;
}
esp_err_t configure_display_input(lv_display_t*) {++fake::input_calls;return fake::input_error;}
esp_err_t configure_board_display(lv_display_t* d) {auto r=configure_boot_display(d);return r==ESP_OK?configure_display_input(d):r;}
lv_display_t* create_default_typing_display() {return lv_display_create(1024,600);}
lv_obj_t* create_en_us_typing_view(lv_obj_t* p) {++fake::ui_calls;return fake::fail_ui?nullptr:lv_obj_create(p);}
lv_obj_t* typing_view_editor(lv_obj_t* o) {return o;}
}
bool ui_init() {
 ++fake::ui_calls;
 if(fake::popup_on_init) {std::lock_guard lock(gui);object(&display.top);fake::overlay_foreground=false;}
 if(!fake::fail_ui) {std::lock_guard lock(gui);generated=object(&display.screen);}
 return !fake::fail_ui;
}
void ui_deinit() {if(generated) {lv_obj_delete(generated);generated=nullptr;}}
void ui_sync_variables() {}

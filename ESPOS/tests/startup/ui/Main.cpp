#include "Fake.h"
#include "espos_keyboard/Startup.h"
#include <cstdlib>
#include <cstdio>
#include <string>
#include <algorithm>
#ifdef BOOT_THEME_TEST
#include "espos_boot_screen.h"
#endif
using namespace espos::keyboard;
namespace {
unsigned checks=0;
void check(bool okay,const char* expression,int line) {
 ++checks;if(!okay) {std::fprintf(stderr,"FAILED:%d %s\n",line,expression);std::abort();}
}
#define CHECK(x) check(bool(x),#x,__LINE__)
void finish() { CHECK(stop_startup(1000)==ESP_OK);CHECK(startup_status().state==StartupState::Stopped); }
void accepted_is_not_ready() {
 fake::reset();
 CHECK(begin_startup()==ESP_OK);
 CHECK(startup_status().state==StartupState::Starting);
 CHECK(startup_status().error==ESP_ERR_NOT_FINISHED&&fake::inits==0);
 CHECK(begin_startup()==ESP_OK&&fake::creates==1);
 fake::block_board();fake::run();
 CHECK(fake::wait([]{return fake::board_calls.load()!=0;}));
 CHECK(startup_status().state==StartupState::Starting);
 fake::unblock_board();
 CHECK(fake::wait([]{return startup_status().state==StartupState::Ready;}));
 CHECK(startup_status().error==ESP_OK&&fake::ui_calls==1&&fake::deinits==0);
 CHECK(begin_startup()==ESP_OK&&fake::creates==1);
 finish();CHECK(fake::deinits==1&&fake::releases==1);
 CHECK(begin_startup()==ESP_OK);fake::run();
 CHECK(fake::wait([]{return startup_status().state==StartupState::Ready;}));finish();
}
void creation_failure() {
 fake::reset();fake::create_error=ESP_ERR_NO_MEM;
 CHECK(begin_startup()==ESP_ERR_NO_MEM);
 CHECK(startup_status().state==StartupState::Failed&&startup_status().error==ESP_ERR_NO_MEM);
 CHECK(fake::inits==0);finish();CHECK(fake::releases==0);
}
void init_failures() {
 for(unsigned which=0;which<3;++which) {
  fake::reset();
  if(which==0) fake::fail_display=true;
  if(which==1) fake::board_error=ESP_ERR_INVALID_ARG;
  if(which==2) fake::fail_ui=true;
  CHECK(begin_startup()==ESP_OK);fake::run();
  CHECK(fake::wait([]{return startup_status().state==StartupState::Failed;}));
  esp_err_t expected=which==1?ESP_ERR_INVALID_ARG:ESP_ERR_NO_MEM;
#ifdef GENERATED_VARIANT
  if(which==2) expected=ESP_FAIL;
#endif
  CHECK(startup_status().error==expected);
  CHECK(fake::inits==1&&fake::deinits==1&&fake::timer_calls==0);
  CHECK(begin_startup()==ESP_ERR_INVALID_STATE);finish();CHECK(fake::releases==1);
 }
}
void stop_pending() {
 fake::reset();fake::block_board();CHECK(begin_startup()==ESP_OK);fake::run();
 CHECK(fake::wait([]{return fake::board_calls.load()!=0;}));
 CHECK(stop_startup(1)==ESP_ERR_TIMEOUT);
 CHECK(startup_status().state==StartupState::Stopping&&startup_status().error==ESP_ERR_TIMEOUT);
 CHECK(fake::releases==0&&begin_startup()==ESP_ERR_INVALID_STATE);
 fake::unblock_board();
 CHECK(fake::wait([]{return fake::deinits.load()!=0;}));finish();
 CHECK(fake::timer_calls==0&&fake::releases==1);
}
void stop_before_worker() {
 fake::reset();CHECK(begin_startup()==ESP_OK);finish();
 CHECK(fake::inits==0&&fake::deinits==0&&fake::releases==1);
 CHECK(stop_startup()==ESP_OK);
}
void early_screen_and_mailbox() {
 fake::reset();fake::block_board();
 char text[]="Initializing filesystem";
 update_boot_progress(12,text); // Progress may arrive before the panel is ready.
 CHECK(begin_boot_screen()==ESP_OK);
 CHECK(boot_screen_status().state==StartupState::Starting);
 CHECK(startup_status().state==StartupState::Stopped);
 fake::run();CHECK(fake::wait([]{return fake::board_calls.load()!=0;}));
 CHECK(boot_screen_status().state==StartupState::Starting);
 CHECK(fake::input_calls==0&&fake::ui_calls==0&&fake::refresh_calls==0);
 fake::unblock_board();
 CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Ready;}));
 CHECK(fake::refresh_calls>=1&&fake::timer_calls>=1&&fake::boot_visible);
 CHECK(fake::input_calls==0&&fake::ui_calls==0);
 CHECK(fake::boot_text()=="Initializing filesystem"&&fake::max_percent==12);
 CHECK(begin_boot_screen()==ESP_OK&&fake::creates==1);
 update_boot_progress(48,text);text[0]='X';
 CHECK(fake::wait([]{return fake::max_percent.load()==48;}));
 CHECK(fake::boot_text()=="Initializing filesystem");
 update_boot_progress(5,"Starting services");
 CHECK(fake::wait([]{return fake::boot_text()=="Starting services";}));
 CHECK(fake::max_percent==48); // Late status reports cannot move progress back.
 std::string long_status(158,'a');long_status+="\xc3\xa9";
 update_boot_progress(60,long_status.c_str());
 CHECK(fake::wait([]{return fake::max_percent.load()==60;}));
 CHECK(fake::boot_text()==std::string(158,'a')); // Never split a UTF-8 code point.
 update_boot_progress(999,"Ready to start application");
 CHECK(fake::wait([]{return fake::max_percent.load()==100;}));
 CHECK(fake::boot_visible&&fake::ui_calls==0&&!fake::wrong_lvgl_thread);
 finish();CHECK(fake::deinits==1);
 CHECK(boot_screen_status().state==StartupState::Stopped);
}
void handover_and_application_stop() {
 fake::reset();fake::popup_on_init=true;
 CHECK(begin_boot_screen()==ESP_OK);fake::run();
 CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Ready;}));
 CHECK(begin_startup()==ESP_OK);
 CHECK(fake::wait([]{return startup_status().state==StartupState::Ready;}));
 CHECK(fake::wait([]{return fake::overlay_foreground.load();}));
 CHECK(fake::creates==1&&fake::inits==1&&fake::board_calls==1);
 CHECK(fake::input_calls==1&&fake::ui_calls==1&&fake::boot_visible);
 update_boot_progress(90,"Optional service unavailable",true);
 CHECK(fake::wait([]{return fake::boot_error.load();}));
 CHECK(fake::boot_visible&&fake::deinits==0);
 update_boot_progress(100,"ESP-OS ready");finish_boot_screen();
 CHECK(fake::wait([]{return !fake::boot_visible.load();}));
 CHECK(fake::max_percent==100&&!fake::boot_error&&fake::app_deletes==0);
 CHECK(startup_status().state==StartupState::Ready);
 CHECK(stop_application_startup(1000)==ESP_OK);
 CHECK(startup_status().state==StartupState::Stopped&&fake::app_deletes>=1);
 CHECK(boot_screen_status().state==StartupState::Ready&&fake::deinits==0);
 CHECK(begin_boot_screen()==ESP_OK); // Reuse the output task for another boot.
 CHECK(fake::wait([]{return fake::boot_visible.load()&&fake::boot_text()=="Starting ESP-OS";}));
 CHECK(begin_startup()==ESP_OK);
 CHECK(fake::wait([]{return startup_status().state==StartupState::Ready;}));
 CHECK(fake::creates==1&&fake::ui_calls==2);
 CHECK(!fake::wrong_lvgl_thread);finish();
}
void failed_application_retains_screen() {
 for(unsigned which=0;which<2;++which) {
  fake::reset();
  if(which==0) fake::input_error=ESP_FAIL;else fake::fail_ui=true;
  CHECK(begin_boot_screen()==ESP_OK);fake::run();
  CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Ready;}));
  CHECK(begin_startup()==ESP_OK);
  CHECK(fake::wait([]{return startup_status().state==StartupState::Failed;}));
  CHECK(fake::wait([]{return fake::boot_error.load();}));
  CHECK(boot_screen_status().state==StartupState::Ready&&fake::deinits==0);
  CHECK(fake::boot_visible&&fake::boot_text()=="Application UI initialization failed");
  CHECK(which==0?fake::ui_calls==0:fake::ui_calls==1);
  CHECK(stop_application_startup(1000)==ESP_OK);
  CHECK(fake::boot_visible&&fake::deinits==0&&!fake::wrong_lvgl_thread);
  finish();
 }
}
void failed_boot_allocation() {
 fake::reset();fake::fail_boot_alloc=true;
 CHECK(begin_boot_screen()==ESP_OK);fake::run();
 CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Failed;}));
 CHECK(boot_screen_status().error==ESP_ERR_NO_MEM);
 CHECK(fake::ui_calls==0&&fake::input_calls==0&&fake::deinits==1);
 finish();
}
void cancel_pending_application() {
 fake::reset();
 CHECK(begin_boot_screen()==ESP_OK);
 CHECK(begin_startup()==ESP_OK);
 CHECK(stop_application_startup(0)==ESP_OK); // Request is queued, no borrowers yet.
 fake::run();CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Ready;}));
 CHECK(startup_status().state==StartupState::Stopped);
 CHECK(fake::input_calls==0&&fake::ui_calls==0&&fake::boot_visible);
 finish();
}
void theme_configuration() {
 fake::reset();CHECK(begin_boot_screen()==ESP_OK);fake::run();
 CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Ready;}));
 const auto theme=fake::theme();
 CHECK(theme.title_width<=theme.width-64&&theme.title_height==32&&theme.title_max_lines==1);
#ifdef BOOT_THEME_TEST
 CHECK(theme.title_long_mode==LV_LABEL_LONG_MODE_DOTS);
#else
 CHECK(theme.title_long_mode==1); // Fake LVGL's ellipsis mode.
#endif
#ifdef BOOT_THEME_TEST
 CHECK(theme.title==ESPOS_BOOT_TITLE&&theme.background==ESPOS_BOOT_BACKGROUND_COLOR);
 CHECK(theme.title_color==ESPOS_BOOT_TITLE_COLOR&&theme.text_color==ESPOS_BOOT_TEXT_COLOR);
 CHECK(theme.muted==ESPOS_BOOT_MUTED_COLOR&&theme.bar_background==ESPOS_BOOT_BAR_BACKGROUND_COLOR);
 CHECK(theme.bar==ESPOS_BOOT_BAR_COLOR&&theme.percent_color==ESPOS_BOOT_BAR_COLOR);
 CHECK(theme.has_logo&&theme.logo_data==test_logo_pixels.data()); // Descriptor uses the original flash array.
 CHECK(theme.logo_data[0]==0x33&&theme.logo_data[1]==0x22&&theme.logo_data[2]==0x11&&theme.logo_data[3]==0xff);
 const int sizes[][2]={{800,480},{1024,600},{600,1024},{480,800}};
 for(const auto& size:sizes) {
  fake::resize(size[0],size[1]);
  const auto expected_scale=std::min(320u*256/test_logo_width,
      static_cast<unsigned>(std::min(128,size[1]/4))*256/test_logo_height);
  CHECK(fake::wait([&] {const auto t=fake::theme();return t.width==size[0]&&t.height==size[1]&&t.logo_scale==expected_scale;}));
  const auto fitted=fake::theme();
  CHECK(fitted.logo_width==test_logo_width&&fitted.logo_height==test_logo_height&&fitted.logo_scale>0);
  CHECK(fitted.logo_width*fitted.logo_scale<=320u*256);
  CHECK(fitted.logo_height*fitted.logo_scale<=static_cast<unsigned>(std::min(128,size[1]/4))*256);
  CHECK(fitted.logo_x==0&&size[1]/2+fitted.logo_y-static_cast<int>(fitted.logo_height*fitted.logo_scale/512)>=0);
  CHECK(fitted.logo_y+static_cast<int>(fitted.logo_height*fitted.logo_scale/512)<fitted.title_y-16);
  CHECK(fitted.bar_y>fitted.status_y+24&&size[1]/2+fitted.percent_y+16<size[1]);
 }
 update_boot_progress(37,"Theme is still showing live progress");
 CHECK(fake::wait([]{const auto t=fake::theme();return t.fill_width==t.rail_width*37/100;}));
 CHECK(fake::boot_text()=="Theme is still showing live progress");
 update_boot_progress(88,"Themed startup failure",true);
 CHECK(fake::wait([]{return fake::boot_error.load();}));
 const auto error=fake::theme();
 CHECK(error.bar==ESPOS_BOOT_ERROR_COLOR&&error.percent_color==ESPOS_BOOT_ERROR_COLOR);
 CHECK(error.title==ESPOS_BOOT_TITLE&&error.background==ESPOS_BOOT_BACKGROUND_COLOR&&error.has_logo);
#else
 CHECK(theme.title=="ESP-OS"&&theme.background==0x091722);
 CHECK(theme.title_color==0xf1f7fb&&theme.text_color==0xd4e0e8);
 CHECK(theme.muted==0x7e9aa9&&theme.bar_background==0x203542&&theme.bar==0x45cdb1);
 CHECK(!theme.has_logo&&theme.title_y==-96&&theme.status_y==8&&theme.bar_y==60&&theme.percent_y==96);
#endif
 CHECK(!fake::wrong_lvgl_thread);finish();
#ifdef BOOT_THEME_TEST
 fake::reset();fake::fail_logo_alloc=true;
 CHECK(begin_boot_screen()==ESP_OK);fake::run();
 CHECK(fake::wait([]{return boot_screen_status().state==StartupState::Failed;}));
 CHECK(boot_screen_status().error==ESP_ERR_NO_MEM&&fake::deinits==1&&fake::ui_calls==0);
 finish();
#endif
}
}
int main() {
 accepted_is_not_ready();creation_failure();init_failures();stop_pending();stop_before_worker();
 early_screen_and_mailbox();handover_and_application_stop();
 failed_application_retains_screen();failed_boot_allocation();cancel_pending_application();
 theme_configuration();
 std::printf("UI startup: %u checks passed\n",checks);
}

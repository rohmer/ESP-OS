#include "espos_keyboard/WifiSetup.h"
#include "lv_advanced_keyboard.h"
#include "lvgl.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace espos::keyboard;
namespace {
unsigned checks;
#define CHECK(value) do {++checks; if(!(value)) {std::fprintf(stderr,"Wi-Fi screen check failed at line %d: %s\n",__LINE__,#value);std::exit(1);}} while(0)
WifiSetupSnapshot state;
unsigned scans, connections;
std::vector<std::uint8_t> submitted_ssid;
std::string submitted_password;
std::vector<std::uint32_t> pixels;
int width = 800, height = 480;
std::uint32_t ticks;
std::uint32_t tick() {return ticks;}
void snapshot(void*, WifiSetupSnapshot& out) {out = state;}
esp_err_t scan(void*) {++scans;state.scanning = true;++state.revision;return ESP_OK;}
esp_err_t connect(void*,const std::uint8_t* ssid,std::size_t length,const char* password,std::size_t size) {
    ++connections;submitted_ssid.assign(ssid,ssid+length);submitted_password.assign(password,size);
    state.state=WifiSetupState::Connecting;std::snprintf(state.status,sizeof(state.status),"Checking Wi-Fi credentials...");++state.revision;return ESP_OK;
}
WifiSetupBackend callbacks{nullptr,snapshot,scan,connect};
void flush(lv_display_t* display,const lv_area_t* area,std::uint8_t* bytes) {
    const auto* input=reinterpret_cast<const std::uint32_t*>(bytes);
    const auto stride=area->x2-area->x1+1;
    for(int y=area->y1;y<=area->y2;++y)
        for(int x=area->x1;x<=area->x2;++x) {
            if(x>=0&&x<width&&y>=0&&y<height)pixels[std::size_t(y)*width+x]=input[std::size_t(y-area->y1)*stride+x-area->x1];
        }
    lv_display_flush_ready(display);
}
void update(lv_display_t* display) {ticks+=25;(void)poll_wifi_setup(display);lv_obj_update_layout(lv_display_get_layer_top(display));lv_timer_handler();lv_refr_now(display);}
lv_obj_t* by_label(lv_obj_t* root,const char* text) {
    if(lv_obj_check_type(root,&lv_label_class)&&std::strcmp(lv_label_get_text(root),text)==0)return root;
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* match=by_label(lv_obj_get_child(root,static_cast<std::int32_t>(i)),text))return match;
    return nullptr;
}
lv_obj_t* button(lv_obj_t* root,const char* text) {auto* caption=by_label(root,text);CHECK(caption);return lv_obj_get_parent(caption);}
lv_obj_t* label_starting(lv_obj_t* root,const char* prefix) {
    if(lv_obj_check_type(root,&lv_label_class)&&std::strncmp(lv_label_get_text(root),prefix,std::strlen(prefix))==0)return root;
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* match=label_starting(lv_obj_get_child(root,static_cast<std::int32_t>(i)),prefix))return match;
    return nullptr;
}
lv_obj_t* signal(lv_obj_t* row) {
    CHECK(lv_obj_get_child_count(row)==2);
    auto* icon=lv_obj_get_child(row,1);CHECK(icon);
    CHECK(!lv_obj_check_type(icon,&lv_label_class));
    CHECK(lv_obj_get_width(icon)<=32&&lv_obj_get_height(icon)<=32);
    return icon;
}
unsigned active_bars(lv_obj_t* icon) {
    lv_area_t area;lv_obj_get_coords(icon,&area);
    CHECK(area.x1>=0&&area.y1>=0&&area.x2<width&&area.y2<height);
    unsigned bars=0;bool previous=false;
    for(int x=area.x1;x<=area.x2;++x) {
        bool active=false;
        for(int y=area.y1;y<=area.y2;++y)
            active|=(pixels[std::size_t(y)*width+x]&0xffffffu)==0x45cdb1u;
        if(active&&!previous)++bars;
        previous=active;
    }
    return bars;
}
void check_signal(lv_obj_t* root,const char* caption,unsigned bars) {
    auto* row=button(root,caption);
    auto* icon=signal(row);
    CHECK(active_bars(icon)==bars);
    auto* label=lv_obj_get_child(row,0);CHECK(lv_obj_check_type(label,&lv_label_class));
    CHECK(!std::strstr(lv_label_get_text(label),"dBm"));
    lv_area_t text_area,icon_area;lv_obj_get_coords(label,&text_area);lv_obj_get_coords(icon,&icon_area);
    CHECK(text_area.x2<icon_area.x1);
}
lv_obj_t* field(lv_obj_t* root,unsigned& index,unsigned desired) {
    if(lv_obj_check_type(root,&lv_textarea_class)) {if(index++==desired)return root;}
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* match=field(lv_obj_get_child(root,static_cast<std::int32_t>(i)),index,desired))return match;
    return nullptr;
}
lv_obj_t* field(lv_obj_t* root,unsigned desired) {unsigned index=0;auto* match=field(root,index,desired);CHECK(match);return match;}
lv_obj_t* keyboard(lv_obj_t* root) {
    if(lv_advanced_keyboard_is_instance(root))return root;
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* match=keyboard(lv_obj_get_child(root,static_cast<std::int32_t>(i))))return match;
    return nullptr;
}
void click(lv_obj_t* object) {CHECK(lv_obj_send_event(object,LV_EVENT_CLICKED,nullptr)==LV_RESULT_OK);}
lv_indev_data_t pointer_data;
void read_pointer(lv_indev_t*,lv_indev_data_t* data) {*data=pointer_data;}
void tap(lv_display_t* display,lv_obj_t* object) {
    lv_area_t area;lv_obj_get_coords(object,&area);
    pointer_data={};pointer_data.point.x=(area.x1+area.x2)/2;pointer_data.point.y=(area.y1+area.y2)/2;
    auto* input=lv_indev_create();CHECK(input);
    lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);lv_indev_set_display(input,display);lv_indev_set_read_cb(input,read_pointer);
    pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(input);
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(input);
    lv_indev_delete(input);
}
void network(unsigned index,const char* text,int strength,bool secure=true) {
    CHECK(index<wifi_setup_max_networks);auto& item=state.networks[index];item={};
    item.ssid_length=static_cast<std::uint8_t>(std::strlen(text));std::memcpy(item.ssid,text,item.ssid_length);
    item.rssi=static_cast<std::int8_t>(strength);item.secured=secure;
}
void screenshot(const char* path) {
    if(!path)return;
    std::ofstream file(path,std::ios::binary);CHECK(bool(file));
    const std::uint32_t offset=54,bytes=offset+static_cast<std::uint32_t>(width*height*4),zero=0,header=40;
    const std::uint16_t signature=0x4d42,planes=1,bits=32;
    const std::int32_t w=width,h=-height;
    file.write(reinterpret_cast<const char*>(&signature),2);file.write(reinterpret_cast<const char*>(&bytes),4);
    file.write(reinterpret_cast<const char*>(&zero),4);file.write(reinterpret_cast<const char*>(&offset),4);
    file.write(reinterpret_cast<const char*>(&header),4);file.write(reinterpret_cast<const char*>(&w),4);file.write(reinterpret_cast<const char*>(&h),4);
    file.write(reinterpret_cast<const char*>(&planes),2);file.write(reinterpret_cast<const char*>(&bits),2);
    for(unsigned i=0;i<6;++i)file.write(reinterpret_cast<const char*>(&zero),4);
    file.write(reinterpret_cast<const char*>(pixels.data()),static_cast<std::streamsize>(pixels.size()*4));
}
}

int main(int argc,char** argv) {
    const char* capture=nullptr;bool show_password=false;
    for(int i=1;i<argc;++i) {
        const std::string argument=argv[i];
        if(argument=="--screenshot"&&i+1<argc)capture=argv[++i];
        else if(argument=="--password")show_password=true;
        else if(argument=="--portrait") {width=480;height=800;}
        else if(argument=="--wide") {width=1024;height=600;}
        else if(argument=="--portrait-wide") {width=600;height=1024;}
        else {std::fprintf(stderr,"Unknown preview option: %s\n",argv[i]);return 2;}
    }
    lv_init();lv_tick_set_cb(tick);
    auto* display=lv_display_create(width,height);CHECK(display);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    std::vector<std::uint32_t> buffer(std::size_t(width)*height);
    pixels.resize(buffer.size());lv_display_set_buffers(display,buffer.data(),nullptr,static_cast<std::uint32_t>(buffer.size()*4),LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display,flush);
    CHECK(!poll_wifi_setup(display));
    configure_wifi_setup_backend(callbacks);
    state.state=WifiSetupState::ConnectingSaved;
    CHECK(!poll_wifi_setup(display));
    state.state=WifiSetupState::ChooseNetwork;state.revision=1;
    constexpr char long_ssid[]="WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW";
    network(0,"Home Wi-Fi",-41);network(1,"Guest network",-66,false);network(2,"Office",-85);
    network(3,long_ssid,-56);state.network_count=4;
    std::snprintf(state.status,sizeof(state.status),"Select a network to continue.");
    update(display);CHECK(scans==1);
    auto* root=lv_obj_get_child(lv_display_get_layer_top(display),-1);CHECK(root);
    CHECK(lv_obj_get_width(root)==width&&lv_obj_get_height(root)==height);
    CHECK(by_label(root,"Home Wi-Fi   Secured"));
    state.scanning=false;++state.revision;update(display);
    check_signal(root,"Home Wi-Fi   Secured",4);
    check_signal(root,"Guest network   Open",2);
    check_signal(root,"Office   Secured",1);
    // The 32-byte SSID must leave a separate right-hand icon area, even when
    // its text requires ellipsis on the narrower portrait display.
    auto* long_caption=label_starting(root,"WWWWWWWW");CHECK(long_caption);
    auto* long_icon=signal(lv_obj_get_parent(long_caption));
    CHECK(lv_label_get_long_mode(long_caption)==LV_LABEL_LONG_MODE_DOTS);
    CHECK(lv_obj_get_height(long_caption)==lv_font_get_line_height(lv_obj_get_style_text_font(long_caption,LV_PART_MAIN)));
    CHECK(active_bars(long_icon)==3);
    lv_area_t caption_area,icon_area;lv_obj_get_coords(long_caption,&caption_area);lv_obj_get_coords(long_icon,&icon_area);
    CHECK(caption_area.x2<icon_area.x1);
    // Exercise every threshold edge, including a scan update whose network
    // count and revision are unchanged. The displayed bars must follow RSSI.
    const struct {int rssi;unsigned bars;} strengths[]={{-100,1},{-76,1},{-75,2},{-66,2},{-65,3},{-56,3},{-55,4},{-10,4}};
    for(const auto& strength:strengths) {
        state.networks[0].rssi=static_cast<std::int8_t>(strength.rssi);update(display);
        check_signal(root,"Home Wi-Fi   Secured",strength.bars);
    }
    state.networks[0].rssi=-41;update(display);
    auto* shared_keyboard=keyboard(root);CHECK(shared_keyboard);
    CHECK(!lv_advanced_keyboard_get_autocorrect(shared_keyboard));
    CHECK(!lv_advanced_keyboard_get_predictor(shared_keyboard));
    if(capture&&!show_password) {screenshot(capture);close_wifi_setup();lv_deinit();return 0;}
    // An actual LVGL pointer press/release over the icon must select its row;
    // the decorative signal widget must not intercept the network tap.
    tap(display,signal(button(root,"Home Wi-Fi   Secured")));update(display);
    CHECK(std::strcmp(lv_textarea_get_text(field(root,0)),"Home Wi-Fi")==0);
    auto* password=field(root,1);CHECK(lv_textarea_get_password_mode(password));
    CHECK(lv_advanced_keyboard_get_textarea(shared_keyboard)==password);
    CHECK(lv_obj_has_state(field(root,0),LV_STATE_DISABLED));
    CHECK(lv_obj_is_visible(shared_keyboard));
    // Exercise the actual shared key event path, not an LVGL stock keyboard.
    auto* key=by_label(shared_keyboard,"a");if(!key)key=by_label(shared_keyboard,"A");CHECK(key);
    click(lv_obj_get_parent(key));
    CHECK(std::strlen(lv_textarea_get_text(password))==1);
    lv_textarea_set_text(password,"");
    CHECK(lv_obj_send_event(lv_obj_get_parent(key),LV_EVENT_PRESSED,nullptr)==LV_RESULT_OK);
    ticks+=1100;lv_timer_handler();
    auto* variant_popup=lv_obj_get_child(lv_display_get_layer_top(display),-1);
    CHECK(variant_popup!=root);
    update(display);
    CHECK(lv_obj_get_child(lv_display_get_layer_top(display),-1)==variant_popup);
    // Selecting a variant deletes its popup during dispatch, so INVALID is a
    // normal LVGL result for that now-deleted event target.
    (void)lv_obj_send_event(button(variant_popup,"á"),LV_EVENT_CLICKED,nullptr);
    CHECK(std::strcmp(lv_textarea_get_text(password),"á")==0);
    lv_textarea_set_text(password,"password123!");
    if(capture) {update(display);screenshot(capture);close_wifi_setup();lv_deinit();return 0;}
    auto* show=button(root,"Show");lv_obj_set_checked(show,true);lv_obj_send_event(show,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(!lv_textarea_get_password_mode(password));lv_obj_set_checked(show,false);lv_obj_send_event(show,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(lv_textarea_get_password_mode(password));
    click(button(root,"Connect"));update(display);
    CHECK(connections==1&&submitted_password=="password123!");
    CHECK(std::string(submitted_ssid.begin(),submitted_ssid.end())=="Home Wi-Fi");
    CHECK(std::strcmp(lv_textarea_get_text(password),"")==0);
    CHECK(lv_obj_has_state(button(root,"Connect"),LV_STATE_DISABLED));
    state.state=WifiSetupState::Error;state.error=ESP_FAIL;std::snprintf(state.status,sizeof(state.status),"Could not connect. Check the password and try again.");++state.revision;
    update(display);CHECK(!lv_obj_has_state(password,LV_STATE_DISABLED));CHECK(by_label(root,state.status));
    click(button(root,"Networks"));update(display);
    click(button(root,"Other network"));update(display);
    auto* ssid=field(root,0);password=field(root,1);CHECK(!lv_obj_has_state(ssid,LV_STATE_DISABLED));
    lv_textarea_set_text(ssid,"Hidden network");lv_textarea_set_text(password,"correct password");
    click(button(root,"Connect"));update(display);
    CHECK(connections==2&&std::string(submitted_ssid.begin(),submitted_ssid.end())=="Hidden network");
    state.state=WifiSetupState::Connected;++state.revision;update(display);
    CHECK(lv_obj_get_child_count(lv_display_get_layer_top(display))==0);
    state.state=WifiSetupState::ChooseNetwork;state.network_count=1;state.networks[0]={};state.networks[0].ssid[0]=0xff;state.networks[0].ssid_length=1;state.networks[0].rssi=-50;++state.revision;
    update(display);root=lv_obj_get_child(lv_display_get_layer_top(display),-1);
    check_signal(root,"SSID FF   Secured",4);
    click(button(root,"SSID FF   Secured"));update(display);
    lv_textarea_set_text(field(root,1),"raw network");click(button(root,"Connect"));
    CHECK(submitted_ssid.size()==1&&submitted_ssid[0]==0xff);
    close_wifi_setup();configure_wifi_setup_backend({});CHECK(!poll_wifi_setup(display));CHECK(wifi_setup_status()==ESP_OK);
    lv_deinit();std::printf("Actual LVGL Wi-Fi setup: %u checks passed at %dx%d\n",checks,width,height);return 0;
}

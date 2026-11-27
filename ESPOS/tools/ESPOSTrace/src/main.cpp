#include "TraceViewer.h"
#include "DesktopHost.h"
#include "Settings.h"
#include <lvgl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
std::uint32_t tick() {
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
void flush(lv_display_t* display,const lv_area_t*,std::uint8_t*){lv_display_flush_ready(display);}
int run(const std::vector<std::string>& args) {
    bool headless=false,demo=false,smoke=false;
    std::filesystem::path trace,screenshot;
    std::string port;unsigned baud=115200,qemu_port=0;
    unsigned qemu_default_port=espos::creator::load_qemu_trace_port_setting(espos::creator::default_settings_path());
    double capture_seconds=0;std::size_t min_events=0;
    for(std::size_t i=1;i<args.size();++i) {
        const auto& key=args[i];
        const auto value=[&]()->const std::string&{if(++i>=args.size())throw std::runtime_error("Missing value for "+key);return args[i];};
        if(key=="--headless")headless=true;
        else if(key=="--demo")demo=true;
        else if(key=="--smoke-test")smoke=true;
        else if(key=="--trace")trace=std::filesystem::u8path(value());
        else if(key=="--screenshot")screenshot=std::filesystem::u8path(value());
        else if(key=="--serial-port")port=value();
        else if(key=="--qemu-port") {const auto v=value();std::size_t used=0;const auto number=std::stoul(v,&used);if(used!=v.size()||number==0||number>65535)throw std::runtime_error("QEMU port must be from 1 to 65535");qemu_port=static_cast<unsigned>(number);}
        else if(key=="--qemu-default-port") {const auto v=value();std::size_t used=0;const auto number=std::stoul(v,&used);if(used!=v.size()||number==0||number>65535)throw std::runtime_error("QEMU port must be from 1 to 65535");qemu_default_port=static_cast<unsigned>(number);}
        else if(key=="--capture-seconds") {const auto v=value();std::size_t used=0;capture_seconds=std::stod(v,&used);if(used!=v.size()||!std::isfinite(capture_seconds)||capture_seconds<0.1||capture_seconds>3600)throw std::runtime_error("Capture duration must be from 0.1 to 3600 seconds");}
        else if(key=="--min-events") {const auto v=value();std::size_t used=0;const auto count=std::stoull(v,&used);if(used!=v.size()||count>250000)throw std::runtime_error("Minimum events must be from 0 to 250000");min_events=static_cast<std::size_t>(count);}
        else if(key=="--baud") {const auto v=value();std::size_t used=0;const auto rate=std::stoul(v,&used);if(used!=v.size()||rate>4000000||rate==0)throw std::runtime_error("Invalid serial baud rate");baud=static_cast<unsigned>(rate);}
        else if(key=="--help"||key=="-h"){
            std::cout<<"ESP-OS Trace\n  --trace FILE     Open an ESP-OS .etrace file or captured console log\n  --demo           Show the simulated example capture\n  --serial-port PORT --baud RATE  Prefill serial controls (does not connect)\n  --qemu-default-port PORT Prefill the QEMU port without connecting (default 45678)\n  --qemu-port PORT Connect to the running QEMU trace relay at 127.0.0.1\n  --capture-seconds N --min-events N  Timed live-capture verification\n  --headless --screenshot FILE.bmp  Render without a window\n  --smoke-test     Check timeline navigation and filtering\n";return 0;
        } else throw std::runtime_error("Unknown option: "+key);
    }
    if(qemu_port&&(demo||!trace.empty()))throw std::runtime_error("Choose live QEMU capture or a file/demo source");
    if((capture_seconds>0||min_events)&&!qemu_port)throw std::runtime_error("Timed capture requires --qemu-port");
    if(qemu_port&&(headless||smoke||!screenshot.empty())&&capture_seconds==0)capture_seconds=3;
    lv_init();std::vector<std::uint8_t> pixels;lv_display_t* display=nullptr;
    if(headless){
        lv_tick_set_cb(tick);display=lv_display_create(1440,1000);pixels.resize(1440*1000*4);
        lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
        lv_display_set_buffers(display,pixels.data(),nullptr,static_cast<std::uint32_t>(pixels.size()),LV_DISPLAY_RENDER_MODE_FULL);
        lv_display_set_flush_cb(display,flush);
    } else if(!espos::creator::create_desktop(1440,1000,"ESP-OS Trace"))throw std::runtime_error("Unable to create the LVGL trace display");
    lv_lock();
    auto viewer=std::make_unique<espos::trace::TraceViewer>(port,baud);
    viewer->prefill_qemu_port(qemu_default_port);
    if(demo)viewer->demo();
    if(!trace.empty()&&!viewer->load(trace)){viewer.reset();lv_unlock();if(!headless)espos::creator::close_desktop();throw std::runtime_error("Could not load trace: "+trace.u8string());}
    if(qemu_port)viewer->connect_qemu(qemu_port);
    if(smoke&&!qemu_port)viewer->verify_interactions();
    lv_unlock();
    const auto start=std::chrono::steady_clock::now();int result=0;
    while(headless||espos::creator::desktop_running()) {
        lv_lock();viewer->poll();lv_unlock();lv_timer_handler();
        const auto elapsed=std::chrono::steady_clock::now()-start;
        const bool timed = capture_seconds>0;
        if((timed||headless||smoke||!screenshot.empty())&&elapsed>std::chrono::duration<double>(timed?capture_seconds:0.6)){
            if(qemu_port){
                const auto error=viewer->capture_error();
                if(!error.empty()){std::cerr<<error<<'\n';result=1;}
                if(viewer->event_count()<min_events){std::cerr<<"Live capture retained "<<viewer->event_count()<<" events; expected at least "<<min_events<<'\n';result=1;}
                if(smoke&&result==0){
                    if(!viewer->event_count()){std::cerr<<"No QEMU trace events received\n";result=1;}
                    else {lv_lock();viewer->verify_interactions();lv_unlock();lv_timer_handler();}
                }
            }
            if(!screenshot.empty()&&!espos::creator::save_screenshot(screenshot)){std::cerr<<"Could not save trace screenshot\n";result=1;}
            std::cout<<"ESPOS_TRACE_VIEWER_READY: "<<viewer->event_count()<<" events\n";
            break;
        }
        if(headless)std::this_thread::sleep_for(std::chrono::milliseconds(5));else espos::creator::desktop_tick();
    }
    lv_lock();viewer.reset();lv_unlock();
    if(!headless)espos::creator::close_desktop();else lv_display_delete(display);
    return result;
}
int safe_run(const std::vector<std::string>& args){try{return run(args);}catch(const std::exception& e){std::cerr<<"ESP-OS Trace: "<<e.what()<<'\n';return 1;}}
}
#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    int count=0;auto* raw=CommandLineToArgvW(GetCommandLineW(),&count);if(!raw)return 1;
    std::vector<std::string> args;
    for(int i=0;i<count;++i){int n=WideCharToMultiByte(CP_UTF8,0,raw[i],-1,nullptr,0,nullptr,nullptr);std::string s(static_cast<std::size_t>(n),'\0');WideCharToMultiByte(CP_UTF8,0,raw[i],-1,s.data(),n,nullptr,nullptr);s.pop_back();args.push_back(std::move(s));}
    LocalFree(raw);return safe_run(args);
}
#else
int main(int argc,char** argv){return safe_run(std::vector<std::string>(argv,argv+argc));}
#endif

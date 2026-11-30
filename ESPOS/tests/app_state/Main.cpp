#include <espos/AppState.h>
#ifdef TEST_LVGL_BINDINGS
#include <espos/LvglBindings.h>
#endif
#include <array>
#include <atomic>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
using namespace espos::state;
namespace {
void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
struct Received {std::string value,key;std::size_t count{};std::thread::id thread;Bus* bus{};std::uint32_t token{};};
void receive(void* context,const Event& event)noexcept{auto& r=*static_cast<Received*>(context);r.value=event.text();r.key=event.name();++r.count;r.thread=std::this_thread::get_id();}
void removeSelf(void* context,const Event&)noexcept{auto& r=*static_cast<Received*>(context);++r.count;r.bus->unsubscribe(r.token);}
bool command(void* context,std::string_view key,std::string_view value)noexcept{auto& r=*static_cast<Received*>(context);r.key=key;r.value=value;++r.count;return true;}
void run(std::string_view name) {
    Bus bus;check(static_cast<bool>(bus.begin(16)),"begin");
    if(name=="bounds") {
        check(!bus.begin(0)&&!bus.begin(129)&&!bus.begin(32),"capacity enforcement");
        check(!bus.publish("","")&&!bus.publish("x/#","a")&&!bus.publish("x",std::string(512,'a')),"bounded publication");
        check(!bus.publish("x",std::string("bad\0data",8))&&!bus.publish("x","\xc0\xaf"),"NUL and invalid UTF8");
        check(static_cast<bool>(bus.publish("x","Grüße Ελληνικά")),"UTF8 state");
        std::uint32_t token{};check(!bus.subscribe("a/+",receive,nullptr,token)&&!bus.subscribe("a/#/b",receive,nullptr,token),"filter validation");
    } else if(name=="queue") {
        Received r;std::uint32_t id{};check(static_cast<bool>(bus.subscribe("#",receive,&r,id)),"subscribe");
        check(static_cast<bool>(bus.publish("a","old"))&&static_cast<bool>(bus.publish("a","latest")),"coalescing");
        check(bus.status().queued==1&&bus.status().coalesced==1,"latest retained");bus.dispatch();check(r.value=="latest","correct latest");
        for(unsigned i=0;i<16;++i)check(static_cast<bool>(bus.publish(std::to_string(i),"v")),"fill");
        check(bus.publish("overflow","v").error==Error::QueueFull,"bounded overflow");
        check(static_cast<bool>(bus.publish("0","new")),"coalesce full queue");check(bus.dispatch(2)==2&&bus.status().queued==14,"dispatch budget");
    } else if(name=="subscriptions") {
        Received r;r.bus=&bus;check(static_cast<bool>(bus.subscribe("room/#",removeSelf,&r,r.token)),"self subscription");
        check(static_cast<bool>(bus.publish("room/temp","1"))&&static_cast<bool>(bus.publish("room/humidity","2")),"publish multiple");
        bus.dispatch();check(r.count==1,"self unsubscribe prevents later use");
        check(matches("room/#","room")&&matches("room/#","room/temp")&&!matches("room/#","roommate"),"prefix boundary");
        std::array<Received,32> contexts;for(auto& c:contexts){std::uint32_t token{};check(static_cast<bool>(bus.subscribe("#",receive,&c,token)),"fill subscriptions");}
        std::uint32_t token{};check(bus.subscribe("#",receive,&r,token).error==Error::SubscriptionFull,"subscription cap");
    } else if(name=="concurrency") {
        Received r;std::uint32_t id{};check(static_cast<bool>(bus.subscribe("#",receive,&r,id)),"subscriber");
        std::atomic<bool> good{true};std::vector<std::thread> producers;
        for(unsigned t=0;t<8;++t)producers.emplace_back([&,t]{for(unsigned i=0;i<128;++i)if(!bus.publish(std::to_string(t),std::to_string(i)))good=false;});
        for(auto& t:producers)t.join();check(good&&bus.status().queued==8&&bus.status().accepted==1024,"concurrent bounded copies");
        std::thread consumer([&]{bus.dispatch();check(r.thread==std::this_thread::get_id(),"delivery on consumer");});consumer.join();check(r.count==8&&r.value=="127","latest per producer");
    } else if(name=="commands") {
        Received r;check(!bus.command("relay","true"),"no sink failure");bus.setCommandSink(command,&r);
        check(bus.command("relay","true")&&bus.command("relay","false"),"commands sink");check(r.count==2&&r.value=="false","command order");
        check(bus.status().queued==2,"commands not coalesced");check(!bus.command("bad/#","x"),"command topic validation");
    } else if(name=="lifecycle") {
        bus.stop();check(bus.publish("a","b").error==Error::NotStarted,"stopped publish");
        check(static_cast<bool>(bus.begin(1))&&bus.status().subscriptions==0,"restart");bus.stop();bus.stop();
    } else if(name=="lvgl") {
#ifdef TEST_LVGL_BINDINGS
        std::cerr<<"LVGL init\n";lv_init();std::cerr<<"LVGL display\n";auto* display=lv_display_create(320,240);check(display!=nullptr,"display");
        auto* label=lv_label_create(lv_screen_active());auto* slider=lv_slider_create(lv_screen_active());auto* toggle=lv_switch_create(lv_screen_active());
        std::cerr<<"LVGL widgets created\n";Received sent;bus.setCommandSink(command,&sent);
        {
            LvglBindings bindings(bus);
            std::cerr<<"Binding label\n";
            check(static_cast<bool>(bindings.bind(label,WidgetKind::Label,"temp")),"label binding");
            std::cerr<<"Binding slider\n";
            check(static_cast<bool>(bindings.bind(slider,WidgetKind::Slider,"level","level/set")),"slider binding");
            std::cerr<<"Binding switch\n";
            check(static_cast<bool>(bindings.bind(toggle,WidgetKind::Switch,"relay","relay/set")),"switch binding");
            check(!bindings.bind(label,WidgetKind::Bar,"bad"),"reject wrong type/duplicate");
            std::cerr<<"Publishing\n";(void)bus.publish("temp","23 °C",Origin::Remote);(void)bus.publish("level","72",Origin::Remote);(void)bus.publish("relay","ON",Origin::Remote);std::cerr<<"Polling\n";bindings.poll();std::cerr<<"Polled\n";
            check(std::strcmp(lv_label_get_text(label),"23 °C")==0&&lv_slider_get_value(slider)==72&&lv_obj_has_state(toggle,LV_STATE_CHECKED),"widget states");
            check(sent.count==0,"remote state does not echo commands");lv_slider_set_value(slider,33,LV_ANIM_OFF);lv_obj_send_event(slider,LV_EVENT_VALUE_CHANGED,nullptr);
            check(sent.key=="level/set"&&sent.value=="33","UI command");
            std::cerr<<"Deleting toggle\n";lv_obj_delete(toggle);std::cerr<<"Deleted toggle\n";(void)bus.publish("relay","OFF");bindings.poll();check(bus.status().subscriptions==2,"deleted widget unsubscribed");
            bindings.unbind(slider);lv_obj_send_event(slider,LV_EVENT_VALUE_CHANGED,nullptr);check(sent.count==1,"all callbacks detached");
        }
        check(bus.status().subscriptions==0,"binding destruction");lv_display_delete(display);
        // The desktop Win32 LVGL backend owns a process-lifetime platform
        // helper. It has no headless message-pump shutdown contract.
#else
        throw std::runtime_error("LVGL fixture required to verify bindings");
#endif
    } else throw std::runtime_error("unknown scenario");
}
}
int main(int argc,char**argv){try{check(argc==2,"scenario");run(argv[1]);std::cout<<argv[1]<<" passed\n";return 0;}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}

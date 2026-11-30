#include "NetworkServices.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using namespace espos::network_services;
namespace {
unsigned checks{};
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x);std::exit(1);}}while(0)
struct Backend final:detail::Backend {
    unsigned submissions{},polls{},starts{},stops{},dns_polls{};
    esp_err_t dns{ESP_ERR_NOT_FINISHED},submit_error{ESP_OK},start_error{ESP_OK},poll_error{ESP_OK},stop_error{ESP_OK};
    Network submitted{},announced{};
    std::vector<unsigned> order;
    esp_err_t submit_ddns(const DdnsSettings& settings,const Network& network) noexcept override {
        CHECK(settings.allow_unsigned_updates);++submissions;submitted=network;order.push_back(1);return submit_error;
    }
    esp_err_t poll_ddns() noexcept override {++dns_polls;return dns;}
    esp_err_t start_upnp(const UpnpSettings&,const Network& network,std::uint64_t) noexcept override {
        ++starts;announced=network;order.push_back(2);return start_error;
    }
    esp_err_t poll_upnp(std::uint64_t) noexcept override {++polls;return poll_error;}
    esp_err_t stop_upnp() noexcept override {++stops;order.push_back(3);return stop_error;}
};
Settings settings(){Settings s;s.ddns={true,"192.0.2.53","lan.example","panel.lan.example",53,300,60,3000,true,true};
    s.upnp={true,"ESP-OS panel",8080,1800};return s;}
Network network(std::uint32_t generation=1,unsigned last=10){Network n{true,{192,0,2,static_cast<std::uint8_t>(last)},{'s','t','1','\0'},generation};return n;}
struct Fixture {Backend backend;detail::Controller controller{backend};Fixture(){CHECK(controller.begin(settings())==ESP_OK);}};
void config(){
    Backend b;detail::Controller c{b};auto s=settings();
    s.ddns.allow_unsigned_updates=false;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    s.ddns.server="";CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    s.ddns.timeout_ms=120001;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    s.ddns.refresh_seconds=0;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    s.upnp.max_age_seconds=100;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    s.upnp.device_name="x\nINJECT";CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    CHECK(c.begin(s)==ESP_OK);CHECK(c.begin(s)==ESP_ERR_INVALID_STATE);
    c.request_stop();c.step(0,{});CHECK(c.stopped());
    const auto maximum=std::string(63,'a')+"."+std::string(63,'b')+"."+std::string(63,'c')+"."+std::string(61,'d')+".";
    CHECK(maximum.size()==254);s=settings();s.ddns.zone=s.ddns.hostname=maximum;
    CHECK(c.begin(s)==ESP_OK);c.request_stop();c.step(0,{});CHECK(c.stopped());
    const auto too_long=maximum+"a";s.ddns.zone=too_long;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);
    s.ddns.zone=maximum;s.ddns.hostname=too_long;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);
    CHECK(c.begin({})==ESP_OK);c.step(1,network());
    CHECK(b.submissions==0 && b.starts==0);c.request_stop();c.step(2,{});CHECK(c.stopped());
}
void identity(){
    std::array<std::uint8_t,6> mac{0x02,0x13,0x24,0x35,0x46,0x57};std::array<char,37> uuid{},repeat{},other{};
    hardware_uuid(mac,uuid);hardware_uuid(mac,repeat);CHECK(uuid==repeat);
    CHECK(std::string_view(uuid.data())=="4553504f-5300-8000-8000-021324354657");CHECK(uuid[14]=='8' && uuid[19]=='8' && uuid[36]=='\0');
    ++mac.back();hardware_uuid(mac,other);CHECK(uuid!=other);
}
void startup(){
    Fixture f;CHECK(f.controller.snapshot().worker_ready);f.controller.step(0,{});
    CHECK(f.controller.snapshot().state==State::WaitingForIp);CHECK(f.backend.starts==0 && f.backend.submissions==0);
    f.controller.step(1,network());CHECK(f.backend.starts==1 && f.backend.submissions==1);
    CHECK(f.controller.snapshot().ddns_in_flight && f.controller.snapshot().upnp_active);
    CHECK(f.controller.snapshot().state==State::Running);
    // A slow DNS exchange cannot stall SSDP polling, input or the application's ready gate.
    for(unsigned n=2;n<1002;++n)f.controller.step(n,network());
    CHECK(f.backend.polls==1001);CHECK(f.backend.submissions==1);CHECK(f.controller.snapshot().worker_ready);
    f.backend.dns=ESP_ERR_TIMEOUT;f.controller.step(1002,network());CHECK(f.controller.snapshot().state==State::Retrying);
    CHECK(f.controller.snapshot().ddns_error==ESP_ERR_TIMEOUT && f.controller.snapshot().upnp_active);
}
void periodic(){
    Fixture f;f.controller.step(0,network());f.backend.dns=ESP_OK;f.controller.step(100,network());
    CHECK(f.controller.snapshot().ddns_successes==1 && f.controller.snapshot().next_ddns_ms==60100);
    f.controller.step(60099,network());CHECK(f.backend.submissions==1);f.controller.step(60100,network());CHECK(f.backend.submissions==2);
    f.backend.dns=ESP_ERR_NOT_FINISHED;f.controller.step(70000,network());CHECK(f.backend.submissions==2);
    f.backend.dns=ESP_ERR_TIMEOUT;f.controller.step(70001,network());CHECK(f.controller.snapshot().next_ddns_ms==71001);
    f.controller.step(71000,network());CHECK(f.backend.submissions==2);f.controller.step(71001,network());CHECK(f.backend.submissions==3);
    f.controller.step(71002,network());CHECK(f.controller.snapshot().next_ddns_ms==73002);
}
void reconnect(){
    Fixture f;const auto old=network();f.controller.step(0,old);const auto next=network(2,11);f.controller.step(10,next);
    CHECK(f.backend.stops==1 && f.backend.starts==2);CHECK(f.backend.announced==next);
    CHECK(f.backend.submissions==1);f.backend.dns=ESP_OK;f.controller.step(11,next);
    CHECK(f.backend.submissions==2 && f.backend.submitted==next);CHECK(f.controller.snapshot().ddns_successes==0);
    f.controller.step(12,next);CHECK(f.controller.snapshot().ddns_successes==1);
    f.controller.step(20,{});CHECK(f.backend.stops==2 && !f.controller.snapshot().upnp_active);
    CHECK(f.controller.snapshot().state==State::WaitingForIp);
    f.controller.step(30,network(3,11));CHECK(f.backend.starts==3 && f.backend.submissions==3);
    // A disconnect/reconnect event that reuses the IP still rebuilds the service.
    f.controller.step(40,network(4,11));CHECK(f.backend.stops==3 && f.backend.starts==4);
}
void offline(){
    Fixture f;f.backend.submit_error=ESP_FAIL;f.controller.step(0,network());
    CHECK(f.controller.snapshot().next_ddns_ms==1000);CHECK(f.controller.snapshot().worker_ready);
    std::uint64_t now=1000;
    for(unsigned n=0;n<20;++n){f.controller.step(now,network());const auto next=f.controller.snapshot().next_ddns_ms;CHECK(next>now && next-now<=60000);now=next;}
    CHECK(f.backend.starts==1 && f.controller.snapshot().upnp_active);CHECK(f.backend.submissions==21);
    f.backend.submit_error=ESP_OK;f.controller.step(now,network());f.backend.dns=ESP_OK;f.controller.step(now+1,network());
    CHECK(f.controller.snapshot().state==State::Running && f.controller.snapshot().ddns_successes==1);
}
void cleanup(){
    Fixture f;f.controller.step(0,network());f.controller.request_stop();f.controller.step(10,network());
    CHECK(f.backend.stops==1 && !f.controller.stopped());CHECK(f.backend.submissions==1);
    f.backend.dns=ESP_OK;f.controller.step(11,network());CHECK(f.controller.stopped());CHECK(!f.controller.snapshot().worker_ready);
    CHECK(f.controller.begin(settings())==ESP_OK);f.backend.dns=ESP_ERR_NOT_FINISHED;f.controller.step(20,network());
    f.backend.stop_error=ESP_FAIL;f.controller.request_stop();f.controller.step(21,network());CHECK(!f.controller.stopped());
    CHECK(f.controller.snapshot().upnp_error==ESP_FAIL);f.backend.dns=ESP_OK;f.controller.step(22,network());CHECK(!f.controller.stopped());
    f.backend.stop_error=ESP_OK;f.controller.step(1021,network());CHECK(f.controller.stopped());
}
void partial(){
    Fixture f;f.backend.start_error=ESP_FAIL;f.backend.stop_error=ESP_FAIL;f.controller.step(0,network());
    CHECK(f.backend.starts==1 && f.backend.stops==1 && !f.controller.snapshot().upnp_active);
    f.controller.step(100,network());CHECK(f.backend.starts==1 && f.backend.stops==1);
    f.controller.step(2000,network());CHECK(f.backend.starts==1 && f.backend.stops==2);
    f.backend.stop_error=ESP_OK;f.backend.start_error=ESP_OK;f.controller.step(6000,network());
    CHECK(f.backend.starts==2 && f.controller.snapshot().upnp_active);
    f.backend.poll_error=ESP_FAIL;f.controller.step(6001,network());CHECK(!f.controller.snapshot().upnp_active);
    CHECK(f.controller.snapshot().state==State::Retrying);
}
}
int main(int argc,char** argv){CHECK(argc==2);const std::string_view name=argv[1];
    if(name=="settings")config();else if(name=="identity")identity();else if(name=="startup")startup();else if(name=="periodic")periodic();
    else if(name=="reconnect")reconnect();else if(name=="offline")offline();else if(name=="cleanup")cleanup();else if(name=="partial")partial();else CHECK(false);
    std::printf("NETWORK_SERVICES_%.*s_PASS %u checks\n",static_cast<int>(name.size()),name.data(),checks);}

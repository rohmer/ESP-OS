#include <mdns_service/Service.h>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace espos::mdns;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
struct Fake final:Backend {
    int starts{},stops{},fail{};std::string host,type;std::uint16_t port{};
    int start(const Config& c,std::span<const Advertisement> ads) noexcept override {starts++;host=c.hostname;if(!ads.empty()){type=ads[0].type;port=ads[0].port;}return fail;}
    void stop() noexcept override {stops++;}
};
int main(){
    Fake backend;Service service(&backend);CHECK(service.networkChanged(1).error==Error::NotStarted);
    CHECK(service.start({"bad.local","Device"}).error==Error::InvalidArgument);
    CHECK(service.start({"-bad","Device"}).error==Error::InvalidArgument);
    std::string hostname="owned-host";Txt txt[]{ {"path","/api/status"} };Advertisement ads[]{ {"_https","_tcp",443,txt} };
    CHECK(service.start({hostname,"Device"},ads));hostname.assign("overwritten");CHECK(!service.status().advertising&&backend.starts==0);
    CHECK(service.networkChanged(100));CHECK(service.status().advertising&&backend.host=="owned-host"&&backend.type=="_https"&&backend.port==443);
    CHECK(service.networkChanged(100));CHECK(backend.starts==1&&backend.stops==0);
    CHECK(service.networkChanged(101));CHECK(backend.starts==2&&backend.stops==1);
    CHECK(service.networkChanged(0));CHECK(!service.status().advertising&&backend.stops==2);
    backend.fail=7;CHECK(service.networkChanged(102).error==Error::Backend);CHECK(!service.status().advertising&&service.status().nativeError==7);
    backend.fail=0;CHECK(service.networkChanged(102));service.stop();CHECK(backend.stops==3&&!service.status().started);
    CHECK(service.start({"restart","Device"}));service.stop();CHECK(backend.stops==3);
    std::puts("mDNS lifecycle/authentic advertisement configuration passed");
}

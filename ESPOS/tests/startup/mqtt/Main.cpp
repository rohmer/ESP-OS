#include "MqttStartup.h"
#include "../../mqtt/ScriptedBroker.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

using namespace espos::mqtt_startup;
namespace {
unsigned checks{};
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x);std::exit(1);}}while(0)
Settings settings(){Settings s;s.host="mqtt.example.test";s.tls=false;s.port=1883;s.retry_seconds=1;return s;}
Network network(unsigned generation=1,unsigned ip=10,bool clock=true){return {true,clock,{192,0,2,static_cast<std::uint8_t>(ip)},generation};}
struct Backend final:detail::Backend {
    unsigned connects{},joins{},closes{},status_checks{};bool connected{},joined{},lease{};
    esp_err_t connect_error{ESP_OK},join_error{ESP_OK},close_error{ESP_OK};std::uint64_t completed{};
    Network link{};
    esp_err_t connect(const Settings&,const Network& n)noexcept override{CHECK(!lease);lease=true;joined=false;link=n;++connects;connected=connect_error==ESP_OK;return connect_error;}
    std::uint64_t completion_time_ms()noexcept override{return completed;}
    bool agent_connected()noexcept override{++status_checks;return connected;}
    esp_err_t join_agent()noexcept override{++joins;if(join_error!=ESP_OK)return join_error;joined=true;connected=false;return ESP_OK;}
    esp_err_t close_client_transport()noexcept override{CHECK(joined);++closes;if(close_error!=ESP_OK)return close_error;lease=false;return ESP_OK;}
};
void config(){
    Backend b;detail::Controller c{b};auto s=settings();s.host="";CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();
    s.password="secret";CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s.username="name";CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);
    s.allow_plaintext_credentials=true;CHECK(c.begin(s)==ESP_OK);CHECK(c.begin(s)==ESP_ERR_INVALID_STATE);c.request_stop();c.step(0,{});CHECK(c.stopped());
    s=settings();s.tls=true;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s.server_name="mqtt.example.test";s.ca_pem="PEM\npublic certificate";CHECK(c.begin(s)==ESP_OK);
    c.request_stop();c.step(0,{});CHECK(c.stopped());s=settings();s.retry_seconds=3600;CHECK(c.begin(s)==ESP_OK);c.request_stop();c.step(0,{});
    s.retry_seconds=3601;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);s=settings();s.keepalive_seconds=0;CHECK(c.begin(s)==ESP_ERR_INVALID_ARG);
}
void identity(){std::array<std::uint8_t,6> mac{0x02,0x13,0x24,0x35,0x46,0x57};std::array<char,20> id{},same{},different{};
    hardware_client_id(mac,id);hardware_client_id(mac,same);CHECK(id==same);CHECK(std::string_view(id.data())=="esp-os-021324354657");
    ++mac.back();hardware_client_id(mac,different);CHECK(id!=different && id[19]=='\0');}
void events(){
    struct GotIp {void* esp_netif;};int own{},other{};GotIp ours{&own},theirs{&other};std::atomic<std::uint32_t> epoch{};
    using detail::LinkEvent;auto observe=[&](LinkEvent event,const void* data){return detail::observe_station_event<GotIp>(epoch,event,data,&own);};
    CHECK(!observe(LinkEvent::GotIp,nullptr));CHECK(!observe(LinkEvent::GotIp,&theirs));CHECK(epoch==0);
    CHECK(observe(LinkEvent::GotIp,&ours));CHECK(epoch==1);
    CHECK(observe(LinkEvent::LostIp,nullptr));CHECK(epoch==2);
    const auto poison=reinterpret_cast<const void*>(static_cast<std::uintptr_t>(1));
    CHECK(observe(LinkEvent::LostIp,poison));CHECK(observe(LinkEvent::Disconnected,poison));CHECK(epoch==4);
    CHECK(!observe(LinkEvent::Other,poison));CHECK(epoch==4);
    // A same-IP reconnect is observable solely through the production event
    // epoch; controller must retire the old Agent lease before reconnecting.
    Backend backend;detail::Controller controller{backend};CHECK(controller.begin(settings())==ESP_OK);
    controller.step(0,network(epoch));CHECK(backend.connects==1);
    CHECK(observe(LinkEvent::Disconnected,nullptr));CHECK(observe(LinkEvent::GotIp,&ours));
    controller.step(1,network(epoch));CHECK(backend.joins==1 && backend.closes==1 && backend.connects==2);
    controller.request_stop();controller.step(2,{});CHECK(controller.stopped());
}
void waiting(){
    Backend b;detail::Controller c{b};auto s=settings();s.tls=true;s.server_name=s.host;s.ca_pem="PEM";CHECK(c.begin(s)==ESP_OK);
    c.step(0,{});CHECK(c.snapshot().state==State::WaitingForIp && c.snapshot().worker_ready && b.connects==0);
    c.step(10,network(1,10,false));CHECK(c.snapshot().state==State::WaitingForTime && b.connects==0);
    c.step(20,network());CHECK(c.snapshot().state==State::Connected && b.connects==1);
    c.step(30,network());CHECK(b.connects==1 && b.closes==0);c.request_stop();c.step(40,network());CHECK(c.stopped());
}
void retry(){
    Backend b;detail::Controller c{b};CHECK(c.begin(settings())==ESP_OK);b.connect_error=ESP_ERR_TIMEOUT;b.completed=10000;c.step(0,network());
    CHECK(c.snapshot().worker_ready && c.snapshot().state==State::Retrying);CHECK(c.snapshot().next_attempt_ms==11000);
    CHECK(b.joins==1 && b.closes==1 && !b.lease);c.step(10999,network());CHECK(b.connects==1);
    c.step(11000,network());CHECK(b.connects==2 && c.snapshot().next_attempt_ms==13000);
    b.connect_error=ESP_OK;c.step(13000,network());CHECK(c.snapshot().state==State::Connected && c.snapshot().connections==1);
    c.request_stop();c.step(13001,network());CHECK(c.stopped());
    auto s=settings();s.retry_seconds=3600;CHECK(c.begin(s)==ESP_OK);b.connect_error=ESP_FAIL;c.step(0,network());
    CHECK(c.snapshot().next_attempt_ms==3610000); // Completion clock remains 10000.
}
void ownership(){
    Backend b;detail::Controller c{b};CHECK(c.begin(settings())==ESP_OK);c.step(0,network());b.join_error=ESP_ERR_TIMEOUT;
    c.request_stop();c.step(10,network());CHECK(!c.stopped() && c.snapshot().state==State::Stopping && b.closes==0 && b.lease);
    CHECK(c.begin(settings())==ESP_ERR_INVALID_STATE);c.step(20,network());CHECK(b.closes==0 && b.connects==1);
    b.join_error=ESP_FAIL;c.step(30,network());CHECK(c.snapshot().last_error==ESP_FAIL && b.closes==0);
    b.join_error=ESP_OK;b.close_error=ESP_FAIL;c.step(40,network());CHECK(!c.stopped() && b.closes==1 && b.lease);
    const auto joins=b.joins;b.close_error=ESP_OK;c.step(50,network());CHECK(c.stopped() && !b.lease && b.joins==joins);
}
void reconnect(){
    Backend b;detail::Controller c{b};CHECK(c.begin(settings())==ESP_OK);c.step(0,network());c.step(1,network(2,11));
    CHECK(b.connects==2 && b.closes==1 && b.link.ipv4[3]==11);CHECK(c.snapshot().reconnects==1);
    c.step(2,{});CHECK(b.closes==2 && c.snapshot().state==State::WaitingForIp);
    c.step(3,network(3,11));CHECK(b.connects==3);
    b.join_error=ESP_ERR_TIMEOUT;c.step(4,network(4,11));CHECK(b.connects==3 && b.closes==2);
    b.join_error=ESP_OK;c.step(5,network(4,11));CHECK(b.connects==4 && b.closes==3);c.request_stop();c.step(6,{});CHECK(c.stopped());
}
void failure(){
    Backend b;detail::Controller c{b};CHECK(c.begin(settings())==ESP_OK);c.step(0,network());b.connected=false;b.join_error=ESP_ERR_TIMEOUT;c.step(1,network());
    CHECK(c.snapshot().state==State::Stopping && b.closes==0);b.join_error=ESP_OK;c.step(2,network());
    CHECK(c.snapshot().state==State::Retrying && b.closes==1 && b.connects==1);c.step(1001,network());CHECK(b.connects==2);
    c.request_stop();c.step(1002,network());CHECK(c.stopped());
    CHECK(c.begin(settings())==ESP_OK);b.connect_error=ESP_FAIL;b.join_error=ESP_FAIL;c.step(2000,network());
    CHECK(c.snapshot().state==State::Stopping && b.lease);c.step(10000,network());CHECK(b.connects==3);
    b.join_error=ESP_OK;b.connect_error=ESP_OK;c.step(10001,network());CHECK(b.connects==4);c.request_stop();c.step(10002,network());CHECK(c.stopped());
}
class AuditedBroker final:public mqtt::Transport {
    std::mutex mutex_;std::thread::id owner_{};
    void audit(){if(!lease.load())return;std::lock_guard lock(mutex_);if(owner_==std::thread::id{})owner_=std::this_thread::get_id();else if(owner_!=std::this_thread::get_id())wrong_owner=true;}
public:
    ScriptedBroker broker;std::atomic<bool> lease{},wrong_owner{};
    std::int32_t send(mqtt::Bytes bytes)noexcept override{audit();return broker.send(bytes);}
    std::int32_t receive(std::span<std::uint8_t> bytes)noexcept override{audit();return broker.receive(bytes);}
    bool secure()const noexcept override{return true;}
    void close()noexcept override{audit();broker.close();}
};
class LiveBackend final:public detail::Backend {
public:
    AuditedBroker transport;mqtt::Client client;mqtt_agent::Agent agent;bool joined{};
    esp_err_t connect(const Settings&,const Network&)noexcept override {
        mqtt::ConnectOptions options;options.clientId="managed-test";options.keepAliveSeconds=1;options.timeoutMs=200;
        if(!client.connect(transport,options))return ESP_FAIL;
        transport.lease=true;const auto result=agent.start(client);return result?ESP_OK:ESP_FAIL;
    }
    std::uint64_t completion_time_ms()noexcept override{return 0;}
    bool agent_connected()noexcept override{const auto state=agent.status();return state.state==mqtt_agent::State::Running && state.connected;}
    esp_err_t join_agent()noexcept override{const auto result=agent.stop(0);if(!result)return ESP_ERR_TIMEOUT;joined=true;transport.lease=false;return ESP_OK;}
    esp_err_t close_client_transport()noexcept override{CHECK(joined);CHECK(!client.connected());transport.close();return ESP_OK;}
};
void live_agent(){
    LiveBackend b;detail::Controller c{b};CHECK(c.begin(settings())==ESP_OK);c.step(0,network());CHECK(c.snapshot().state==State::Connected);
    CHECK(b.agent.subscribe("managed/+",mqtt::QoS::AtLeastOnce));const std::array<std::uint8_t,2> payload{7,8};CHECK(b.agent.publish("managed/out",payload,mqtt::QoS::AtLeastOnce));
    for(unsigned n=1;n<130;++n){c.step(n*10,network());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    c.request_stop();const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);std::uint64_t now=1300;
    while(!c.stopped() && std::chrono::steady_clock::now()<until){c.step(++now,network());std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    CHECK(c.stopped() && b.joined && !b.transport.wrong_owner);CHECK(b.transport.broker.pings>=1);
    CHECK(b.transport.broker.subscriptions==1 && b.transport.broker.publishes==1 && b.transport.broker.closed);
    CHECK(b.agent.status().completed==2); // Real Agent/coreMQTT performed ACKs and keepalive.
}
}
int main(int argc,char** argv){CHECK(argc==2);const std::string_view scenario=argv[1];
    if(scenario=="settings")config();else if(scenario=="identity")identity();else if(scenario=="events")events();else if(scenario=="waiting")waiting();else if(scenario=="retry")retry();
    else if(scenario=="ownership")ownership();else if(scenario=="reconnect")reconnect();else if(scenario=="failure")failure();else if(scenario=="live_agent")live_agent();else CHECK(false);
    std::printf("MQTT_STARTUP_%.*s_PASS %u checks\n",static_cast<int>(scenario.size()),scenario.data(),checks);}

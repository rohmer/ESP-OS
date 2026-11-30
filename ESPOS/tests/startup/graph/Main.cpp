#include "StartupPlan.h"
#include "FakeRtos.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace espos::startup;
using aspect::AspectState;
void progress_contract();
constexpr auto ix(Service s) { return static_cast<std::size_t>(s); }
template<class Fn> bool wait(Fn fn, unsigned ms = 2500) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (fn()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return fn();
}
struct Context {
    std::array<std::atomic<unsigned>, service_count> starts{}, polls{}, stops{};
    std::array<std::atomic<bool>, service_count> usable{};
    std::array<std::atomic<esp_err_t>, service_count> begin_error{}, poll_error{}, stop_error{};
    std::mutex mutex;
    std::vector<Service> start_order, stop_order;
    Context() { for (auto& flag : usable) flag = true; }
    static esp_err_t start(void* p, Service s) {
        auto& c = *static_cast<Context*>(p);
        ++c.starts[ix(s)];
        { std::lock_guard lock(c.mutex); c.start_order.push_back(s); }
        return c.begin_error[ix(s)];
    }
    static esp_err_t poll(void* p, Service s) {
        auto& c = *static_cast<Context*>(p);
        CHECK(c.starts[ix(s)] != 0);
        ++c.polls[ix(s)];
        if (c.poll_error[ix(s)] != ESP_OK) return c.poll_error[ix(s)];
        return c.usable[ix(s)] ? ESP_OK : ESP_ERR_NOT_FINISHED;
    }
    static esp_err_t stop(void* p, Service s) {
        auto& c = *static_cast<Context*>(p);
        ++c.stops[ix(s)];
        { std::lock_guard lock(c.mutex); c.stop_order.push_back(s); }
        return c.stop_error[ix(s)];
    }
};
struct Fixture {
    Context context; StartupPlan plan; aspect::Aspect owner;
    void prepare(Features features) {
        features.readiness_timeout_ms = features.readiness_timeout_ms == 35000 ? 500 : features.readiness_timeout_ms;
        features.poll_interval_ms = 1;
        if (features.sntp_readiness_timeout_ms == 20000) features.sntp_readiness_timeout_ms = 1000;
        if (features.wifi_readiness_timeout_ms == 65000) features.wifi_readiness_timeout_ms = 1000;
        aspect::AspectConfig config;
        config.maxNodes = 96; config.maxDependenciesPerNode = 32;
        CHECK(owner.init(config));
        CHECK(plan.register_graph(owner, features, {&context, Context::start, Context::poll, Context::stop}));
    }
    void run() { CHECK(owner.start()); }
    void finish() { CHECK(owner.end()); }
    bool state(AspectState s) { return wait([&] { return owner.state() == s; }); }
};
Features all() {
    Features f; f.profile = Profile::Full;
    f.trace_capture = f.storage = f.trace_stream = f.display = f.ui = f.wifi = f.sntp = f.network_services = f.mqtt = true;
    f.settings=f.diagnostics=f.app_state=f.http=f.mdns=f.ota=f.outbox=true;
    return f;
}
void profiles() {
    for (unsigned mask = 0; mask < 512; ++mask) {
        Features f;
        f.profile = mask & 1 ? Profile::Full : Profile::Minimal;
        f.trace_capture = (mask & 2) != 0; f.trace_stream = f.trace_capture && (mask & 4);
        f.storage = (mask & 8) != 0; f.wifi = (mask & 16) != 0;
        f.ui = f.profile == Profile::Full && (mask & 32);
        f.display = f.ui;
        f.sntp = f.wifi && (mask & 64);
        f.network_services = f.wifi && (mask & 128);
        f.mqtt = f.wifi && (mask & 256);
        Fixture x; x.prepare(f); x.run(); CHECK(x.state(AspectState::Ready));
        CHECK(x.owner.getDiagnostics().readyCount == x.plan.node_count());
        for (std::size_t i = 0; i < service_count; ++i)
            CHECK(x.context.starts[i] == unsigned(x.plan.enabled(static_cast<Service>(i))));
        x.finish();
    }
}
void gates() {
    Fixture x; x.context.usable[ix(Service::Ui)] = false; x.prepare(all()); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Ui)] > 2; }));
    CHECK(x.context.starts[ix(Service::Wifi)] == 0 && x.context.starts[ix(Service::Application)] == 0);
    CHECK(x.context.starts[ix(Service::Trie)] == 1 && x.context.polls[ix(Service::Trie)] >= 2);
    CHECK(x.owner.state() != AspectState::Ready);
    CHECK(x.owner.pause("test"));
    CHECK(wait([&] { return x.owner.state() == AspectState::Paused; }));
    x.context.usable[ix(Service::Ui)] = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(x.context.starts[ix(Service::Wifi)] == 0);
    CHECK(x.owner.resume()); CHECK(x.state(AspectState::Ready)); x.finish();
}
void display_gate() {
    Fixture x; x.context.usable[ix(Service::Display)] = false; x.prepare(all()); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Display)] > 2; }));
    for (std::size_t i = ix(Service::Cron); i < service_count; ++i) CHECK(x.context.starts[i] == 0);
    CHECK(x.context.starts[ix(Service::Sdk)] == 1);
    x.context.usable[ix(Service::Display)] = true;
    CHECK(x.state(AspectState::Ready)); x.finish();
}
void start_failure() {
    Fixture x; x.context.begin_error[ix(Service::Storage)] = ESP_ERR_NO_MEM; x.prepare(all()); x.run();
    CHECK(x.state(AspectState::Failed));
    CHECK(x.context.stops[ix(Service::Storage)] == 1); // Failed partial start cleaned once.
    CHECK(x.plan.last_error(Service::Storage) == ESP_ERR_NO_MEM);
    for (auto s : {Service::TraceStream, Service::Drivers, Service::Trie, Service::Ui, Service::Wifi, Service::Sntp, Service::Application})
        CHECK(x.context.starts[ix(s)] == 0);
    CHECK(x.context.stops[ix(Service::Cron)] == 1); x.finish();
}
void readiness_failure() {
    Fixture x; x.context.poll_error[ix(Service::Ui)] = ESP_ERR_INVALID_STATE; x.prepare(all()); x.run();
    CHECK(x.state(AspectState::Failed));
    CHECK(x.plan.last_error(Service::Ui) == ESP_ERR_INVALID_STATE);
    CHECK(x.context.starts[ix(Service::Wifi)] == 0 && x.context.starts[ix(Service::Application)] == 0);
    CHECK(x.context.stops[ix(Service::Ui)] == 1); x.finish();
}
void timeout() {
    auto f = all(); f.readiness_timeout_ms = 20;
    Fixture x; x.context.usable[ix(Service::Ui)] = false; x.prepare(f); x.run();
    CHECK(x.state(AspectState::Failed));
    CHECK(x.context.starts[ix(Service::Application)] == 0 && x.context.stops[ix(Service::Ui)] == 1);
    CHECK(x.plan.last_error(Service::Ui) == ESP_ERR_NOT_FINISHED); x.finish();
}
void stop_restart() {
    Fixture x; x.prepare(all());
    for (unsigned cycle = 0; cycle < 2; ++cycle) {
        x.run(); CHECK(x.state(AspectState::Ready));
        CHECK(x.owner.stop()); CHECK(x.state(AspectState::Stopped));
    }
    for (std::size_t i = 0; i < service_count; ++i) CHECK(x.context.starts[i] == 2 && x.context.stops[i] == 2);
    { std::lock_guard lock(x.context.mutex);
      auto reversed = x.context.start_order;
      std::reverse(reversed.begin(), reversed.begin() + service_count);
      std::reverse(reversed.begin() + service_count, reversed.end());
      CHECK(reversed == x.context.stop_order); }
    x.finish();
}
void validation() {
    aspect::Aspect owner; CHECK(owner.init());
    Context context; StartupPlan plan;
    Features f; f.trace_stream = true;
    auto hooks = ServiceHooks{&context, Context::start, Context::poll, Context::stop};
    CHECK(!plan.register_graph(owner, f, hooks));
    f.trace_stream = false; f.ui = true; CHECK(!plan.register_graph(owner, f, hooks));
    f.ui = false; f.sntp = true; CHECK(!plan.register_graph(owner, f, hooks));
    f.wifi = true; f.sntp_readiness_timeout_ms = 0; CHECK(!plan.register_graph(owner, f, hooks));
    f.wifi = f.sntp = false;
    f.network_services=true;CHECK(!plan.register_graph(owner,f,hooks));f.network_services=false;
    f.mqtt=true;CHECK(!plan.register_graph(owner,f,hooks));f.mqtt=false;
    f.ui = false; CHECK(!plan.register_graph(owner, f, {}));
    CHECK(plan.register_graph(owner, f, hooks));
    CHECK(!plan.register_graph(owner, f, hooks));
    CHECK(owner.getDiagnostics().nodeCount == 9); CHECK(owner.end());
}
void extension() {
    Fixture x; Features f; f.wifi = true; x.prepare(f);
    std::atomic<bool> provisioned{false}, client{false};
    CHECK(x.owner.addGroup("credentials.ready").condition([&] { return provisioned.load(); }, 500));
    CHECK(x.owner.add("client", [] {}).depends({"wifi.ready", "credentials.ready"}).start([&] {
        CHECK(x.context.polls[ix(Service::Wifi)] >= 2); client = true;
    }));
    x.run(); CHECK(wait([&] { return x.context.starts[ix(Service::Wifi)] == 1; }));
    CHECK(!client && x.owner.state() != AspectState::Ready);
    provisioned = true; CHECK(x.state(AspectState::Ready)); CHECK(client); x.finish();
}
void cleanup_failure() {
    Fixture x; x.prepare(all()); x.run(); CHECK(x.state(AspectState::Ready));
    x.context.stop_error[ix(Service::Ui)] = ESP_ERR_TIMEOUT;
    CHECK(x.owner.stop()); CHECK(x.state(AspectState::Stopped));
    CHECK(x.plan.has_retained_resources());
    CHECK(x.context.stops[ix(Service::Ui)] == 1);
    CHECK(x.context.stops[ix(Service::Trie)] == 0 && x.context.stops[ix(Service::Storage)] == 0);
    x.run(); CHECK(x.state(AspectState::Failed)); // Never reopen memory under the retained UI.
    CHECK(x.context.starts[ix(Service::Trie)] == 1 && x.context.starts[ix(Service::Ui)] == 1);
    x.context.stop_error[ix(Service::Ui)] = ESP_OK;
    CHECK(x.plan.retry_cleanup() == ESP_OK && !x.plan.has_retained_resources());
    x.run(); CHECK(x.state(AspectState::Ready)); x.finish();
}
void application_deadline() {
    Fixture x; Features f; f.readiness_timeout_ms = 50; f.application_timeout_ms = 1000;
    x.context.usable[ix(Service::Application)] = false; x.prepare(f); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Application)] > 2; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(x.owner.state() != AspectState::Failed && x.owner.state() != AspectState::Ready);
    x.context.usable[ix(Service::Application)] = true;
    CHECK(x.state(AspectState::Ready)); x.finish();
}
void sntp_gate() {
    Fixture x;
    x.context.usable[ix(Service::Wifi)] = false;
    x.context.usable[ix(Service::Sntp)] = false;
    x.prepare(all()); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Wifi)] > 2; }));
    CHECK(x.context.starts[ix(Service::Sntp)] == 0 && x.context.starts[ix(Service::Application)] == 0);
    x.context.usable[ix(Service::Wifi)] = true;
    CHECK(wait([&] { return x.context.polls[ix(Service::Sntp)] > 2; }));
    CHECK(x.context.polls[ix(Service::Cron)] >= 2);
    CHECK(x.context.starts[ix(Service::Application)] == 0);
    x.context.usable[ix(Service::Sntp)] = true;
    CHECK(x.state(AspectState::Ready)); x.finish();
}
void sntp_cleanup() {
    Fixture x; x.prepare(all()); x.run(); CHECK(x.state(AspectState::Ready));
    x.context.stop_error[ix(Service::Sntp)] = ESP_ERR_TIMEOUT;
    CHECK(x.owner.stop()); CHECK(x.state(AspectState::Stopped));
    CHECK(x.plan.has_retained_resources());
    CHECK(x.context.stops[ix(Service::Sntp)] == 1);
    CHECK(x.context.stops[ix(Service::Wifi)] == 0 && x.context.stops[ix(Service::Cron)] == 0);
    x.context.stop_error[ix(Service::Sntp)] = ESP_OK;
    CHECK(x.plan.retry_cleanup() == ESP_OK && !x.plan.has_retained_resources());
    x.run(); CHECK(x.state(AspectState::Ready)); x.finish();
}
void sntp_deadline() {
    Fixture x; auto features = all();
    features.readiness_timeout_ms = 50; features.sntp_readiness_timeout_ms = 1000;
    x.context.usable[ix(Service::Sntp)] = false;
    x.prepare(features); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Sntp)] > 2; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(x.owner.state() != AspectState::Failed && x.owner.state() != AspectState::Ready);
    x.context.usable[ix(Service::Sntp)] = true;
    CHECK(x.state(AspectState::Ready)); x.finish();
}
void wifi_provisioning() {
    Fixture x; auto features = all(); features.readiness_timeout_ms = 30;
    x.context.usable[ix(Service::Wifi)] = false;
    x.prepare(features); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Wifi)] > 2; }));
    // A person may take much longer than the ordinary service deadline to
    // select a network, correct a password and submit successful credentials.
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(x.owner.state() != AspectState::Failed && x.owner.state() != AspectState::Ready);
    CHECK(x.context.starts[ix(Service::Ui)] == 1);
    CHECK(x.context.starts[ix(Service::Sntp)] == 0 && x.context.starts[ix(Service::Application)] == 0);
    CHECK(x.owner.pause("entering Wi-Fi password"));
    CHECK(wait([&] { return x.owner.state() == AspectState::Paused; }));
    x.context.usable[ix(Service::Wifi)] = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(x.context.starts[ix(Service::Application)] == 0);
    CHECK(x.owner.resume()); CHECK(x.state(AspectState::Ready));
    CHECK(x.context.starts[ix(Service::Application)] == 1); x.finish();

    // A headless radio startup still gets the normal bounded readiness wait.
    Fixture headless; Features bounded; bounded.wifi = true; bounded.readiness_timeout_ms = 20;
    bounded.wifi_readiness_timeout_ms = 20;
    headless.context.usable[ix(Service::Wifi)] = false;
    headless.prepare(bounded); headless.run(); CHECK(headless.state(AspectState::Failed));
    CHECK(headless.context.starts[ix(Service::Application)] == 0); headless.finish();
}
void wifi_provisioning_cancel() {
    Fixture x; auto features = all(); features.readiness_timeout_ms = 25;
    x.context.usable[ix(Service::Wifi)] = false;
    x.prepare(features); x.run();
    CHECK(wait([&] { return x.context.polls[ix(Service::Wifi)] > 2; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK(x.owner.state() != AspectState::Failed);
    CHECK(x.owner.stop()); CHECK(x.state(AspectState::Stopped));
    CHECK(x.context.starts[ix(Service::Application)] == 0);
    CHECK(x.context.stops[ix(Service::Wifi)] == 1 && x.context.stops[ix(Service::Ui)] == 1);
    CHECK(!x.plan.has_retained_resources());
    x.context.usable[ix(Service::Wifi)] = true;
    x.run(); CHECK(x.state(AspectState::Ready)); x.finish();
}
void network_gate() {
    for(auto profile:{Profile::Minimal,Profile::Full}) {
        Fixture x;Features f;f.profile=profile;f.wifi=f.network_services=true;
        x.context.usable[ix(Service::Wifi)]=false;
        x.context.usable[ix(Service::NetworkServices)]=false;
        x.prepare(f);x.run();CHECK(wait([&]{return x.context.polls[ix(Service::Wifi)]>2;}));
        CHECK(x.context.starts[ix(Service::NetworkServices)]==0 && x.context.starts[ix(Service::Application)]==0);
        x.context.usable[ix(Service::Wifi)]=true;
        CHECK(wait([&]{return x.context.polls[ix(Service::NetworkServices)]>2;}));
        CHECK(x.context.polls[ix(Service::Sdk)]>=2 && x.context.starts[ix(Service::Application)]==0);
        x.context.usable[ix(Service::NetworkServices)]=true;
        CHECK(x.state(AspectState::Ready));CHECK(x.context.starts[ix(Service::Application)]==1);x.finish();
    }
}
void network_cleanup() {
    Fixture x;x.prepare(all());x.run();CHECK(x.state(AspectState::Ready));
    x.context.stop_error[ix(Service::NetworkServices)]=ESP_ERR_TIMEOUT;
    CHECK(x.owner.stop());CHECK(x.state(AspectState::Stopped));
    CHECK(x.plan.has_retained_resources());CHECK(x.context.stops[ix(Service::NetworkServices)]==1);
    CHECK(x.context.stops[ix(Service::Wifi)]==0 && x.context.stops[ix(Service::Sdk)]==0);
    x.context.stop_error[ix(Service::NetworkServices)]=ESP_OK;
    CHECK(x.plan.retry_cleanup()==ESP_OK && !x.plan.has_retained_resources());
    x.run();CHECK(x.state(AspectState::Ready));x.finish();
}
void mqtt_gate() {
    for(auto profile:{Profile::Minimal,Profile::Full}) {
        Fixture x;Features f;f.profile=profile;f.wifi=f.sntp=f.mqtt=true;
        x.context.usable[ix(Service::Sntp)]=false;x.context.usable[ix(Service::Mqtt)]=false;
        x.prepare(f);x.run();CHECK(wait([&]{return x.context.polls[ix(Service::Sntp)]>2;}));
        CHECK(x.context.starts[ix(Service::Mqtt)]==0 && x.context.starts[ix(Service::Application)]==0);
        x.context.usable[ix(Service::Sntp)]=true;CHECK(wait([&]{return x.context.polls[ix(Service::Mqtt)]>2;}));
        CHECK(x.context.polls[ix(Service::Wifi)]>=2 && x.context.starts[ix(Service::Application)]==0);
        x.context.usable[ix(Service::Mqtt)]=true;CHECK(x.state(AspectState::Ready));x.finish();
    }
}
void mqtt_cleanup() {
    Fixture x;x.prepare(all());x.run();CHECK(x.state(AspectState::Ready));x.context.stop_error[ix(Service::Mqtt)]=ESP_ERR_TIMEOUT;
    CHECK(x.owner.stop());CHECK(x.state(AspectState::Stopped));CHECK(x.plan.has_retained_resources());
    CHECK(x.context.stops[ix(Service::Wifi)]==0 && x.context.stops[ix(Service::Sntp)]==0 && x.context.stops[ix(Service::Sdk)]==0);
    x.context.stop_error[ix(Service::Mqtt)]=ESP_OK;CHECK(x.plan.retry_cleanup()==ESP_OK && !x.plan.has_retained_resources());
    x.run();CHECK(x.state(AspectState::Ready));x.finish();
}
constexpr std::array optional_services{Service::Settings,Service::Diagnostics,Service::AppState,
    Service::Http,Service::Mdns,Service::Ota,Service::Outbox};
void optional_profiles() {
    for(auto profile:{Profile::Minimal,Profile::Full})for(unsigned mask=0;mask<128;++mask) {
        Features f;f.profile=profile;f.wifi=f.mqtt=f.storage=f.sntp=true;
        f.ui=f.display=profile==Profile::Full;
        f.settings=(mask&1)!=0;f.diagnostics=(mask&2)!=0;f.app_state=(mask&4)!=0;
        f.http=(mask&8)!=0;f.mdns=(mask&16)!=0;f.ota=(mask&32)!=0;f.outbox=(mask&64)!=0;
        Fixture x;x.prepare(f);x.run();CHECK(x.state(AspectState::Ready));
        CHECK(x.owner.getDiagnostics().readyCount==x.plan.node_count());
        for(std::size_t i=0;i<service_count;++i)
            CHECK(x.context.starts[i]==unsigned(x.plan.enabled(static_cast<Service>(i))));
        for(std::size_t bit=0;bit<optional_services.size();++bit)
            CHECK(x.plan.enabled(optional_services[bit])==((mask&(1u<<bit))!=0));
        x.finish();
    }
}
void optional_gate(Service waiting,std::initializer_list<Service> blocked) {
    Fixture x;x.context.usable[ix(waiting)]=false;x.prepare(all());x.run();
    CHECK(wait([&]{return x.context.polls[ix(waiting)]>2;}));
    CHECK(x.owner.state()!=AspectState::Ready);
    for(const auto service:blocked)CHECK(x.context.starts[ix(service)]==0);
    x.context.usable[ix(waiting)]=true;CHECK(x.state(AspectState::Ready));x.finish();
}
void optional_gates() {
    optional_gate(Service::Settings,{Service::AppState,Service::Wifi,Service::Mqtt,Service::Http,Service::Ota,Service::Application});
    optional_gate(Service::AppState,{Service::Ui,Service::Mqtt,Service::Http,Service::Outbox,Service::Application});
    optional_gate(Service::Diagnostics,{Service::Http,Service::Application});
    optional_gate(Service::Http,{Service::Mdns,Service::Application});
    optional_gate(Service::Mdns,{Service::Application});
    optional_gate(Service::Ota,{Service::Application});
    optional_gate(Service::Storage,{Service::Outbox,Service::Application});
    optional_gate(Service::Mqtt,{Service::Outbox,Service::Application});
    optional_gate(Service::Outbox,{Service::Application});
}
void optional_failures() {
    for(const auto service:optional_services) {
        Fixture x;x.context.begin_error[ix(service)]=ESP_ERR_NO_MEM;x.prepare(all());x.run();
        CHECK(x.state(AspectState::Failed));CHECK(x.plan.last_error(service)==ESP_ERR_NO_MEM);
        CHECK(x.context.starts[ix(Service::Application)]==0&&x.context.stops[ix(service)]==1);
        CHECK(!x.plan.has_retained_resources());x.finish();
    }
    for(const auto service:optional_services) {
        Fixture x;x.context.poll_error[ix(service)]=ESP_ERR_INVALID_STATE;x.prepare(all());x.run();
        CHECK(x.state(AspectState::Failed));CHECK(x.plan.last_error(service)==ESP_ERR_INVALID_STATE);
        CHECK(x.context.starts[ix(Service::Application)]==0&&x.context.stops[ix(service)]==1);
        CHECK(!x.plan.has_retained_resources());x.finish();
    }
}
void optional_deadlines() {
    for(const auto service:optional_services) {
        Fixture x;auto f=all();f.readiness_timeout_ms=20;
        x.context.usable[ix(service)]=false;x.prepare(f);x.run();
        CHECK(x.state(AspectState::Failed));CHECK(x.plan.last_error(service)==ESP_ERR_NOT_FINISHED);
        CHECK(x.context.starts[ix(Service::Application)]==0&&x.context.stops[ix(service)]==1);
        CHECK(!x.plan.has_retained_resources());x.finish();
    }
}
void optional_retained_cleanup() {
    struct Case{Service target;std::initializer_list<Service> retained;};
    const Case cases[]={
        {Service::Settings,{Service::Sdk,Service::Display}},
        {Service::Diagnostics,{Service::Sdk,Service::Display,Service::Cron}},
        {Service::AppState,{Service::Sdk,Service::Display,Service::Settings}},
        {Service::Http,{Service::Sdk,Service::Display,Service::Wifi,Service::Storage,Service::Settings,Service::Diagnostics,Service::AppState}},
        {Service::Mdns,{Service::Sdk,Service::Display,Service::Http,Service::Wifi}},
        {Service::Ota,{Service::Sdk,Service::Display,Service::Wifi,Service::Sntp,Service::Settings}},
        {Service::Outbox,{Service::Sdk,Service::Display,Service::Mqtt,Service::Storage,Service::AppState,Service::Wifi}},
    };
    for(const auto& item:cases) {
        Fixture x;x.prepare(all());x.run();CHECK(x.state(AspectState::Ready));
        x.context.stop_error[ix(item.target)]=ESP_ERR_TIMEOUT;
        CHECK(x.owner.stop());CHECK(x.state(AspectState::Stopped));
        CHECK(x.plan.has_retained_resources()&&x.plan.cleanup_error(item.target)==ESP_ERR_TIMEOUT);
        CHECK(x.context.stops[ix(item.target)]==1);
        for(const auto prerequisite:item.retained) {
            CHECK(x.context.stops[ix(prerequisite)]==0);
            CHECK(x.plan.cleanup_error(prerequisite)==ESP_ERR_INVALID_STATE);
        }
        x.run();CHECK(x.state(AspectState::Failed));
        CHECK(x.context.starts[ix(item.target)]==1);
        CHECK(x.plan.retry_cleanup()!=ESP_OK&&x.plan.has_retained_resources());
        x.context.stop_error[ix(item.target)]=ESP_OK;
        CHECK(x.plan.retry_cleanup()==ESP_OK&&!x.plan.has_retained_resources());
        x.run();CHECK(x.state(AspectState::Ready));CHECK(x.context.starts[ix(item.target)]==2);x.finish();
    }
}
void optional_validation() {
    std::array<Features,6> invalid{};
    invalid[0].http=true;invalid[1].mdns=true;invalid[2].ota=true;
    invalid[3].outbox=true;
    invalid[4].wifi=invalid[4].mqtt=invalid[4].outbox=true;
    invalid[5].wifi=invalid[5].storage=invalid[5].outbox=true;
    for(const auto f:invalid) {
        aspect::Aspect owner;aspect::AspectConfig options;options.maxNodes=96;options.maxDependenciesPerNode=32;
        CHECK(owner.init(options));Context context;StartupPlan plan;
        CHECK(!plan.register_graph(owner,f,{&context,Context::start,Context::poll,Context::stop}));
        CHECK(owner.getDiagnostics().nodeCount==0);CHECK(owner.end());
    }
    Fixture offline;Features f;f.settings=f.diagnostics=f.app_state=true;
    offline.prepare(f);offline.run();CHECK(offline.state(AspectState::Ready));
    CHECK(offline.context.starts[ix(Service::Wifi)]==0&&offline.context.starts[ix(Service::Http)]==0);
    offline.finish();
}
void wifi_candidate_deadline() {
    Fixture x;Features f;f.wifi=true;f.readiness_timeout_ms=20;f.wifi_readiness_timeout_ms=1000;
    x.context.usable[ix(Service::Wifi)]=false;x.prepare(f);x.run();
    CHECK(wait([&]{return x.context.polls[ix(Service::Wifi)]>2;}));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(x.owner.state()!=AspectState::Failed&&x.context.starts[ix(Service::Application)]==0);
    x.context.usable[ix(Service::Wifi)]=true;CHECK(x.state(AspectState::Ready));x.finish();
    aspect::Aspect owner;CHECK(owner.init());Context context;StartupPlan plan;
    Features invalid;invalid.wifi=true;invalid.wifi_readiness_timeout_ms=0;
    CHECK(!plan.register_graph(owner,invalid,{&context,Context::start,Context::poll,Context::stop}));
    CHECK(owner.end());
}
int main(int argc, char** argv) {
    CHECK(argc == 2);
    const auto* scenario = argv[1];
    if (!std::strcmp(scenario, "profiles")) profiles();
    else if (!std::strcmp(scenario, "gates")) gates();
    else if (!std::strcmp(scenario, "display_gate")) display_gate();
    else if (!std::strcmp(scenario, "start_failure")) start_failure();
    else if (!std::strcmp(scenario, "readiness_failure")) readiness_failure();
    else if (!std::strcmp(scenario, "timeout")) timeout();
    else if (!std::strcmp(scenario, "stop_restart")) stop_restart();
    else if (!std::strcmp(scenario, "validation")) validation();
    else if (!std::strcmp(scenario, "extension")) extension();
    else if (!std::strcmp(scenario, "cleanup_failure")) cleanup_failure();
    else if (!std::strcmp(scenario, "application_deadline")) application_deadline();
    else if (!std::strcmp(scenario, "sntp_gate")) sntp_gate();
    else if (!std::strcmp(scenario, "sntp_cleanup")) sntp_cleanup();
    else if (!std::strcmp(scenario, "sntp_deadline")) sntp_deadline();
    else if (!std::strcmp(scenario, "wifi_provisioning")) wifi_provisioning();
    else if (!std::strcmp(scenario, "wifi_provisioning_cancel")) wifi_provisioning_cancel();
    else if (!std::strcmp(scenario, "network_gate")) network_gate();
    else if (!std::strcmp(scenario, "network_cleanup")) network_cleanup();
    else if (!std::strcmp(scenario, "mqtt_gate")) mqtt_gate();
    else if (!std::strcmp(scenario, "mqtt_cleanup")) mqtt_cleanup();
    else if (!std::strcmp(scenario, "optional_profiles")) optional_profiles();
    else if (!std::strcmp(scenario, "optional_gates")) optional_gates();
    else if (!std::strcmp(scenario, "optional_failures")) optional_failures();
    else if (!std::strcmp(scenario, "optional_deadlines")) optional_deadlines();
    else if (!std::strcmp(scenario, "optional_retained_cleanup")) optional_retained_cleanup();
    else if (!std::strcmp(scenario, "optional_validation")) optional_validation();
    else if (!std::strcmp(scenario, "wifi_candidate_deadline")) wifi_candidate_deadline();
    else if (!std::strcmp(scenario, "progress")) progress_contract();
    else CHECK(false);
    CHECK(wait([] { return fake::liveTasks == 0 && fake::liveSemaphores == 0; }));
    std::printf("STARTUP_GRAPH_OK %s\n", scenario);
}

#include "FakeSdk.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <direct.h>
inline int nativeMkdir(const char* path,int){fixture::mkdirs++;return _mkdir(path);}
#define mkdir nativeMkdir
#endif
// Exercise the root implementation itself; anonymous-namespace handlers and
// copied command slots remain inspectable without adding firmware test hooks.
#include "../../main/OptionalServices.cpp"
#ifdef _WIN32
#undef mkdir
#endif
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)

namespace espos::startup {
const char* StartupPlan::name(Service) noexcept {return "native";}
esp_err_t queue_wifi_credentials(std::string_view ssid,std::string_view password) noexcept {
    fixture::wifiRequests++;fixture::ssid=ssid;fixture::password=password;return fixture::wifiResult;
}
}
namespace espos::mqtt_startup {
void request_reload() noexcept {fixture::mqttReloads++;}
mqtt_agent::Agent& configured_mqtt_agent() noexcept {static mqtt_agent::Agent agent;return agent;}
}
namespace {
using namespace espos;
struct Reply final:http::Exchange {
    int code{};std::string body,type,input;unsigned finished{},reads{};std::size_t offset{};
    std::ptrdiff_t read(std::span<std::uint8_t> output) noexcept override {++reads;const auto count=std::min(output.size(),input.size()-offset);std::copy_n(input.data()+offset,count,output.data());offset+=count;return count;}
    bool begin(int status,std::string_view contentType) noexcept override {code=status;type=contentType;return true;}
    bool write(http::Bytes bytes) noexcept override {body.append(reinterpret_cast<const char*>(bytes.data()),bytes.size());return true;}
    bool finish() noexcept override {finished++;return true;}
};
Reply route(http::Handler handler,http::Method method,std::string_view query={},std::string_view body={}) {
    Reply reply;http::Responder response(reply,65536);
    CHECK(handler(nullptr,{method,"/fixture",query,{reinterpret_cast<const std::uint8_t*>(body.data()),body.size()}},response));
    CHECK(response.finish());CHECK(reply.finished==1);return reply;
}
struct Store {
    settings::MemoryBackend memory;settings::Backend backend;
    Store():backend(memory.backend()){settings::stop();settings::Config config;config.backend=&backend;CHECK(settings::begin(config)==settings::Result::Ok);}
    ~Store(){settings::stop();}
    void put(const char* key,std::string_view body,bool secret=false,unsigned schema=1){CHECK(settings::write(key,body.data(),body.size(),static_cast<std::uint16_t>(schema),settings::Format::Json,secret)==settings::Result::Ok);}
    void clear(){CHECK(settings::factoryReset(true)==settings::Result::Ok);}
};
struct FlatDirectory {
    std::filesystem::path path;std::vector<std::string> owned;
    FlatDirectory(const char* name,std::initializer_list<const char*> files):path(std::filesystem::absolute(name)) {
        for(const auto* file:files)owned.emplace_back(file);
        CHECK(path.parent_path()==std::filesystem::current_path());
        if(std::filesystem::exists(path)){for(const auto& entry:std::filesystem::directory_iterator(path))if(entry.path().filename().string().starts_with(".espos-upload-"))std::filesystem::remove(entry.path());for(const auto& file:owned)std::filesystem::remove(path/file);std::filesystem::remove(path);}
        CHECK(std::filesystem::create_directory(path));
    }
    ~FlatDirectory(){for(const auto& file:owned)std::filesystem::remove(path/file);std::filesystem::remove(path);}
};
mqtt_startup::Settings baseline(){mqtt_startup::Settings config;config.host="generated.invalid";config.server_name="generated.invalid";config.client_id="generated-client";config.username="generated-user";config.password="generated-password";config.port=8883;config.tls=true;return config;}
bool unchanged(const mqtt_startup::Settings& config){const auto original=baseline();return config.host==original.host&&config.server_name==original.server_name&&config.client_id==original.client_id&&config.username==original.username&&config.password==original.password&&config.port==original.port&&config.tls==original.tls&&config.allow_plaintext_credentials==original.allow_plaintext_credentials;}
void settingsRoutes(){
    Store store;auto put=route(services::settingsRoute,http::Method::Put,"key=calibration",R"({"level":7})");CHECK(put.code==200);
    auto get=route(services::settingsRoute,http::Method::Get,"key=calibration");CHECK(get.code==200&&get.body==R"({"level":7})");
    CHECK(route(services::settingsRoute,http::Method::Put,"key=calibration",R"({"level":8})").code==200);
    CHECK(route(services::settingsRoute,http::Method::Get,"key=calibration").body==R"({"level":8})");
    CHECK(route(services::settingsRoute,http::Method::Put,"key=calibration","not-json").code==400);
    CHECK(route(services::settingsRoute,http::Method::Put,"key=calibration","{\"bad\":}").code==400);
    CHECK(route(services::settingsRoute,http::Method::Get,"key=calibration").body==R"({"level":8})");
    CHECK(route(services::settingsRoute,http::Method::Put,"key=secret&secret=1",R"({"value":"hidden"})").code==200);
    CHECK(route(services::settingsRoute,http::Method::Get,"key=secret&secret=1").code==403);
    CHECK(route(services::settingsRoute,http::Method::Get,"key=secret").code==404);
    CHECK(route(services::settingsRoute,http::Method::Get,"key=mqtt_auth").code==403);
    CHECK(route(services::settingsRoute,http::Method::Put,"key=mqtt_auth",R"({"username":"u"})").code==400);
    CHECK(route(services::settingsRoute,http::Method::Put,"key=mqtt",R"({"port":0})").code==400);
    CHECK(route(services::settingsRoute,http::Method::Put,"key=mqtt&schema=2",R"({"broker":"next.invalid"})").code==400);
    CHECK(settings::remove("calibration")==settings::Result::Ok);CHECK(route(services::settingsRoute,http::Method::Get,"key=calibration").code==404);
    store.memory.failNextWrite();CHECK(route(services::settingsRoute,http::Method::Put,"key=calibration","{}").code==503);
}
void queryRoutes(){
    FlatDirectory directory("native-files",{"safe.txt","large.bin"});{std::ofstream output(directory.path/"safe.txt",std::ios::binary);output<<"safe payload";}
    CHECK(route(services::filesRoute,http::Method::Get,"path=safe.txt").body=="safe payload");
    for(const auto* query:{"path=../secret","path=%2e%2e/secret","path=%2Fsecret","path=a%5cb","path=C%3Asecret","path=a//b","path=a/./b","path=a/../b","path=%00secret","path=safe.txt%0a"})CHECK(route(services::filesRoute,http::Method::Get,query).code==400);
    CHECK(route(services::filesRoute,http::Method::Get,"path=missing.txt").code==404);
    {std::ofstream output(directory.path/"large.bin",std::ios::binary);const std::string data(65537,'x');output.write(data.data(),data.size());}
    CHECK(route(services::filesRoute,http::Method::Get,"path=large.bin").code==413);
    char decoded[32]{};CHECK(services::query("other=1&name=a%20b%2bc","name",decoded,sizeof(decoded)));CHECK(std::string_view(decoded)=="a b+c");CHECK(!services::query("name=%ff%00","name",decoded,sizeof(decoded)));
}
void managementFiles(){
    FlatDirectory directory("native-files",{"original.txt","new.bin","sub/inner.txt","sub","linked"});
    CHECK(std::filesystem::create_directory(directory.path/"sub"));
    {std::ofstream output(directory.path/"original.txt");output<<"original";}
    {std::ofstream output(directory.path/"sub/inner.txt");output<<"nested";}
    auto listing=services::Json::parse(route(services::fileListRoute,http::Method::Get,"path=").body);
    CHECK(listing.is_object()&&listing["entries"].size()==2&&listing["truncated"]==false);
    CHECK(route(services::fileListRoute,http::Method::Get,"path=sub").body.find("sub/inner.txt")!=std::string::npos);
    CHECK(route(services::filesRoute,http::Method::Put,"path=original.txt","replacement").code==200);
    CHECK(route(services::filesRoute,http::Method::Get,"path=original.txt").body=="replacement");
    const std::string maximum(65536,'x');CHECK(route(services::filesRoute,http::Method::Put,"path=new.bin",maximum).code==200);
    CHECK(route(services::filesRoute,http::Method::Get,"path=new.bin").body==maximum);
    CHECK(route(services::filesRoute,http::Method::Put,"path=new.bin",std::string(65537,'!')).code==413);
    CHECK(route(services::filesRoute,http::Method::Get,"path=new.bin").body==maximum);
    for(const auto* query:{"path=../secret","path=%2e%2e/secret","path=sub/../original.txt","path=sub/","path=sub//inner.txt","path=.espos-upload-forged","path=sub/%00x","path=/root","path=C%3Ax"}) {
        CHECK(route(services::filesRoute,http::Method::Put,query,"bad").code==400);
        CHECK(route(services::filesRoute,http::Method::Delete,query).code==400);
        CHECK(route(services::fileListRoute,http::Method::Get,query).code==400);
    }
    CHECK(route(services::filesRoute,http::Method::Delete,"path=sub").code==400);
    CHECK(route(services::filesRoute,http::Method::Put,"path=sub","bad").code==400);
    CHECK(route(services::filesRoute,http::Method::Delete,"path=new.bin").code==200);
    CHECK(route(services::filesRoute,http::Method::Delete,"path=new.bin").code==404);
    FlatDirectory outside("native-management-outside",{"private.txt"});
    {std::ofstream output(outside.path/"private.txt");output<<"outside";}
    std::error_code linkError;std::filesystem::create_directory_symlink(outside.path,directory.path/"linked",linkError);
    if(!linkError) {
        CHECK(route(services::filesRoute,http::Method::Get,"path=linked/private.txt").code==400);
        CHECK(route(services::filesRoute,http::Method::Put,"path=linked/private.txt","bad").code==400);
        CHECK(route(services::filesRoute,http::Method::Delete,"path=linked/private.txt").code==400);
        CHECK(route(services::fileListRoute,http::Method::Get,"path=linked").code==400);
        std::ifstream original(outside.path/"private.txt");std::string text;original>>text;CHECK(text=="outside");
    }
    for(const auto& entry:std::filesystem::directory_iterator(directory.path))CHECK(!entry.path().filename().string().starts_with(".espos-upload-"));
}
void managementScheduler(){
    auto& cron=cron::Scheduler::instance();auto& tasks=TaskScheduler::instance();cron.count=tasks.count=1;
    cron.jobs[0].id=18446744073709551615ULL;std::strcpy(cron.jobs[0].name,"Daily \"clock\"");cron.jobs[0].schedule.interval_us=9007199254740993ULL;cron.jobs[0].runs=9007199254740992ULL;
    tasks.tasks[0].id=4;std::strcpy(tasks.tasks[0].name,"worker");tasks.tasks[0].stack_bytes=4096;tasks.tasks[0].priority=3;
    const auto listing=services::Json::parse(route(services::schedulerRoute,http::Method::Get).body);
    CHECK(listing["jobs"][0]["id"]=="18446744073709551615"&&listing["jobs"][0]["name"]=="Daily \"clock\"");
    CHECK(listing["jobs"][0]["runs"]=="9007199254740992"&&listing["jobs"][0]["schedule"]["interval_us"]=="9007199254740993");
    CHECK(listing["tasks"][0]["stack_bytes"]==4096&&listing["truncated"]==false&&listing["cron"]["started"]==true);
    for(const char* action:{"pause","resume","stop"}) {
        const auto body=std::string("{\"kind\":\"cron\",\"id\":\"18446744073709551615\",\"action\":\"")+action+"\"}";
        CHECK(route(services::schedulerRoute,http::Method::Post,{},body).code==200&&cron.lastId==18446744073709551615ULL&&std::string_view(cron.lastAction)==action);
    }
    const auto calls=cron.commands;
    for(const char* body:{"{}","{\"kind\":\"task\",\"id\":1,\"action\":\"stop\"}","{\"kind\":\"cron\",\"id\":0,\"action\":\"stop\"}","{\"kind\":\"cron\",\"id\":9007199254740992,\"action\":\"stop\"}","{\"kind\":\"cron\",\"id\":\"18446744073709551616\",\"action\":\"stop\"}","{\"kind\":\"cron\",\"id\":1,\"action\":\"erase\"}"})CHECK(route(services::schedulerRoute,http::Method::Post,{},body).code==400);
    CHECK(cron.commands==calls);
    CHECK(route(services::schedulerRoute,http::Method::Post,{},R"({"kind":"cron","id":17,"action":"pause"})").code==404);
    cron.jobs[0].state=cron::JobState::Stopped;CHECK(route(services::schedulerRoute,http::Method::Post,{},R"({"kind":"cron","id":"18446744073709551615","action":"resume"})").code==409);
    cron.count=tasks.count=17;const auto bounded=services::Json::parse(route(services::schedulerRoute,http::Method::Get).body);
    CHECK(bounded["tasks"].size()==16&&bounded["jobs"].size()==16&&bounded["truncated"]==true);
    cron.count=tasks.count=0;
}
void managementAuth(){
    http::Server server;http::ServerConfig config;config.tls=false;config.adminToken=ESPOS_HTTP_TOKEN;config.maximumRequestBytes=65536;
    const std::array<http::Route,5> routes{{{"/api/files/list",http::Method::Get,services::fileListRoute},{"/api/files",http::Method::Put,services::filesRoute},{"/api/files",http::Method::Delete,services::filesRoute},{"/api/scheduler",http::Method::Get,services::schedulerRoute},{"/api/scheduler",http::Method::Post,services::schedulerRoute}}};
    CHECK(server.configure(config,routes));
    for(const auto& route:routes){Reply exchange;exchange.input="unauthorized body";const auto result=server.dispatch(route.method,route.path,"Bearer wrong",exchange.input.size(),exchange);CHECK(result.error==http::Error::Unauthorized&&exchange.code==401&&exchange.reads==0);}
    Reply tooLarge;CHECK(server.dispatch(http::Method::Put,"/api/files?path=x",std::string("Bearer ")+ESPOS_HTTP_TOKEN,65537,tooLarge).error==http::Error::TooLarge&&tooLarge.code==413&&tooLarge.reads==0);
    Reply malformed;malformed.input="{}";CHECK(server.dispatch(http::Method::Post,"/api/scheduler",std::string("Bearer ")+ESPOS_HTTP_TOKEN,2,malformed));CHECK(malformed.code==400);
    CHECK(server.stop());
}
void runtimeConfiguration(){
    Store store;auto config=baseline();services::mqttConfiguration(config);CHECK(unchanged(config)&&services::runtimeConfigurationError.load()==ESP_OK);
    store.put("mqtt",R"({"broker":"next.invalid","client_id":"next-client","port":1884,"tls":false,"allow_plaintext_credentials":true})");
    store.put("mqtt_auth",R"({"username":"next-user","password":"next-password"})",true);
    config=baseline();services::mqttConfiguration(config);CHECK(config.host=="next.invalid"&&config.server_name=="next.invalid"&&config.client_id=="next-client"&&config.port==1884&&!config.tls&&config.username=="next-user"&&config.password=="next-password"&&services::runtimeConfigurationError.load()==ESP_OK);
    store.put("mqtt_auth",R"({"username":8,"password":"invalid"})",true);config=baseline();services::mqttConfiguration(config);CHECK(unchanged(config)&&services::runtimeConfigurationError.load()==ESP_ERR_INVALID_RESPONSE);
    store.put("mqtt_auth",R"({"username":"","password":"orphan"})",true);config=baseline();services::mqttConfiguration(config);CHECK(unchanged(config)&&services::runtimeConfigurationError.load()==ESP_ERR_INVALID_ARG);
    store.put("mqtt_auth",R"({"username":"valid","password":"valid"})",true);store.memory.corrupt("mqtt_auth",true);config=baseline();services::mqttConfiguration(config);CHECK(unchanged(config)&&services::runtimeConfigurationError.load()==ESP_ERR_INVALID_RESPONSE);
    store.clear();store.put("mqtt",R"({"port":1884})",false,2);config=baseline();services::mqttConfiguration(config);CHECK(unchanged(config)&&services::runtimeConfigurationError.load()==ESP_ERR_INVALID_RESPONSE);
    store.clear();store.put("mqtt",R"({"tls":false})");config=baseline();services::mqttConfiguration(config);CHECK(unchanged(config)&&services::runtimeConfigurationError.load()==ESP_ERR_INVALID_ARG);
}
void wifiRoute(){
    Store store;fixture::wifiRequests=fixture::restarts=0;fixture::wifiResult=ESP_OK;services::rebootAt=0;
    auto reply=route(services::settingsRoute,http::Method::Put,"key=wifi&secret=1",R"({"ssid":"Next network","password":"private-password"})");
    CHECK(reply.code==202&&reply.body.find("reboot_required")!=reply.body.npos&&fixture::wifiRequests==1&&fixture::ssid=="Next network"&&fixture::password=="private-password"&&fixture::restarts==0&&services::rebootAt.load()==0);
    CHECK(route(services::settingsRoute,http::Method::Get,"key=wifi").code==403);
    CHECK(route(services::settingsRoute,http::Method::Put,"key=wifi",R"({"ssid":"x","password":"p"})").code==400&&fixture::wifiRequests==1);
    fixture::wifiResult=ESP_ERR_INVALID_ARG;CHECK(route(services::settingsRoute,http::Method::Put,"key=wifi&secret=1",R"({"ssid":"x","password":"p"})").code==400&&fixture::wifiRequests==2);
    CHECK(route(services::rebootRoute,http::Method::Post).code==202);CHECK(services::rebootAt.load()==1500&&fixture::restarts==0);
}
diagnostics::Result sample(void*,diagnostics::Snapshot& value){value.freeHeap=123456;value.freePsram=654321;value.minimumFreeHeap=100000;value.largestFreeBlock=64000;value.freeInternal=120000;value.currentTaskStackHighWaterBytes=2048;value.resetReason=4;return diagnostics::Result::Ok;}
diagnostics::Result dumpSize(void*,std::size_t& size){size=5;return diagnostics::Result::Ok;}
diagnostics::Result dumpRead(void*,std::size_t offset,void* output,std::size_t length){std::memcpy(output,"CRASH"+offset,length);return diagnostics::Result::Ok;}
ota::Result otaOpen(void*,const ota::Config&,const ota::Request&){return ota::Result::Ok;}
ota::Result otaStep(void*,std::size_t& read,std::size_t& total,bool& complete){read=12;total=24;complete=false;return ota::Result::Ok;}
ota::Result otaFinish(void*){return ota::Result::Ok;}
void otaAbort(void*){}
bool otaPending(void*){return true;}
void statusRoutes(){
    diagnostics::Backend health{};health.sample=sample;health.coreDumpSize=dumpSize;health.readCoreDump=dumpRead;CHECK(diagnostics::begin({},&health)==diagnostics::Result::Ok);
    ota::Backend update{};update.signatureVerification=update.validPartitions=true;update.open=otaOpen;update.step=otaStep;update.finish=otaFinish;update.abort=otaAbort;update.markHealthy=otaFinish;update.pendingValidation=otaPending;
    CHECK(ota::begin({},&update)==ota::Result::Ok);services::live=services::bit(startup::Service::Ota);CHECK(services::requestUpdate("https://fixture.invalid/update.bin")==ESP_ERR_INVALID_STATE);
    const auto before=services::Json::parse(route(services::statusRoute,http::Method::Get).body,nullptr,false);CHECK(before["ota"]["pending_validation"]==true);
    services::applicationReady();CHECK(services::requestUpdate("https://fixture.invalid/update.bin")==ESP_OK);ota::poll();ota::poll();
    const auto reply=route(services::statusRoute,http::Method::Get);auto json=services::Json::parse(reply.body,nullptr,false);CHECK(json.is_object()&&json["free_heap"]==123456&&json["free_psram"]==654321&&json.contains("runtime_config_error"));CHECK(json["largest_free_block"]==64000&&json["minimum_free_heap"]==100000&&json["free_internal"]==120000&&json["current_task_stack_high_water_bytes"]==2048);CHECK(json["ota"].contains("state")&&json["ota"].contains("result")&&json["ota"]["bytes"]==12&&json["ota"]["total"]==24&&json["ota"]["pending_validation"]==false);
    CHECK(route(services::crashRoute,http::Method::Get).body=="CRASH");CHECK(ota::stop()==ota::Result::Ok);diagnostics::stop();services::live=0;
}
void commandQueue(){
    FlatDirectory directory("native-outbox",{"outbox-0.journal","outbox-1.journal"});const auto path=directory.path.string();CHECK(services::persistent.open({path,8192,16,50}));services::outboxAvailable=true;services::live=services::bit(startup::Service::AppState);
    const auto initial=std::filesystem::file_size(directory.path/"outbox-0.journal");std::string topic="device/cmd",value="copied command";
    CHECK(services::stateCommand(nullptr,topic,value));topic.assign("overwritten");value.assign("overwritten");CHECK(services::persistent.status().pending==0&&std::filesystem::file_size(directory.path/"outbox-0.journal")==initial);CHECK(std::string_view(services::commands[services::commandHead].topic.data())=="device/cmd"&&std::string_view(services::commands[services::commandHead].text.data())=="copied command");
    services::sendCommands();CHECK(services::persistent.status().pending==1&&services::commandCount==0);
    for(unsigned i=0;i<8;++i)CHECK(services::stateCommand(nullptr,"device/cmd","bounded"));CHECK(!services::stateCommand(nullptr,"device/cmd","overflow"));CHECK(services::persistent.status().pending==1);
    services::sendCommands();CHECK(services::persistent.status().pending==9&&services::commandCount==0);
    {services::OutboxBorrow retained;CHECK(retained.acquired);CHECK(services::stop(startup::Service::Outbox)==ESP_ERR_TIMEOUT);CHECK(services::persistent.status().open&&!services::outboxAvailable.load());services::OutboxBorrow rejected;CHECK(!rejected.acquired);}
    CHECK(services::stop(startup::Service::Outbox)==ESP_OK&&!services::persistent.status().open);services::live=0;
}
}
int main(int argc,char** argv){CHECK(argc==2);const std::string_view scenario=argv[1];if(scenario=="settings")settingsRoutes();else if(scenario=="queries")queryRoutes();else if(scenario=="runtime")runtimeConfiguration();else if(scenario=="wifi")wifiRoute();else if(scenario=="status")statusRoutes();else if(scenario=="commands")commandQueue();else if(scenario=="management_files")managementFiles();else if(scenario=="management_scheduler")managementScheduler();else if(scenario=="management_auth")managementAuth();else CHECK(false);std::printf("OptionalServices %.*s passed\n",static_cast<int>(scenario.size()),scenario.data());}

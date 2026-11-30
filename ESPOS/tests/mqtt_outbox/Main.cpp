#include <mqtt_outbox/Outbox.h>
#include "../mqtt/ScriptedBroker.h"
#include <filesystem>
#include <fstream>
#include <thread>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <atomic>
using namespace espos::mqtt_outbox;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
struct Directory {
    std::filesystem::path path;
    explicit Directory(std::string_view scenario):path(std::filesystem::current_path()/("fixture-"+std::string(scenario)+"-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))){CHECK(scenario.find_first_of("/\\") == std::string_view::npos);CHECK(std::filesystem::create_directory(path));}
    ~Directory(){std::filesystem::remove(path/"outbox-0.journal");std::filesystem::remove(path/"outbox-1.journal");std::filesystem::remove(path);}
};
struct Observer {Outbox* outbox{};std::atomic<unsigned> calls{};std::atomic<bool> forward{true};static void callback(void* context,const mqtt_agent::Completion& c) noexcept {auto& s=*static_cast<Observer*>(context);if(s.forward.load())s.outbox->observeCompletion(c);s.calls++;}};
struct Connected {
    ScriptedBroker broker;mqtt::Client client;mqtt_agent::Agent agent;Observer observer;
    explicit Connected(Outbox& box,bool drop=false){observer.outbox=&box;mqtt::ConnectOptions options;options.clientId="outbox-test";options.timeoutMs=100;CHECK(client.connect(broker,options));broker.dropAcks=drop;mqtt_agent::Config config;config.pollIntervalMs=2;config.completion=Observer::callback;config.context=&observer;CHECK(agent.start(client,config));}
    ~Connected(){CHECK(agent.stop());}
};
bool until(auto fn){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(!fn()){if(std::chrono::steady_clock::now()>=end)return false;std::this_thread::sleep_for(std::chrono::milliseconds(1));}return true;}
std::vector<unsigned char> fileBytes(const std::filesystem::path& file){std::ifstream input(file,std::ios::binary);return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};}
void newerHeader(std::vector<unsigned char>& bytes){bytes[8]=2;std::uint32_t value=~0U;for(std::size_t i=0;i<28;++i){value^=bytes[i];for(int b=0;b<8;++b)value=(value>>1)^(0xedb88320U&static_cast<std::uint32_t>(-static_cast<std::int32_t>(value&1U)));}value=~value;for(int i=0;i<4;++i)bytes[28+i]=static_cast<unsigned char>(value>>(i*8));}
int main(int argc,char** argv){CHECK(argc==2);const std::string scenario=argv[1];Directory dir(scenario);const auto path=dir.path.string();Config config{path,4096,16,50};Outbox box;CHECK(box.open(config));const std::uint8_t payload[]={0,1,255};
    if(scenario=="initial_torn"){
        box.close();std::filesystem::resize_file(dir.path/"outbox-0.journal",17);CHECK(box.open(config));CHECK(box.status().pending==0&&box.status().lastSequence==0);CHECK(box.enqueue("topic/a",payload).sequence==1);
    }else if(scenario=="restart"){
        CHECK(box.enqueue("topic/a",payload).sequence==1);CHECK(box.enqueue("topic/b",{}).sequence==2);box.close();CHECK(box.open(config));CHECK(box.status().pending==2&&box.status().lastSequence==2);CHECK(box.enqueue("topic/c",{}).sequence==3);
    }else if(scenario=="tail"){
        CHECK(box.enqueue("topic/a",payload));box.close();const auto file=dir.path/"outbox-0.journal";const auto length=std::filesystem::file_size(file);{std::ofstream stream(file,std::ios::binary|std::ios::app);stream.write("torn-tail",9);}CHECK(box.open(config));CHECK(box.status().pending==1&&box.status().recoveredTailBytes==9);CHECK(std::filesystem::file_size(file)==length);CHECK(box.enqueue("topic/b",{}));
    }else if(scenario=="torn_payload"){
        CHECK(box.enqueue("topic/a",payload));CHECK(box.enqueue("topic/b",payload));box.close();const auto file=dir.path/"outbox-0.journal";std::filesystem::resize_file(file,std::filesystem::file_size(file)-1);CHECK(box.open(config));CHECK(box.status().pending==1&&box.status().lastSequence==1&&box.status().recoveredTailBytes>32);CHECK(box.enqueue("topic/c",{}).sequence==2);
    }else if(scenario=="incomplete_generation"){
        CHECK(box.enqueue("topic/a",payload));CHECK(box.enqueue("topic/b",payload));box.close();auto bytes=fileBytes(dir.path/"outbox-0.journal");newerHeader(bytes);std::ofstream output(dir.path/"outbox-1.journal",std::ios::binary);output.write(reinterpret_cast<const char*>(bytes.data()),32);output.write(reinterpret_cast<const char*>(bytes.data()+64),42);output.write(reinterpret_cast<const char*>(bytes.data()+106),20);output.close();CHECK(box.open(config));CHECK(box.status().pending==2&&box.status().lastSequence==2);
    }else if(scenario=="corrupt"){
        CHECK(box.enqueue("topic/a",payload));box.close();{std::fstream stream(dir.path/"outbox-0.journal",std::ios::binary|std::ios::in|std::ios::out);stream.seekp(100);stream.put('\x7f');}CHECK(box.open(config).error==Error::Corrupt);
    }else if(scenario=="invalid_length"){
        CHECK(box.enqueue("topic/a",payload));box.close();{std::fstream stream(dir.path/"outbox-0.journal",std::ios::binary|std::ios::in|std::ios::out);stream.seekp(68);const char length[]={-1,-1,-1,-1};stream.write(length,4);}CHECK(box.open(config).error==Error::Corrupt);
    }else if(scenario=="fallback_corrupt"){
        CHECK(box.enqueue("topic/a",payload));box.close();auto bytes=fileBytes(dir.path/"outbox-0.journal");newerHeader(bytes);bytes[100]^=1;std::ofstream output(dir.path/"outbox-1.journal",std::ios::binary);output.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));output.close();CHECK(box.open(config).error==Error::Corrupt);
    }else if(scenario=="quota"){
        std::vector<std::uint8_t> bulk(1024,7);CHECK(box.enqueue("topic/a",bulk));CHECK(box.enqueue("topic/b",bulk).error==Error::Full);CHECK(box.status().pending==1);std::uintmax_t total=0;for(auto& file:std::filesystem::directory_iterator(dir.path))total+=file.file_size();CHECK(total<=config.maxStorageBytes);CHECK(box.enqueue("bad/+",{}).error==Error::InvalidArgument);
    }else if(scenario=="drain"){
        CHECK(box.enqueue("topic/a",payload));CHECK(box.enqueue("topic/b",{}));Connected connection(box);CHECK(until([&]{CHECK(box.pump(connection.agent));return box.status().pending==0;}));CHECK(connection.broker.publishes==2);CHECK(box.status().acknowledged==2);CHECK(connection.agent.stop());box.resetAgent();box.close();CHECK(box.open(config));CHECK(box.status().pending==0&&box.status().acknowledged==2);
    }else if(scenario=="ack_loss"){
        CHECK(box.enqueue("topic/a",payload));{Connected connection(box,true);CHECK(box.pump(connection.agent));CHECK(until([&]{return connection.observer.calls.load()>0;}));CHECK(box.pump(connection.agent).error==Error::AgentFailure);CHECK(box.status().pending==1);CHECK(connection.agent.stop());box.resetAgent();}box.close();CHECK(box.open(config));CHECK(box.status().pending==1);{Connected connection(box);CHECK(until([&]{CHECK(box.pump(connection.agent));return box.status().pending==0;}));CHECK(connection.agent.stop());box.resetAgent();}
    }else if(scenario=="overflow"){
        CHECK(box.enqueue("topic/a",payload));Connected connection(box,true);connection.observer.forward=false;CHECK(box.pump(connection.agent));mqtt_agent::Completion completion;completion.operation=mqtt_agent::Operation::Publish;for(unsigned i=0;i<17;++i){completion.commandId=100+i;box.observeCompletion(completion);}CHECK(box.pump(connection.agent).error==Error::CompletionOverflow);CHECK(box.status().pending==1&&box.status().acknowledged==0&&box.status().inFlight);CHECK(box.pump(connection.agent).error==Error::CompletionOverflow);CHECK(connection.agent.stop());box.resetAgent();CHECK(!box.status().inFlight&&box.status().pending==1);
    }else if(scenario=="compaction"){
        Connected connection(box);for(unsigned i=0;i<100;++i){CHECK(box.enqueue("topic/a",payload));CHECK(until([&]{CHECK(box.pump(connection.agent));return box.status().pending==0;}));}CHECK(connection.agent.stop());box.resetAgent();box.close();CHECK(box.open(config));CHECK(box.status().lastSequence==100&&box.status().pending==0);std::uintmax_t total=0;for(auto& file:std::filesystem::directory_iterator(dir.path))total+=file.file_size();CHECK(total<=config.maxStorageBytes);
    }else CHECK(false);
    std::printf("outbox %s passed\n",scenario.c_str());
}

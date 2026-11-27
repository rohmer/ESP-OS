#include <coap/Client.h>
#include <coap/Server.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace {
unsigned checks=0;
void check(bool value,unsigned line) {
    ++checks;
    if (!value) { std::fprintf(stderr,"COAP_FAULT_FAILED line=%u checks=%u\n",line,checks);std::abort(); }
}
#define CHECK(value) check(bool(value),__LINE__)
void emptyHeap() {
    CHECK(fake_heap_caps_allocations.empty());
    CHECK(fake_heap_caps_sizes.empty());
}
struct Clock final:coap::Runtime {
    std::uint64_t now{1};
    unsigned randomCounter{0};
    std::uint64_t nowMs() noexcept override { return now; }
    bool random(coap::MutableBytes output) noexcept override {
        for (auto& value:output) value=static_cast<std::uint8_t>(++randomCounter);
        return true;
    }
};
coap::Endpoint endpoint() {
    coap::Endpoint peer;
    peer.address[0]=127;peer.address[3]=1;peer.port=5683;
    return peer;
}
struct Peer final:coap::DatagramTransport {
    Clock& clock;
    bool autoReply{true},partialSend{false},invalidReceiveCount{false};
    unsigned sends{0};
    std::vector<std::uint8_t> incoming,sent,payload{0,255,128,0};
    explicit Peer(Clock& source):clock(source) {}
    coap::IoResult sendTo(coap::Bytes data,const coap::Endpoint&,std::uint32_t) noexcept override {
        ++sends;sent.assign(data.begin(),data.end());
        coap::MessageView request;
        coap::Limits limits;limits.validateKnownOptions=false;
        if (autoReply && coap::decodeMessage(data,request,limits) && coap::isRequest(request.code)) {
            const std::array<std::uint8_t,1> format{42};
            const std::array<coap::OptionView,1> options{{{12,format}}};
            std::array<std::uint8_t,256> response{};std::size_t written=0;
            CHECK(coap::encodeMessage({request.type==coap::Type::CON?coap::Type::ACK:coap::Type::NON,
                coap::Code::Content,request.messageId,request.token,options,payload},response,written));
            incoming.assign(response.begin(),response.begin()+written);
        }
        return {coap::Status::Ok,data.size()-(partialSend && !data.empty()?1u:0u)};
    }
    coap::IoResult receive(coap::MutableBytes output,coap::Endpoint& source,std::uint32_t timeout) noexcept override {
        if (invalidReceiveCount) { ++clock.now;return {coap::Status::Ok,output.size()+1}; }
        if (incoming.empty()) { clock.now+=timeout;return {coap::Status::Timeout,0}; }
        if (incoming.size()>output.size()) { incoming.clear();return {coap::Status::MessageTooLarge,0}; }
        source=endpoint();++clock.now;
        std::memcpy(output.data(),incoming.data(),incoming.size());
        const auto size=incoming.size();incoming.clear();return {coap::Status::Ok,size};
    }
};
coap::ClientConfig clientConfig() {
    coap::ClientConfig config;
    config.maxDatagramBytes=256;
    config.framePlacement=config.responsePlacement=grasp::Placement::Internal;
    return config;
}
coap::ServerConfig serverConfig() {
    coap::ServerConfig config;
    config.maxDatagramBytes=256;config.duplicateEntries=1;
    config.framePlacement=config.cachePlacement=grasp::Placement::Internal;
    return config;
}
std::vector<std::uint8_t> request(std::uint16_t mid) {
    std::array<std::uint8_t,64> bytes{};std::size_t size=0;
    const std::array<std::uint8_t,2> token{9,1};
    CHECK(coap::encodeMessage({coap::Type::CON,coap::Code::Get,mid,token,{},{}},bytes,size));
    return {bytes.begin(),bytes.begin()+size};
}
void handler(const coap::Endpoint&,const coap::MessageView&,coap::ResponseBuilder& response,void* argument) noexcept {
    ++*static_cast<unsigned*>(argument);
    response.setCode(coap::Code::Content);
    CHECK(response.setContentFormat(0));
    CHECK(response.setPayload(coap::bytes("side effect completed")));
}
void clientFailures() {
    for (std::size_t stage=1;stage<=3;++stage) {
        emptyHeap();fake_heap_caps_reset();fake_heap_caps_fail_at_attempt=stage;
        {
            Clock clock;Peer peer(clock);coap::Client client;
            CHECK(client.configure(peer,endpoint(),clientConfig(),clock).status==coap::Status::NoMemory);
            CHECK(!client.ready() && peer.sends==0);
        }
        emptyHeap();
    }
    emptyHeap();fake_heap_caps_reset();
    {
        Clock clock;Peer peer(clock);coap::Client client;
        CHECK(client.configure(peer,endpoint(),clientConfig(),clock));
        fake_heap_caps_fail_at_attempt=fake_heap_caps_attempts+1;
        coap::Response response;
        CHECK(client.request({},response).status==coap::Status::NoMemory);
        CHECK(response.ownedBytes()==0 && peer.sends==1);
        client.reset();
    }
    emptyHeap();
    for (bool partial:{false,true}) {
        fake_heap_caps_reset();
        {
            Clock clock;Peer peer(clock);coap::Client client;
            CHECK(client.configure(peer,endpoint(),clientConfig(),clock));
            peer.partialSend=partial;peer.invalidReceiveCount=!partial;
            coap::Response response;
            CHECK(client.request({},response).status==coap::Status::TransportError);
            CHECK(response.ownedBytes()==0);
        }
        emptyHeap();
    }
}
void serverFailures() {
    for (std::size_t stage=1;stage<=4;++stage) {
        emptyHeap();fake_heap_caps_reset();fake_heap_caps_fail_at_attempt=stage;
        {
            Clock clock;Peer peer(clock);peer.autoReply=false;coap::Server server;
            CHECK(server.configure(peer,serverConfig(),clock).status==coap::Status::NoMemory);
            CHECK(!server.ready() && peer.sends==0);
        }
        emptyHeap();
    }
    fake_heap_caps_reset();
    {
        Clock clock;Peer peer(clock);peer.autoReply=false;coap::Server server;
        CHECK(server.configure(peer,serverConfig(),clock));
        unsigned calls=0;
        fake_heap_caps_fail_at_attempt=fake_heap_caps_attempts+1;
        peer.incoming=request(1);
        CHECK(server.poll(handler,&calls,0));
        CHECK(calls==0 && peer.sends==1);
        coap::MessageView reply;CHECK(coap::decodeMessage(peer.sent,reply));
        CHECK(reply.code==coap::Code::ServiceUnavailable);
        fake_heap_caps_fail_at_attempt=0;
        peer.incoming=request(1);
        CHECK(server.poll(handler,&calls,0));CHECK(calls==1);
        const auto firstReply=peer.sent;
        const auto attempts=fake_heap_caps_attempts;
        peer.incoming=request(1);CHECK(server.poll(handler,&calls,0));
        CHECK(calls==1 && peer.sent==firstReply && fake_heap_caps_attempts==attempts);
        peer.incoming=request(2);CHECK(server.poll(handler,&calls,0));
        CHECK(calls==1 && fake_heap_caps_attempts==attempts);
        CHECK(coap::decodeMessage(peer.sent,reply));CHECK(reply.code==coap::Code::ServiceUnavailable);
    }
    emptyHeap();
    fake_heap_caps_reset();
    {
        Clock clock;Peer peer(clock);peer.autoReply=false;coap::Server server;
        CHECK(server.configure(peer,serverConfig(),clock));
        unsigned calls=0;peer.partialSend=true;peer.incoming=request(1);
        CHECK(server.poll(handler,&calls,0).status==coap::Status::TransportError);CHECK(calls==1);
        const auto reply=peer.sent;peer.partialSend=false;peer.incoming=request(1);
        CHECK(server.poll(handler,&calls,0));CHECK(calls==1 && peer.sent==reply);
    }
    emptyHeap();
}
void ownership() {
    for (unsigned cycle=0;cycle<256;++cycle) {
        fake_heap_caps_reset();
        {
            Clock clock;Peer peer(clock);peer.payload.assign(cycle%65,static_cast<std::uint8_t>(cycle));
            coap::Client client;CHECK(client.configure(peer,endpoint(),clientConfig(),clock));
            coap::Response response;CHECK(client.request({},response));
            coap::Response moved(std::move(response));
            CHECK(response.ownedBytes()==0 && response.message().optionCount==0 && response.payload().empty());
            client.reset();
            CHECK(moved.payload().size()==peer.payload.size());
            CHECK(std::equal(moved.payload().begin(),moved.payload().end(),peer.payload.begin()));
            const auto* format=coap::findOption(moved.message(),12);
            CHECK(format && format->value.size()==1 && format->value[0]==42);
            coap::Response assigned;assigned=std::move(moved);
            CHECK(moved.ownedBytes()==0 && moved.payload().empty());
            CHECK(assigned.code()==coap::Code::Content && assigned.ownedBytes()>=12);
        }
        emptyHeap();
    }
}
}
int main() {
    clientFailures();serverFailures();ownership();
    std::printf("COAP_FAULT_OK checks=%u ownership_cycles=256\n",checks);
}

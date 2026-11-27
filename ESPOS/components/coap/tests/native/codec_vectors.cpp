#include <coap/Codec.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
void emit(const char* name, const coap::Message& message) {
    std::array<std::uint8_t, 4096> data{};
    std::size_t written=0;
    const auto result=coap::encodeMessage(message,data,written);
    if (!result) { std::fprintf(stderr,"%s: %s\n",name,result.message); std::abort(); }
    std::printf("%s ",name);
    for (std::size_t i=0;i<written;++i) std::printf("%02x",static_cast<unsigned>(data[i]));
    std::putchar('\n');
}
}
int main() {
    emit("ping",{coap::Type::CON,coap::Code::Empty,0x1234,{},{},{}});
    emit("empty_ack",{coap::Type::ACK,coap::Code::Empty,0x1234,{},{},{}});
    emit("reset",{coap::Type::RST,coap::Code::Empty,0x1234,{},{},{}});
    const std::array<std::uint8_t,8> token{0,1,2,3,4,5,6,7};
    const std::array<coap::OptionView,3> uri{{{11,coap::bytes("sensors")},{11,coap::bytes("temperature")},{15,coap::bytes("unit=celsius")}}};
    emit("path_query",{coap::Type::CON,coap::Code::Get,0xabcd,token,uri,{}});
    const std::array<std::uint8_t,1> json{50};
    const std::array<coap::OptionView,1> format{{{12,json}}};
    emit("json_response",{coap::Type::ACK,coap::Code::Content,0xabcd,token,format,coap::bytes("{\"temperature\":22}")});
    const std::array<std::uint8_t,4> binary{0,0xff,0x80,1};
    emit("binary_non",{coap::Type::NON,coap::Code::Post,0xffff,token,{},binary});
    for (const std::uint16_t delta:std::array<std::uint16_t,5>{12,13,268,269,65535}) {
        const std::array<std::uint8_t,1> value{42};
        const std::array<coap::OptionView,1> options{{{delta,value}}};
        const auto name="delta_"+std::to_string(delta);
        emit(name.c_str(),{coap::Type::CON,coap::Code::Get,0,{},options,{}});
    }
    for (const std::size_t size:std::array<std::size_t,6>{0,12,13,268,269,1024}) {
        std::vector<std::uint8_t> value(size);
        for (std::size_t i=0;i<size;++i) value[i]=static_cast<std::uint8_t>(i);
        const std::array<coap::OptionView,1> options{{{42,value}}};
        const auto name="length_"+std::to_string(size);
        emit(name.c_str(),{coap::Type::CON,coap::Code::Get,65535,{},options,{}});
    }
    for (const std::uint64_t value:std::array<std::uint64_t,6>{0,255,256,65535,65536,0xffffffff}) {
        std::array<std::uint8_t,4> integer{};std::size_t size=0;
        if(!coap::encodeUInt(value,integer,size))std::abort();
        const std::array<coap::OptionView,1> options{{{14,coap::Bytes(integer).first(size)}}};
        const auto name="uint_"+std::to_string(value);
        emit(name.c_str(),{coap::Type::ACK,coap::Code::Content,1,{},options,{}});
    }
    std::array<std::uint8_t,3> block{};std::size_t blockSize=0;
    if(!coap::encodeBlock({0xfffff,true,6},block,blockSize))std::abort();
    const std::array<coap::OptionView,1> blockOption{{{27,coap::Bytes(block).first(blockSize)}}};
    emit("block_max",{coap::Type::CON,coap::Code::Put,1,token,blockOption,binary});
    const std::array<coap::OptionView,3> unicode{{{11,coap::bytes("caf\xc3\xa9")},{11,{}},{15,coap::bytes("x=\xce\xb1")}}};
    emit("unicode_empty_path",{coap::Type::CON,coap::Code::Delete,1,token,unicode,{}});
    const std::array<std::uint8_t,2> etag{0,0xff};
    const std::array<coap::OptionView,4> repeated{{{1,{}},{1,etag},{4,etag},{4,etag}}};
    emit("repeated_opaque",{coap::Type::CON,coap::Code::Get,1,{},repeated,{}});
}

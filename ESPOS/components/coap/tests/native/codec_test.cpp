#include <coap/Codec.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {
unsigned checks = 0;
void check(bool condition, int line) {
    ++checks;
    if (!condition) { std::fprintf(stderr, "COAP_CODEC_FAILED line=%d\n", line); std::abort(); }
}
#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)
template<std::size_t N> void golden(const coap::Message& message, const std::array<std::uint8_t, N>& expected) {
    std::array<std::uint8_t, 2048> output{};
    std::size_t written = 99;
    CHECK(coap::encodeMessage(message, output, written));
    CHECK(written == expected.size());
    CHECK(std::equal(expected.begin(), expected.end(), output.begin()));
    coap::MessageView decoded;
    CHECK(coap::decodeMessage(expected, decoded));
    CHECK(decoded.type == message.type && decoded.code == message.code && decoded.messageId == message.messageId);
    CHECK(decoded.token.size() == message.token.size() && decoded.optionCount == message.options.size());
    CHECK(decoded.payload.size() == message.payload.size());
    std::array<std::uint8_t, 2048> copy{};
    CHECK(coap::encodeMessage(decoded.asMessage(), copy, written));
    CHECK(std::equal(expected.begin(), expected.end(), copy.begin()));
}
void goldens() {
    golden({coap::Type::CON, coap::Code::Empty, 0xabcd, {}, {}, {}}, std::array<std::uint8_t,4>{0x40,0,0xab,0xcd});
    golden({coap::Type::ACK, coap::Code::Empty, 0xabcd, {}, {}, {}}, std::array<std::uint8_t,4>{0x60,0,0xab,0xcd});
    golden({coap::Type::RST, coap::Code::Empty, 0xabcd, {}, {}, {}}, std::array<std::uint8_t,4>{0x70,0,0xab,0xcd});
    const std::array<std::uint8_t,2> token{0xca,0xfe};
    const std::array<coap::OptionView,3> options{{{11,coap::bytes("sensors")},{11,coap::bytes("temp")},{15,coap::bytes("u=cel")}}};
    golden({coap::Type::CON,coap::Code::Get,0x1234,token,options,{}},
        std::array<std::uint8_t,25>{0x42,1,0x12,0x34,0xca,0xfe,0xb7,'s','e','n','s','o','r','s',4,'t','e','m','p',0x45,'u','=','c','e','l'});
    const std::array<std::uint8_t,1> json{50};
    const std::array<coap::OptionView,1> properties{{{12,json}}};
    golden({coap::Type::ACK,coap::Code::Content,0x1234,token,properties,coap::bytes("{}")},
        std::array<std::uint8_t,11>{0x62,69,0x12,0x34,0xca,0xfe,0xc1,50,0xff,'{','}'});
    const std::array<coap::OptionView,1> zeroContent{{{12,{}}}};
    golden({coap::Type::NON,coap::Code::Content,1,{},zeroContent,coap::bytes("ok")},
        std::array<std::uint8_t,8>{0x50,69,0,1,0xc0,0xff,'o','k'});
}
void boundaries() {
    coap::Limits raw; raw.validateKnownOptions = false;
    std::array<std::uint8_t, 2048> encoded{};
    for (const std::uint16_t number : std::array<std::uint16_t,6>{0,12,13,268,269,65535}) {
        for (const std::size_t size : {0,1,12,13,268,269,1024}) {
            const std::vector<std::uint8_t> value(size,0x5a);
            const std::array<coap::OptionView,1> options{{{number,value}}};
            std::size_t written = 0;
            CHECK(coap::encodeMessage({coap::Type::CON,coap::Code::Get,65535,{},options,{}},encoded,written,raw));
            coap::MessageView view;
            CHECK(coap::decodeMessage(coap::Bytes(encoded).first(written),view,raw));
            CHECK(view.optionCount==1 && view.options[0].number==number && view.options[0].value.size()==size);
            CHECK(std::equal(value.begin(),value.end(),view.options[0].value.begin()));
            for (std::size_t capacity = 0; capacity < written; ++capacity) {
                std::array<std::uint8_t,2048> guarded{}; guarded.fill(0xa7);
                std::size_t count=77;
                CHECK(!coap::encodeMessage(view.asMessage(),coap::MutableBytes(guarded).first(capacity),count,raw));
                CHECK(count==0 && std::all_of(guarded.begin(),guarded.end(),[](auto b){return b==0xa7;}));
            }
        }
    }
    for (std::size_t count = 0; count <= 33; ++count) {
        std::vector<coap::OptionView> options(count,{11,{}});
        std::size_t written=0;
        const auto result=coap::encodeMessage({coap::Type::CON,coap::Code::Get,0,{},options,{}},encoded,written);
        CHECK(bool(result)==(count<=32));
        if (result) { coap::MessageView view; CHECK(coap::decodeMessage(coap::Bytes(encoded).first(written),view)); CHECK(view.optionCount==count); }
    }
    std::array<std::uint8_t,8> token{};
    for (std::size_t count=0;count<=8;++count) {
        std::size_t written=0;
        CHECK(coap::encodeMessage({coap::Type::CON,coap::Code::Get,0,coap::Bytes(token).first(count),{},{}},encoded,written));
        coap::MessageView view; CHECK(coap::decodeMessage(coap::Bytes(encoded).first(written),view)); CHECK(view.token.size()==count);
    }
}
void malformed() {
    const auto futureResponse = static_cast<coap::Code>(96);
    CHECK(coap::isResponse(futureResponse) && !coap::isSuccess(futureResponse) && !coap::isSupportedResponse(futureResponse));
    golden({coap::Type::ACK,futureResponse,1,{},{},{}},std::array<std::uint8_t,4>{0x60,96,0,1});
    const std::vector<std::vector<std::uint8_t>> cases{
        {},{0x40},{0x40,1,0},{0,1,0,0},{0x80,1,0,0},{0x49,1,0,0},
        {0x41,1,0,0},{0x40,1,0,0,0xff},{0x40,1,0,0,0xf0},{0x40,1,0,0,0x0f},
        {0x40,1,0,0,0xd0},{0x40,1,0,0,0xe0,0},{0x40,1,0,0,0x0d},{0x40,1,0,0,0x0e,0},
        {0x40,1,0,0,0xb4,'x'}, {0x40,0,0,0,0}, {0x41,0,0,0,1},{0x50,0,0,0},
        {0x60,1,0,0},{0x70,69,0,0},{0x40,32,0,0},{0x40,192,0,0},{0x40,224,0,0},
        {0x40,1,0,0,0xe0,0xfe,0xf2,0x10}, // 65535 + 1.
    };
    for (const auto& input:cases) {
        coap::MessageView view; view.messageId=0xbeef;
        CHECK(!coap::decodeMessage(input,view)); CHECK(view.messageId==0xbeef);
    }
    const std::array<std::uint8_t,8> duplicatedCritical{0x40,1,0,1,0x31,'a',1,'b'};
    coap::MessageView view;
    CHECK(!coap::decodeMessage(duplicatedCritical,view));
    coap::Limits wire; wire.validateKnownOptions=false;
    CHECK(coap::decodeMessage(duplicatedCritical,view,wire));
    std::uint16_t number=0; CHECK(coap::unrecognizedCriticalOption(view,number) && number==3);
    const std::array<std::uint8_t,5> unknownCritical{0x40,1,0,1,0x90};
    CHECK(coap::decodeMessage(unknownCritical,view)); CHECK(coap::unrecognizedCriticalOption(view,number) && number==9);
    const std::array<std::uint8_t,5> unknownElective{0x40,1,0,1,0x20};
    CHECK(coap::decodeMessage(unknownElective,view)); CHECK(!coap::unrecognizedCriticalOption(view,number));
    const std::array<std::uint8_t,5> invalidKnownCritical{0x40,1,0,1,0x30};
    CHECK(!coap::decodeMessage(invalidKnownCritical,view)); CHECK(coap::decodeMessage(invalidKnownCritical,view,wire)); CHECK(coap::unrecognizedCriticalOption(view,number));
    std::array<std::uint8_t,20> output{}; output.fill(0xa7); std::size_t written=99;
    coap::Message alias{coap::Type::CON,coap::Code::Get,1,{}, {},coap::Bytes(output).last(4)};
    // Alias outside the written range is legal; intersecting payload is rejected.
    alias.payload=coap::Bytes(output).first(4);
    CHECK(!coap::encodeMessage(alias,output,written)); CHECK(written==0 && output[0]==0xa7);
    const std::array<coap::OptionView,2> unsorted{{{15,coap::bytes("x")},{11,coap::bytes("x")}}};
    CHECK(!coap::encodeMessage({coap::Type::CON,coap::Code::Get,1,{},unsorted,{}},output,written));
}
void integersAndBlocks() {
    std::array<std::uint8_t,8> output{};
    for (std::uint64_t value : {0ull,1ull,255ull,256ull,65535ull,65536ull,0xffffffffull,0x100000000ull,0xffffffffffffffffull}) {
        std::size_t written=99; CHECK(coap::encodeUInt(value,output,written));
        std::uint64_t read=99; CHECK(coap::decodeUInt(coap::Bytes(output).first(written),read)); CHECK(read==value);
        CHECK((value==0 && written==0) || (value!=0 && output[0]!=0));
        if (written) { const auto before=output; std::size_t failed=9; CHECK(!coap::encodeUInt(value,coap::MutableBytes(output).first(written-1),failed)); CHECK(failed==0 && output==before); }
    }
    const std::array<std::uint8_t,2> leadingZero{0,1}; std::uint64_t value=77;
    CHECK(coap::decodeUInt(leadingZero,value) && value==1); CHECK(!coap::decodeUInt(leadingZero,value,8,true));
    CHECK(!coap::decodeUInt(leadingZero,value,1));
    for (std::uint32_t number : {0u,1u,15u,16u,65535u,0xfffffu}) for (unsigned exponent=0;exponent<=6;++exponent) for (bool more:{false,true}) {
        std::size_t written=0; CHECK(coap::encodeBlock({number,more,static_cast<std::uint8_t>(exponent)},output,written));
        coap::BlockOption block; CHECK(coap::decodeBlock(coap::Bytes(output).first(written),block)); CHECK(block.number==number && block.more==more && block.sizeExponent==exponent && block.blockSize()==(std::size_t{16}<<exponent));
    }
    std::size_t written=0; CHECK(!coap::encodeBlock({0x100000,false,0},output,written)); CHECK(!coap::encodeBlock({0,false,7},output,written));
    const std::array<std::uint8_t,1> bert{7}; coap::BlockOption block; CHECK(!coap::decodeBlock(bert,block));
    CHECK(coap::optionCritical(11) && !coap::optionCritical(12)); CHECK(coap::optionUnsafe(11)); CHECK(coap::optionNoCacheKey(60) && !coap::optionNoCacheKey(62));
    for (unsigned first=0;first<256;++first) {
        const std::array<std::uint8_t,1> byte{static_cast<std::uint8_t>(first)};
        CHECK(coap::validUtf8(byte)==(first<128));
    }
    CHECK(coap::validUtf8(coap::bytes("\xc3\x9f\xce\xa3\xf0\x9f\x98\x80")));
    for (const auto invalid : {"\xc0\x80","\xed\xa0\x80","\xf4\x90\x80\x80","\xe0\x80\x80","\xf0\x80\x80\x80","\xc2"}) CHECK(!coap::validUtf8(coap::bytes(invalid)));
}
}
int main() {
    goldens(); boundaries(); malformed(); integersAndBlocks();
    std::printf("COAP_CODEC_OK checks=%u\n",checks);
}

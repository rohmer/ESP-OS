#include <coap/Codec.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
unsigned checks=0,accepted=0;
void check(bool condition) { ++checks; if (!condition) std::abort(); }
void exercise(coap::Bytes input,const coap::Limits& limits) {
    coap::MessageView message;
    const auto result=coap::decodeMessage(input,message,limits);
    if (!result) return;
    ++accepted;
    check(message.optionCount<=coap::MaximumOptions && message.token.size()<=8);
    std::vector<std::uint8_t> copy(input.size());
    std::size_t written=0;
    check(bool(coap::encodeMessage(message.asMessage(),copy,written,limits)));
    check(written==input.size() && std::equal(copy.begin(),copy.end(),input.begin()));
    std::uint16_t critical=0;
    (void)coap::unrecognizedCriticalOption(message,critical);
    for (std::size_t i=0;i<message.optionCount;++i) {
        const auto& option=message.options[i];
        check(option.value.data()>=input.data() && option.value.data()<=input.data()+input.size());
        check(option.value.size()<=std::size_t(input.data()+input.size()-option.value.data()));
        std::uint64_t integer=0; (void)coap::decodeUInt(option.value,integer);
        coap::BlockOption block; (void)coap::decodeBlock(option.value,block);
        (void)coap::optionValueValid(option);
    }
}
}
int main() {
    std::mt19937 random(0x72527959);
    coap::Limits strict,wire; wire.validateKnownOptions=false;
    std::vector<std::uint8_t> data(1024);
    for (unsigned trial=0;trial<100000;++trial) {
        const auto size=std::size_t(random()%data.size());
        for (std::size_t i=0;i<size;++i) data[i]=static_cast<std::uint8_t>(random());
        exercise(coap::Bytes(data).first(size),trial&1?strict:wire);
    }
    std::array<std::uint8_t,8> token{0,1,2,3,4,5,6,7};
    const std::array<coap::OptionView,3> options{{{11,coap::bytes("sensor")},{11,coap::bytes("temperature")},{15,coap::bytes("unit=celsius")}}};
    std::array<std::uint8_t,128> encoded{}; std::size_t written=0;
    check(bool(coap::encodeMessage({coap::Type::CON,coap::Code::Get,0xcafe,token,options,coap::bytes(std::string_view("\0\xff",2))},encoded,written)));
    for (std::size_t size=0;size<=written;++size) exercise(coap::Bytes(encoded).first(size),wire);
    for (std::size_t offset=0;offset<written;++offset) for (unsigned value=0;value<256;++value) {
        auto mutation=encoded; mutation[offset]=static_cast<std::uint8_t>(value);
        exercise(coap::Bytes(mutation).first(written),wire);
    }
    std::printf("COAP_FUZZ_OK random=100000 mutations=%zu accepted=%u checks=%u\n",written*256,accepted,checks);
}

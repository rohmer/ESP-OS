#include "Test.h"
#include <internal/VaultBase64Url.h>
#include <array>
#include <algorithm>
#include <limits>
#include <string>

namespace {
constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
void canonical(const std::string& input) {
    vault::internal::VaultParsedValue parsed;
    parsed.cost=255;parsed.hasHash=true;
    std::memset(parsed.salt,0xA5,sizeof(parsed.salt));std::memset(parsed.hash,0xA5,sizeof(parsed.hash));
    auto result=vault::internal::parseHash(input.c_str(),parsed);
    if (result) {
        char output[VAULT_MAX_HASH_LENGTH+1]{}; std::size_t written=0;
        CHECK(parsed.hasHash && parsed.cost>=4 && parsed.cost<=16);
        CHECK(vault::internal::encodeHash(parsed.cost,parsed.salt,parsed.hash,output,sizeof(output),written));
        CHECK(std::string(input.c_str())==output);
    } else {
        CHECK(parsed.cost==0 && !parsed.hasHash &&
            std::all_of(std::begin(parsed.salt),std::end(parsed.salt),[](auto byte){return byte==0;}) &&
            std::all_of(std::begin(parsed.hash),std::end(parsed.hash),[](auto byte){return byte==0;}));
    }
}
std::uint32_t next(std::uint32_t& state) { state^=state<<13;state^=state>>17;state^=state<<5;return state; }
}
int main() {
    vault::internal::VaultParsedValue parsed;
    CHECK(vault::internal::parseHash(test::hash,parsed));
    CHECK(vault::internal::parseSalt(test::salt,parsed));
    const char* invalid[]={"", "$vault$", "$vault$v1$", "$vault$v2$c4$AAECAwQFBgcICQoLDA0ODw", "$knot$v1$c4$AAECAwQFBgcICQoLDA0ODw", "$2b$12$abcdef", "$vault$v1$c04$AAECAwQFBgcICQoLDA0ODw", "$vault$v1$c+4$AAECAwQFBgcICQoLDA0ODw", "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw="};
    for (auto value:invalid) {
        CHECK(!vault::internal::parseHash(value,parsed));
        CHECK(!vault::internal::parseSalt(value,parsed));
    }
    CHECK(!vault::internal::parseHash(nullptr,parsed));
    CHECK(!vault::internal::parseSalt(nullptr,parsed));
    const std::string suffix="$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c";
    for (unsigned cost=0;cost<256;++cost) {
        const auto value="$vault$v1$c"+std::to_string(cost)+suffix;
        CHECK(static_cast<bool>(vault::internal::parseHash(value.c_str(),parsed))==(cost>=4 && cost<=16));
        CHECK(!vault::internal::parseHash(("$vault$v1$c0"+std::to_string(cost)+suffix).c_str(),parsed));
    }
    std::string salted=test::salt;
    const auto saltIndex=std::strchr(alphabet,salted.back())-alphabet;
    for (std::size_t offset=1;offset<16;++offset) {
        auto changed=salted;changed.back()=alphabet[saltIndex+offset];
        CHECK(!vault::internal::parseSalt(changed.c_str(),parsed));
    }
    std::string hashed=test::hash;
    const auto hashIndex=std::strchr(alphabet,hashed.back())-alphabet;
    for (std::size_t offset=1;offset<4;++offset) {
        auto changed=hashed;changed.back()=alphabet[hashIndex+offset];
        CHECK(!vault::internal::parseHash(changed.c_str(),parsed));
    }
    for (std::size_t i=0;i<hashed.size();++i) {
        for (unsigned value=0;value<256;++value) {
            auto changed=hashed;changed[i]=static_cast<char>(value);
            canonical(changed);
        }
        auto shortened=hashed.substr(0,i);
        CHECK(!vault::internal::parseHash(shortened.c_str(),parsed));
    }
    std::uint32_t seed=0xD7C09A1Bu;
    for (unsigned i=0;i<20000;++i) {
        std::string candidate(next(seed)%257,' ');
        for (auto& c:candidate)c=static_cast<char>(next(seed)&255);
        canonical(candidate);
    }
    std::array<char,VAULT_MAX_HASH_LENGTH+1> unterminated;unterminated.fill('x');
    CHECK(!vault::internal::parseHash(unterminated.data(),parsed));
    CHECK(!vault::internal::parseSalt(unterminated.data(),parsed));
    std::array<std::uint8_t,257> bytes{};std::array<char,400> encoded{};std::array<std::uint8_t,257> decoded{};
    for (std::size_t size=0;size<=bytes.size();++size) {
        for (std::size_t i=0;i<size;++i)bytes[i]=static_cast<std::uint8_t>((i*131+size)&255);
        std::size_t count=0,recovered=0;
        CHECK(vault::internal::base64UrlEncode(bytes.data(),size,encoded.data(),encoded.size(),count));
        CHECK(vault::internal::base64UrlDecode(encoded.data(),count,decoded.data(),decoded.size(),recovered));
        CHECK(recovered==size && std::memcmp(bytes.data(),decoded.data(),size)==0);
    }
    CHECK(vault::internal::base64UrlEncodedLength(std::numeric_limits<std::size_t>::max())==std::numeric_limits<std::size_t>::max());
    std::array<std::uint8_t,32> digest{}, other{};
    CHECK(vault::internal::constantTimeEqual(digest.data(),other.data(),digest.size()));
    for (std::size_t i=0;i<digest.size();++i)for (unsigned bit=0;bit<8;++bit) {
        other[i]=static_cast<std::uint8_t>(1u<<bit);
        CHECK(!vault::internal::constantTimeEqual(digest.data(),other.data(),digest.size()));
        other[i]=0;
    }
    return test::done("canonical-parser-base64-mutations");
}

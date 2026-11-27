#include "Test.h"
#include <array>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

int main() {
    static_assert(!std::is_copy_constructible_v<Vault>);
    static_assert(!std::is_copy_constructible_v<VaultCompareOperation>);
    static_assert(!std::is_move_constructible_v<VaultCompareOperation>);
    static_assert(std::is_same_v<vault::Vault, Vault>);
    CHECK(VAULT_DEFAULT_COST == 14);
    CHECK(vault::internal::iterationsForCost(14) == 1024000);
    CHECK(vault::internal::iterationsForCost(16) == 4096000);
    for (unsigned cost=0;cost<256;++cost) {
        const auto iterations=vault::internal::iterationsForCost(static_cast<std::uint8_t>(cost));
        CHECK(iterations == (cost>=4 && cost<=16 ? (1000u << (cost-4)) : 0u));
    }
    Vault uninitialized;
    CHECK(!uninitialized.initialized());
    CHECK(!uninitialized.hash("password"));
    CHECK(!uninitialized.compare("password",test::hash));
    Vault vault;
    auto config=test::config();
    CHECK(vault.init(config));
    CHECK(vault.initialized());
    CHECK(vault.init(config).code == VaultCode::AlreadyInitialized);
    CHECK(vault.compare("password",test::hash).match);
    const auto wrong=vault.compare("wrong",test::hash);
    CHECK(wrong && !wrong.match);
    CHECK(!vault.compare(static_cast<const char*>(nullptr),test::hash));
    CHECK(!vault.compare("password",nullptr));
    CHECK(!vault.hash(static_cast<const char*>(nullptr)));
    CHECK(!vault.hash(static_cast<const std::uint8_t*>(nullptr),0));
    CHECK(!vault.hash("password",static_cast<const char*>(nullptr)));
    CHECK(vault.hash("password",test::salt));
    CHECK(std::strcmp(vault.hash("password",test::salt).value,test::hash)==0);

    std::array<std::uint8_t,74> password{};
    for (std::size_t length=0;length<=73;++length) {
        for (std::size_t i=0;i<length;++i) password[i]=static_cast<std::uint8_t>(i+1);
        auto hash=vault.hash(password.data(),length,test::salt);
        CHECK(static_cast<bool>(hash)==(length<=72));
        if (length<=72) {
            CHECK(vault.compare(password.data(),length,hash.value).match);
            password[length]=0x99;
            if (length) {
                password[0]^=0x55;
                CHECK(!vault.compare(password.data(),length,hash.value).match);
                password[0]^=0x55;
            }
        } else CHECK(hash.code==VaultCode::PasswordTooLong);
    }
    std::array<char,74> text{};
    text.fill('x'); text[72]='\0';
    CHECK(vault.hash(text.data(),test::salt));
    text[72]='x'; text[73]='\0';
    CHECK(vault.hash(text.data(),test::salt).code==VaultCode::PasswordTooLong);
    const std::uint8_t binary[]={'p','a',0,'s','s'};
    auto binaryHash=vault.hash(binary,sizeof(binary),test::salt);
    CHECK(binaryHash);
    CHECK(vault.compare(binary,sizeof(binary),binaryHash.value).match);
    CHECK(!vault.compare("pa",binaryHash.value).match);
    CHECK(vault.getCost(test::hash).value==4);
    CHECK(vault.getRounds(test::hash).value==4);
    const auto info=vault.getInfo(test::hash);
    CHECK(info && info.cost==4 && std::strcmp(info.version,"v1")==0);
    CHECK(!vault.needsRehash(test::hash));
    CHECK(vault.needsRehash(test::hash,14));
    CHECK(!vault.needsRehash(test::hash,4));
    CHECK(vault.needsRehash("broken",4));
    CHECK(vault.deinit());
    CHECK(!vault.initialized());
    CHECK(!vault.compare("password",test::hash));
    CHECK(vault.init(config));

    for (unsigned minimum=0;minimum<18;++minimum) {
        for (unsigned maximum=0;maximum<18;++maximum) {
            Vault other;
            auto c=test::config();
            c.minCost=static_cast<std::uint8_t>(minimum);
            c.maxCost=static_cast<std::uint8_t>(maximum);
            const bool valid=minimum>=4 && minimum<=4 && maximum>=4 && maximum<=16;
            CHECK(static_cast<bool>(other.init(c))==valid);
        }
    }
    for (auto limit : {std::size_t{0},std::size_t{1},std::size_t{72},std::size_t{73},std::numeric_limits<std::size_t>::max()}) {
        Vault other; auto c=test::config(); c.maxPasswordLength=limit;
        CHECK(static_cast<bool>(other.init(c))==(limit>=1 && limit<=72));
    }
    // Exactly max+1 readable bytes, deliberately without a terminator. Every
    // text route must reject at its configured bound, including alias preflight.
    // ASan catches a scan that incorrectly uses the global 72-byte maximum.
    for (std::size_t limit=1;limit<=VAULT_MAX_PASSWORD_LENGTH;++limit) {
        Vault limited; auto c=test::config(); c.maxPasswordLength=limit;
        CHECK(limited.init(c));
        std::vector<char> unterminated(limit+1,'x');
        CHECK(limited.hash(unterminated.data()).code==VaultCode::PasswordTooLong);
        CHECK(limited.hash(unterminated.data(),std::uint8_t{4}).code==VaultCode::PasswordTooLong);
        CHECK(limited.hash(unterminated.data(),test::salt).code==VaultCode::PasswordTooLong);
        char output[VAULT_MAX_HASH_LENGTH+1]{};
        CHECK(limited.hashTo(unterminated.data(),output,sizeof(output)).code==VaultCode::PasswordTooLong);
        CHECK(output[0]=='\0');
        CHECK(limited.hashTo(unterminated.data(),std::uint8_t{4},output,sizeof(output)).code==VaultCode::PasswordTooLong);
        CHECK(output[0]=='\0');
        CHECK(limited.hashTo(unterminated.data(),test::salt,output,sizeof(output)).code==VaultCode::PasswordTooLong);
        CHECK(output[0]=='\0');
        CHECK(limited.compare(unterminated.data(),test::hash).code==VaultCode::PasswordTooLong);
        VaultCompareOperation operation;
        CHECK(limited.beginCompare(operation,unterminated.data(),test::hash).code==VaultCode::PasswordTooLong);
        CHECK(!operation.active());
    }
    for (unsigned cost=0;cost<256;++cost) {
        Vault other;auto c=test::config();c.defaultCost=static_cast<std::uint8_t>(cost);
        CHECK(static_cast<bool>(other.init(c))==(cost>=4 && cost<=16));
    }
    for (unsigned placement=0;placement<256;++placement) {
        Vault other;auto c=test::config();c.memory.allocation=static_cast<grasp::Placement>(placement);
        auto result=other.init(c);
        CHECK(static_cast<bool>(result)==(placement<=2));
        if (placement==3)CHECK(result.code==VaultCode::AllocationFailed);
        if (placement>3)CHECK(result.code==VaultCode::InvalidArgument);
    }
    Vault ordinaryCompare; auto nonconstant=test::config(); nonconstant.useConstantTimeCompare=false;
    CHECK(ordinaryCompare.init(nonconstant).code==VaultCode::InvalidArgument);

    auto callback=test::config(); callback.randomFill=test::deterministicRandom;
    Vault random; CHECK(random.init(callback));
    CHECK(std::strcmp(random.genSalt().value,test::salt)==0);
    CHECK(std::strcmp(random.hash("password").value,test::hash)==0);
    auto entropyFailure=test::config(); entropyFailure.randomFill=test::rejectRandom;
    Vault fail; CHECK(fail.init(entropyFailure));
    CHECK(fail.genSalt().code==VaultCode::EntropyFailed);
    CHECK(fail.hash("password").code==VaultCode::EntropyFailed);
    CHECK(fail.hash("password",test::salt)); // Verification/manual salt never requires RNG.
    CHECK(fail.compare("password",test::hash).match);
    unsigned offset=19;auto contextual=test::config();contextual.randomFill=test::deterministicRandom;contextual.randomContext=&offset;
    Vault context;CHECK(context.init(contextual));
    auto contextualSalt=context.genSalt();CHECK(contextualSalt);
    vault::internal::VaultParsedValue parsed;CHECK(vault::internal::parseSalt(contextualSalt.value,parsed));CHECK(parsed.salt[0]==19);
    return test::done("contracts");
}

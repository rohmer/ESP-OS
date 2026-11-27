#include "Test.h"
#include <array>
#include <string>

int main() {
    Vault vault; auto config=test::config(); config.randomFill=test::deterministicRandom;
    CHECK(vault.init(config));
    const auto saltLength=std::strlen(test::salt), hashLength=std::strlen(test::hash);
    for (std::size_t capacity=0;capacity<100;++capacity) {
        std::array<unsigned char,256> data; data.fill(0xA5);
        auto* output=reinterpret_cast<char*>(data.data()+16);
        auto result=vault.hashTo("password",test::salt,output,capacity);
        CHECK(static_cast<bool>(result)==(capacity>hashLength));
        for (std::size_t i=0;i<16;++i) CHECK(data[i]==0xA5);
        for (std::size_t i=16+capacity;i<data.size();++i) CHECK(data[i]==0xA5);
        if (result) CHECK(std::strcmp(output,test::hash)==0);
        else if (capacity) CHECK(output[0]=='\0');
        data.fill(0xA5);
        result=vault.genSaltTo(4,output,capacity);
        CHECK(static_cast<bool>(result)==(capacity>saltLength));
        for (std::size_t i=0;i<16;++i) CHECK(data[i]==0xA5);
        for (std::size_t i=16+capacity;i<data.size();++i) CHECK(data[i]==0xA5);
        if (result) CHECK(std::strcmp(output,test::salt)==0);
        else if (capacity) CHECK(output[0]=='\0');
    }
    CHECK(!vault.hashTo("password",test::salt,nullptr,100));
    CHECK(!vault.genSaltTo(4,nullptr,100));
    char output[192];
    for (unsigned mode=0;mode<5;++mode) {
        std::memset(output,'x',sizeof(output));
        VaultResult result;
        if (mode==0) result=vault.hashTo(nullptr,test::salt,output,sizeof(output));
        if (mode==1) result=vault.hashTo("password","bad-salt",output,sizeof(output));
        if (mode==2) result=vault.hashTo("password",static_cast<std::uint8_t>(255),output,sizeof(output));
        if (mode==3) result=vault.genSaltTo(255,output,sizeof(output));
        if (mode==4) { Vault uninitialized; result=uninitialized.hashTo("password",output,sizeof(output)); }
        CHECK(!result);
        CHECK(output[0]=='\0');
    }
    std::uint8_t rawSalt[16]{}, rawHash[32]{};
    std::size_t written=123;
    char canary='X';
    CHECK(!vault::internal::encodeSalt(4,rawSalt,&canary,0,written));
    CHECK(canary=='X' && written==0);
    written=123;
    CHECK(!vault::internal::encodeHash(4,rawSalt,rawHash,&canary,0,written));
    CHECK(canary=='X' && written==0);
    for (unsigned mode=0;mode<6;++mode) {
        for (int offset:{-8,0,1,8}) {
            std::array<char,256> storage;storage.fill('!');
            auto* password=storage.data()+32;std::memcpy(password,"password",9);
            const auto original=storage;auto* output=password+offset;
            VaultResult result;
            if (mode==0)result=vault.hashTo(password,output,100);
            if (mode==1)result=vault.hashTo(password,4,output,100);
            if (mode==2)result=vault.hashTo(password,test::salt,output,100);
            if (mode==3)result=vault.hashTo(reinterpret_cast<std::uint8_t*>(password),9,output,100);
            if (mode==4)result=vault.hashTo(reinterpret_cast<std::uint8_t*>(password),9,4,output,100);
            if (mode==5)result=vault.hashTo(reinterpret_cast<std::uint8_t*>(password),9,test::salt,output,100);
            CHECK(result.code==VaultCode::InvalidArgument);
            CHECK(storage==original); // Input and output are both left untouched.
        }
    }
    for (int offset:{-8,0,1,20}) {
        std::array<char,256> storage;storage.fill('!');auto* salt=storage.data()+32;
        std::memcpy(salt,test::salt,saltLength+1);const auto original=storage;
        CHECK(vault.hashTo("password",salt,salt+offset,100).code==VaultCode::InvalidArgument);
        CHECK(storage==original);
        CHECK(vault.hashTo(reinterpret_cast<const std::uint8_t*>("password"),8,salt,salt+offset,100).code==VaultCode::InvalidArgument);
        CHECK(storage==original);
    }
    std::array<char,256> adjacent{};std::memcpy(adjacent.data(),"password",9);
    CHECK(vault.hashTo(adjacent.data(),test::salt,adjacent.data()+9,100));
    CHECK(std::strcmp(adjacent.data(),"password")==0);
    return test::done("caller-buffer-canaries");
}

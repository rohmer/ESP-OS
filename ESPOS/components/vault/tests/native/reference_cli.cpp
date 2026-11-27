#include "Test.h"
#include <array>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

bool hex(const std::string& value,std::vector<std::uint8_t>& output) {
    output.clear();if (value=="-")return true;
    if (value.size()%2)return false;
    const auto digit=[](char c)->int {return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};
    for (std::size_t i=0;i<value.size();i+=2) {
        int high=digit(value[i]),low=digit(value[i+1]);if (high<0||low<0)return false;
        output.push_back(static_cast<std::uint8_t>((high<<4)|low));
    }
    return true;
}
int main() {
    std::string line;
    while (std::getline(std::cin,line)) {
        std::istringstream stream(line);std::string mode,keyHex,inputHex;std::uint32_t iterations=0;
        stream>>mode>>keyHex>>inputHex>>iterations;
        std::vector<std::uint8_t> key,input;std::array<std::uint8_t,32> output{};
        if (!stream || !hex(keyHex,key) || !hex(inputHex,input) || key.size()>1024 || input.size()>1024) return 2;
        const std::uint8_t empty=0;const auto* keyData=key.empty()?&empty:key.data();const auto* inputData=input.empty()?&empty:input.data();
        VaultResult result;
        if (mode=="pbkdf2")result=vault::internal::pbkdf2Sha256(keyData,key.size(),inputData,input.size(),iterations,output.data(),output.size());
        else if (mode=="hmac") {
            vault::internal::HmacSha256Context* context=nullptr;
            result=vault::internal::hmacSha256Create(context,keyData,key.size(),grasp::Placement::Internal);
            if (result)result=vault::internal::hmacSha256Digest(context,inputData,input.size(),output.data(),output.size());
            vault::internal::hmacSha256Destroy(context);
        } else return 3;
        if (!result) { std::cout<<"ERROR "<<static_cast<unsigned>(result.code)<<'\n';continue; }
        constexpr char alphabet[]="0123456789abcdef";
        for (auto byte:output)std::cout<<alphabet[byte>>4]<<alphabet[byte&15];
        std::cout<<'\n';
    }
}

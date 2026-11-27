#include "FaultCrypto.h"
#include <internal/VaultCrypto.h>
#include <cstring>

// Deliberately noncryptographic backend for deterministic error-path tests.
// Actual crypto correctness is checked through CNG/PSA/OpenSSL and Python.
namespace vault::internal {
struct HmacSha256Context { unsigned char key[VAULT_MAX_PASSWORD_LENGTH]{}; };
VaultResult randomBytes(std::uint8_t* output,std::size_t size) {
    if (fault::mode==fault::Mode::Random) return VaultResult::failure(VaultCode::EntropyFailed,"injected entropy failure");
    if (!output || !size) return VaultResult::failure(VaultCode::InvalidArgument,"invalid test entropy input");
    for (std::size_t i=0;i<size;++i)output[i]=static_cast<std::uint8_t>(i);
    return VaultResult::success();
}
VaultResult pbkdf2Sha256(const std::uint8_t*,std::size_t,const std::uint8_t*,std::size_t,std::uint32_t,std::uint8_t* output,std::size_t size) {
    if (fault::mode==fault::Mode::Pbkdf2) return VaultResult::failure(VaultCode::HashFailed,"injected PBKDF2 failure");
    std::memset(output,0,size); return VaultResult::success();
}
VaultResult hmacSha256Create(HmacSha256Context*& context,const std::uint8_t* key,std::size_t size,grasp::Placement placement) {
    if (fault::mode==fault::Mode::HmacCreate) return VaultResult::failure(VaultCode::CryptoError,"injected HMAC creation failure");
    context=grasp::create<HmacSha256Context>(placement);
    if (!context) return VaultResult::failure(VaultCode::AllocationFailed,"injected HMAC allocation failure");
    if (size)std::memcpy(context->key,key,size);
    ++fault::liveContexts;return VaultResult::success();
}
VaultResult hmacSha256Digest(HmacSha256Context*,const std::uint8_t*,std::size_t,std::uint8_t* output,std::size_t size) {
    ++fault::digestCalls;
    if (fault::mode==fault::Mode::HmacDigest) return VaultResult::failure(VaultCode::HashFailed,"injected HMAC digest failure");
    std::memset(output,0,size);return VaultResult::success();
}
void hmacSha256Destroy(HmacSha256Context*& context) {
    if (!context)return;
    secureZero(context,sizeof(*context));grasp::destroy(context);context=nullptr;--fault::liveContexts;
}
const char* cryptoBackendName() {return "test-fault-backend";}
}

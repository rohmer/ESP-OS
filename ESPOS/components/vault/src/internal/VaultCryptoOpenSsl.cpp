#include "VaultCrypto.h"

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/params.h>
#include <openssl/rand.h>

#include <climits>
#include <cstring>

namespace vault::internal {

struct HmacSha256Context {
    EVP_MAC* algorithm{nullptr};
    EVP_MAC_CTX* mac{nullptr};
    uint8_t key[VAULT_MAX_PASSWORD_LENGTH]{};
    size_t keySize{0};
};

VaultResult randomBytes(uint8_t* output, size_t outputSize)
{
    if (!output || outputSize == 0 || outputSize > INT_MAX) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid random output");
    }
    if (RAND_bytes(output, static_cast<int>(outputSize)) != 1) {
        secureZero(output, outputSize);
        return VaultResult::failure(VaultCode::EntropyFailed, "OpenSSL random generation failed");
    }
    return VaultResult::success();
}

VaultResult pbkdf2Sha256(const uint8_t* password, size_t passwordSize,
    const uint8_t* salt, size_t saltSize, uint32_t iterations,
    uint8_t* output, size_t outputSize)
{
    if (!password || !salt || !output || iterations == 0 || iterations > INT_MAX ||
        passwordSize > INT_MAX || saltSize > INT_MAX || outputSize == 0 || outputSize > INT_MAX) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid PBKDF2 input");
    }
    if (PKCS5_PBKDF2_HMAC(reinterpret_cast<const char*>(password), static_cast<int>(passwordSize),
            salt, static_cast<int>(saltSize), static_cast<int>(iterations), EVP_sha256(),
            static_cast<int>(outputSize), output) != 1) {
        secureZero(output, outputSize);
        return VaultResult::failure(VaultCode::HashFailed, "OpenSSL PBKDF2 calculation failed");
    }
    return VaultResult::success();
}

VaultResult hmacSha256Create(HmacSha256Context*& context,
    const uint8_t* key, size_t keySize, grasp::Placement placement)
{
    if (context || !key || keySize > VAULT_MAX_PASSWORD_LENGTH) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid HMAC input");
    }
    auto* created = grasp::create<HmacSha256Context>(placement);
    if (!created) return VaultResult::failure(VaultCode::AllocationFailed, "HMAC context allocation failed");
    created->algorithm = EVP_MAC_fetch(nullptr, "HMAC", nullptr);
    if (created->algorithm) created->mac = EVP_MAC_CTX_new(created->algorithm);
    if (!created->mac) {
        hmacSha256Destroy(created);
        return VaultResult::failure(VaultCode::CryptoError, "OpenSSL HMAC provider unavailable");
    }
    if (keySize) std::memcpy(created->key, key, keySize);
    created->keySize = keySize;
    context = created;
    return VaultResult::success();
}

VaultResult hmacSha256Digest(HmacSha256Context* context, const uint8_t* input,
    size_t inputSize, uint8_t* output, size_t outputSize)
{
    if (!context || !context->mac || (!input && inputSize) || !output || outputSize < VAULT_RAW_HASH_LENGTH) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid HMAC input");
    }
    char digest[] = "SHA256";
    OSSL_PARAM parameters[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, digest, 0), OSSL_PARAM_construct_end()};
    size_t written = 0;
    int status = EVP_MAC_init(context->mac, context->key, context->keySize, parameters);
    if (status == 1 && inputSize) status = EVP_MAC_update(context->mac, input, inputSize);
    if (status == 1) status = EVP_MAC_final(context->mac, output, &written, VAULT_RAW_HASH_LENGTH);
    if (status != 1 || written != VAULT_RAW_HASH_LENGTH) {
        secureZero(output, VAULT_RAW_HASH_LENGTH);
        return VaultResult::failure(VaultCode::HashFailed, "OpenSSL HMAC calculation failed");
    }
    return VaultResult::success();
}

void hmacSha256Destroy(HmacSha256Context*& context)
{
    if (!context) return;
    EVP_MAC_CTX_free(context->mac);
    EVP_MAC_free(context->algorithm);
    secureZero(context, sizeof(*context));
    grasp::destroy(context);
    context = nullptr;
}

const char* cryptoBackendName() { return "openssl3"; }

} // namespace vault::internal

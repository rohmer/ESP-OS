#include "VaultCrypto.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include <limits>

namespace vault::internal {

struct HmacSha256Context {
    BCRYPT_ALG_HANDLE algorithm{nullptr};
    BCRYPT_HASH_HANDLE hash{nullptr};
    uint8_t* storage{nullptr};
    ULONG storageSize{0};
    bool initialized{false};
};

namespace {
bool success(NTSTATUS status) noexcept { return status >= 0; }
bool fitsUlong(size_t value) noexcept { return value <= std::numeric_limits<ULONG>::max(); }

struct Algorithm {
    BCRYPT_ALG_HANDLE handle{nullptr};
    ~Algorithm() noexcept { if (handle) (void)BCryptCloseAlgorithmProvider(handle, 0); }
};
} // namespace

VaultResult randomBytes(uint8_t* output, size_t outputSize)
{
    if (!output || outputSize == 0 || !fitsUlong(outputSize)) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid random output");
    }
    if (!success(BCryptGenRandom(nullptr, output, static_cast<ULONG>(outputSize), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
        secureZero(output, outputSize);
        return VaultResult::failure(VaultCode::EntropyFailed, "Windows random generation failed");
    }
    return VaultResult::success();
}

VaultResult pbkdf2Sha256(const uint8_t* password, size_t passwordSize,
    const uint8_t* salt, size_t saltSize, uint32_t iterations,
    uint8_t* output, size_t outputSize)
{
    if (!password || !salt || !output || iterations == 0 || outputSize == 0 ||
        !fitsUlong(passwordSize) || !fitsUlong(saltSize) || !fitsUlong(outputSize)) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid PBKDF2 input");
    }
    Algorithm algorithm;
    if (!success(BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM,
            nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))) {
        return VaultResult::failure(VaultCode::CryptoError, "Windows SHA256 provider unavailable");
    }
    const auto status = BCryptDeriveKeyPBKDF2(algorithm.handle,
        const_cast<PUCHAR>(password), static_cast<ULONG>(passwordSize),
        const_cast<PUCHAR>(salt), static_cast<ULONG>(saltSize), iterations,
        output, static_cast<ULONG>(outputSize), 0);
    if (!success(status)) {
        secureZero(output, outputSize);
        return VaultResult::failure(VaultCode::HashFailed, "Windows PBKDF2 calculation failed");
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
    auto status = BCryptOpenAlgorithmProvider(&created->algorithm, BCRYPT_SHA256_ALGORITHM,
        nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    ULONG propertySize = 0;
    if (success(status)) status = BCryptGetProperty(created->algorithm, BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&created->storageSize), sizeof(created->storageSize), &propertySize, 0);
    if (!success(status) || propertySize != sizeof(created->storageSize) || !created->storageSize) {
        hmacSha256Destroy(created);
        return VaultResult::failure(VaultCode::CryptoError, "Windows HMAC provider setup failed");
    }
    created->storage = static_cast<uint8_t*>(grasp::allocate(created->storageSize, placement));
    if (!created->storage) {
        hmacSha256Destroy(created);
        return VaultResult::failure(VaultCode::AllocationFailed, "HMAC object allocation failed");
    }
    // Windows 8+ reusable objects reset after FinishHash. The keyed state is
    // retained rather than reallocating for each PBKDF2 U iteration.
    status = BCryptCreateHash(created->algorithm, &created->hash, created->storage,
        created->storageSize, const_cast<PUCHAR>(key), static_cast<ULONG>(keySize), BCRYPT_HASH_REUSABLE_FLAG);
    if (!success(status)) {
        hmacSha256Destroy(created);
        return VaultResult::failure(VaultCode::CryptoError, "Windows reusable HMAC initialization failed");
    }
    created->initialized = true;
    context = created;
    return VaultResult::success();
}

VaultResult hmacSha256Digest(HmacSha256Context* context, const uint8_t* input,
    size_t inputSize, uint8_t* output, size_t outputSize)
{
    if (!context || !context->initialized || (!input && inputSize) || !output ||
        outputSize < VAULT_RAW_HASH_LENGTH || !fitsUlong(inputSize)) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid HMAC input");
    }
    NTSTATUS status = 0;
    if (inputSize) status = BCryptHashData(context->hash, const_cast<PUCHAR>(input), static_cast<ULONG>(inputSize), 0);
    if (success(status)) status = BCryptFinishHash(context->hash, output, VAULT_RAW_HASH_LENGTH, 0);
    if (!success(status)) {
        context->initialized = false;
        secureZero(output, VAULT_RAW_HASH_LENGTH);
        return VaultResult::failure(VaultCode::HashFailed, "Windows HMAC calculation failed");
    }
    return VaultResult::success();
}

void hmacSha256Destroy(HmacSha256Context*& context)
{
    if (!context) return;
    // The provider can reference caller-owned storage until DestroyHash.
    if (context->hash) (void)BCryptDestroyHash(context->hash);
    if (context->algorithm) (void)BCryptCloseAlgorithmProvider(context->algorithm, 0);
    secureZero(context->storage, context->storageSize);
    grasp::free(context->storage);
    secureZero(context, sizeof(*context));
    grasp::destroy(context);
    context = nullptr;
}

const char* cryptoBackendName() { return "windows-cng"; }

} // namespace vault::internal

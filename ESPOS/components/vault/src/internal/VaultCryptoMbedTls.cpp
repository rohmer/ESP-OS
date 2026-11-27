#include "VaultCrypto.h"

// ESP-IDF 6.1 ships Mbed TLS 4 and TF-PSA-Crypto; the original library's
// md.h/pkcs5.h interfaces no longer exist in this SDK.
#include <psa/crypto.h>

#include <limits>

namespace vault::internal {

struct HmacSha256Context {
    mbedtls_svc_key_id_t key{};
    bool initialized{false};
};

VaultResult randomBytes(uint8_t* output, size_t outputSize)
{
    if (output == nullptr || outputSize == 0) {
        return VaultResult::failure(VaultCode::InvalidArgument, "random output is required");
    }
    // SDK random hooks need active hardware entropy. The application owns
    // those RF/ADC prerequisites through VaultConfig::randomFill; this library
    // neither seizes the ADC nor silently substitutes weak entropy.
    return VaultResult::failure(VaultCode::EntropyFailed,
        "ESP password hashing requires an explicitly configured entropy provider");
}

VaultResult pbkdf2Sha256(const uint8_t* password, size_t passwordSize,
    const uint8_t* salt, size_t saltSize, uint32_t iterations,
    uint8_t* output, size_t outputSize)
{
    if (password == nullptr || salt == nullptr || output == nullptr ||
        iterations == 0 || outputSize == 0 ||
        outputSize > std::numeric_limits<uint32_t>::max()) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid PBKDF2 input");
    }
    // ESP-IDF initializes PSA during system startup. Each call owns an
    // independent derivation; provider storage is released by abort on all paths.
    psa_key_derivation_operation_t operation = PSA_KEY_DERIVATION_OPERATION_INIT;
    psa_status_t status = psa_key_derivation_setup(&operation, PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256));
    if (status == PSA_SUCCESS) {
        status = psa_key_derivation_input_integer(&operation, PSA_KEY_DERIVATION_INPUT_COST, iterations);
    }
    if (status == PSA_SUCCESS) {
        status = psa_key_derivation_input_bytes(&operation, PSA_KEY_DERIVATION_INPUT_SALT, salt, saltSize);
    }
    if (status == PSA_SUCCESS) {
        status = psa_key_derivation_input_bytes(&operation, PSA_KEY_DERIVATION_INPUT_PASSWORD, password, passwordSize);
    }
    if (status == PSA_SUCCESS) status = psa_key_derivation_output_bytes(&operation, output, outputSize);
    const auto abortStatus = psa_key_derivation_abort(&operation);
    if (status != PSA_SUCCESS || abortStatus != PSA_SUCCESS) {
        secureZero(output, outputSize);
        return VaultResult::failure(VaultCode::HashFailed, "PSA PBKDF2 calculation failed");
    }
    return VaultResult::success();
}

VaultResult hmacSha256Create(HmacSha256Context*& context,
    const uint8_t* key, size_t keySize, grasp::Placement placement)
{
    if (context != nullptr || key == nullptr || keySize > VAULT_MAX_PASSWORD_LENGTH) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid HMAC input");
    }
    auto* created = grasp::create<HmacSha256Context>(placement);
    if (!created) return VaultResult::failure(VaultCode::AllocationFailed, "HMAC context allocation failed");
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    // PSA rejects empty imported keys. Empty and one-byte-zero HMAC keys
    // produce the identical all-zero padded SHA256 key block.
    const uint8_t zeroKey = 0;
    const auto status = psa_import_key(&attributes, keySize ? key : &zeroKey,
        keySize ? keySize : 1, &created->key);
    psa_reset_key_attributes(&attributes);
    if (status != PSA_SUCCESS) {
        secureZero(created, sizeof(*created));
        grasp::destroy(created);
        return VaultResult::failure(status == PSA_ERROR_INSUFFICIENT_MEMORY
            ? VaultCode::AllocationFailed : VaultCode::CryptoError, "PSA HMAC key import failed");
    }
    created->initialized = true;
    context = created;
    return VaultResult::success();
}

VaultResult hmacSha256Digest(HmacSha256Context* context, const uint8_t* input,
    size_t inputSize, uint8_t* output, size_t outputSize)
{
    if (context == nullptr || !context->initialized || (input == nullptr && inputSize != 0) ||
        output == nullptr || outputSize < VAULT_RAW_HASH_LENGTH) {
        return VaultResult::failure(VaultCode::InvalidArgument, "invalid HMAC input");
    }
    size_t written = 0;
    const auto status = psa_mac_compute(context->key, PSA_ALG_HMAC(PSA_ALG_SHA_256),
        input, inputSize, output, VAULT_RAW_HASH_LENGTH, &written);
    if (status != PSA_SUCCESS || written != VAULT_RAW_HASH_LENGTH) {
        secureZero(output, VAULT_RAW_HASH_LENGTH);
        return VaultResult::failure(VaultCode::HashFailed, "PSA HMAC calculation failed");
    }
    return VaultResult::success();
}

void hmacSha256Destroy(HmacSha256Context*& context)
{
    if (!context) return;
    if (context->initialized) (void)psa_destroy_key(context->key);
    secureZero(context, sizeof(*context));
    grasp::destroy(context);
    context = nullptr;
}

const char* cryptoBackendName() { return "mbedtls-psa"; }

} // namespace vault::internal

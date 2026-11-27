/* Test the actual SDK master-secret derivation routine with an injected
 * transcript-hash failure. Include the selected production source so its
 * private helper can be exercised without modifying SDK API/visibility.
 * This fixture contributes the same SSL implementation to the test image;
 * the archive's duplicate SSL object is consequently not extracted by ld.
 */
#include ESPOS_TEST_SDK_SSL_SOURCE

#include <string.h>

static int espos_injected_hash_result;
static unsigned espos_hash_calls;
static int espos_hash_failure(const mbedtls_ssl_context *context,
                             unsigned char *output, size_t *length)
{
    (void) context;
    memset(output, 0x37, 32);
    *length = 32;
    ++espos_hash_calls;
    return espos_injected_hash_result;
}

int espos_dtls_ems_fault_check(void)
{
#if defined(MBEDTLS_SSL_EXTENDED_MASTER_SECRET)
    static mbedtls_ssl_handshake_params handshake;
    static mbedtls_ssl_context context;
    static mbedtls_ssl_config config;
    const int errors[] = { MBEDTLS_ERR_SSL_ALLOC_FAILED, MBEDTLS_ERR_SSL_INTERNAL_ERROR, -0x2F00 };
    unsigned char master[48];
    unsigned index;
    memset(&handshake, 0, sizeof(handshake));
    memset(&context, 0, sizeof(context));
    memset(&config, 0, sizeof(config));
    context.conf = &config;
    handshake.extended_ms = MBEDTLS_SSL_EXTENDED_MS_ENABLED;
    handshake.calc_verify = espos_hash_failure;
    handshake.ciphersuite_info = mbedtls_ssl_ciphersuite_from_id(MBEDTLS_TLS_PSK_WITH_AES_128_CCM_8);
    for (index = 0; index < sizeof(errors) / sizeof(errors[0]); ++index) {
        unsigned byte;
        int result;
        memset(master, 0xAA, sizeof(master));
        espos_hash_calls = 0;
        espos_injected_hash_result = errors[index];
        result = ssl_compute_master(&handshake, master, &context);
        if (result != errors[index] || espos_hash_calls != 1) return 0;
        for (byte = 0; byte < sizeof(master); ++byte) if (master[byte] != 0xAA) return 0;
    }
    return 3;
#else
    return 0;
#endif
}

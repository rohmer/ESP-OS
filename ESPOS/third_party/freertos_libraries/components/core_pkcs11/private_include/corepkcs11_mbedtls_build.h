#ifndef ESPOS_COREPKCS11_MBEDTLS_BUILD_H
#define ESPOS_COREPKCS11_MBEDTLS_BUILD_H

/* Deliberately override any SDK Mbed TLS configuration on this target only. */
#ifdef MBEDTLS_CONFIG_FILE
#undef MBEDTLS_CONFIG_FILE
#endif
#ifdef MBEDTLS_USER_CONFIG_FILE
#undef MBEDTLS_USER_CONFIG_FILE
#endif
#define MBEDTLS_CONFIG_FILE "corepkcs11_mbedtls_config.h"
#endif

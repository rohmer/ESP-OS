# Offline native Mbed TLS provider. The complete official release is retained
# unchanged under vendor; build only this bounded DTLS 1.2 PSK/CCM profile.
set(lwm2m_mbed_sources
    aes.c ccm.c cipher.c cipher_wrap.c constant_time.c md.c
    platform_util.c sha256.c ssl_ciphersuites.c ssl_client.c ssl_cookie.c
    ssl_msg.c ssl_tls.c ssl_tls12_client.c ssl_tls12_server.c)
list(TRANSFORM lwm2m_mbed_sources PREPEND "${CMAKE_CURRENT_LIST_DIR}/../vendor/mbedtls/library/")
add_library(lwm2m_mbedtls STATIC ${lwm2m_mbed_sources})
target_include_directories(lwm2m_mbedtls PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}/../vendor/mbedtls/include"
    "${CMAKE_CURRENT_LIST_DIR}")
target_include_directories(lwm2m_mbedtls PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../vendor/mbedtls/library")
target_compile_definitions(lwm2m_mbedtls PUBLIC MBEDTLS_CONFIG_FILE="DtlsMbedConfig.h")
set_target_properties(lwm2m_mbedtls PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)

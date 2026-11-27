set(pkcs_root "${CMAKE_CURRENT_LIST_DIR}/upstream")
set(crypto_root "${CMAKE_CURRENT_LIST_DIR}/private_crypto/mbedtls")
include("${pkcs_root}/pkcsFilePaths.cmake")

# corePKCS11's upstream software provider uses the Mbed TLS 3 API. Keep its
# compatibility crypto private; ESP-IDF 6.1 continues using its own Mbed TLS 4.
set(crypto_sources
    aes asn1parse asn1write base64 bignum bignum_core bignum_mod bignum_mod_raw
    block_cipher cipher cipher_wrap cmac constant_time ctr_drbg ecdsa ecp
    ecp_curves entropy entropy_poll error md oid pem pk pk_ecc pk_wrap pkparse
    pkwrite platform platform_util rsa rsa_alt_helpers sha256 sha512 threading
    x509 x509_crt)
set(crypto_files)
foreach(source IN LISTS crypto_sources)
    list(APPEND crypto_files "${crypto_root}/library/${source}.c")
endforeach()

idf_component_register(SRCS ${PKCS_SOURCES} ${crypto_files}
    "${pkcs_root}/source/dependency/3rdparty/mbedtls_utils/mbedtls_utils.c"
    "${pkcs_root}/source/portable/os/core_pkcs11_pal_utils.c"
    "port/esp_crypto_platform.c" "port/core_pkcs11_pal_nvs.c"
    INCLUDE_DIRS "include" ${PKCS_INCLUDE_PUBLIC_DIRS}
    PRIV_INCLUDE_DIRS "private_include" "${crypto_root}/include" "${crypto_root}/library"
        "${pkcs_root}/source/portable/os"
        "${pkcs_root}/source/dependency/3rdparty/mbedtls_utils"
    REQUIRES freertos
    PRIV_REQUIRES nvs_flash esp_hw_support)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ESPOS_USE_CORE_PKCS11=1)

# SDK headers/configuration must not reach the private provider. This is private
# to this target, including in Wi-Fi/TLS applications that also use SDK crypto.
target_include_directories(${COMPONENT_LIB} BEFORE PRIVATE "${crypto_root}/include")
target_compile_options(${COMPONENT_LIB} PRIVATE
    "-include${CMAKE_CURRENT_LIST_DIR}/private_include/corepkcs11_mbedtls_build.h"
    -fno-lto)

# Rename definitions and references together after creating the archive. Only
# crypto symbols are private: C_GetFunctionList and the PKCS#11/PAL API retain
# their standard names. No macro or compatibility header escapes this target.
idf_build_get_property(pkcs_python PYTHON)
add_custom_command(TARGET ${COMPONENT_LIB} POST_BUILD
    COMMAND "${pkcs_python}" "${CMAKE_CURRENT_LIST_DIR}/namespace_crypto.py"
        --nm "${CMAKE_NM}" --objcopy "${CMAKE_OBJCOPY}"
        --archive "$<TARGET_FILE:${COMPONENT_LIB}>"
    VERBATIM)

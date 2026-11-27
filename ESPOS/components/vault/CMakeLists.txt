cmake_minimum_required(VERSION 3.22)

set(vault_core_sources
    "${CMAKE_CURRENT_LIST_DIR}/src/Vault.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/src/VaultCompareOperation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/src/internal/VaultBase64Url.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/src/internal/VaultCrypto.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/src/internal/VaultFormat.cpp")

if(COMMAND idf_component_register)
    idf_component_register(
        SRCS ${vault_core_sources} "src/internal/VaultCryptoMbedTls.cpp"
        INCLUDE_DIRS "include"
        PRIV_INCLUDE_DIRS "src" "src/internal"
        REQUIRES grasp
        PRIV_REQUIRES mbedtls)
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
else()
    if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        project(Vault VERSION 0.1.0 LANGUAGES CXX)
    endif()
    if(NOT TARGET grasp::grasp)
        add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../grasp" "${CMAKE_CURRENT_BINARY_DIR}/grasp")
    endif()
    if(WIN32)
        set(vault_crypto_source "src/internal/VaultCryptoWindows.cpp")
    else()
        find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
        set(vault_crypto_source "src/internal/VaultCryptoOpenSsl.cpp")
    endif()
    add_library(vault STATIC ${vault_core_sources} ${vault_crypto_source})
    add_library(vault::vault ALIAS vault)
    set_property(TARGET vault PROPERTY VAULT_CORE_SOURCES "${vault_core_sources}")
    target_include_directories(vault PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include"
        PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src" "${CMAKE_CURRENT_LIST_DIR}/src/internal")
    target_compile_features(vault PUBLIC cxx_std_20)
    target_link_libraries(vault PUBLIC grasp::grasp)
    find_package(Threads REQUIRED)
    target_link_libraries(vault PRIVATE Threads::Threads)
    if(WIN32)
        target_link_libraries(vault PRIVATE bcrypt)
    else()
        target_link_libraries(vault PRIVATE OpenSSL::Crypto)
    endif()
endif()

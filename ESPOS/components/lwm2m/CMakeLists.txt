cmake_minimum_required(VERSION 3.22)

if(NOT COMMAND idf_component_register)
    if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        project(Lwm2m VERSION 0.1.0 LANGUAGES C CXX)
    else()
        enable_language(C)
    endif()
endif()

# Explicit offline profile. Do not run the vendor superbuild, fetch its DTLS
# submodule, or mutate its original source/configuration.
set(lwm2m_vendor_sources
    vendor/wakaama/core/bootstrap.c
    vendor/wakaama/core/discover.c
    vendor/wakaama/core/liblwm2m.c
    vendor/wakaama/core/list.c
    vendor/wakaama/core/logging.c
    vendor/wakaama/core/management.c
    vendor/wakaama/core/objects.c
    vendor/wakaama/core/observe.c
    vendor/wakaama/core/packet.c
    vendor/wakaama/core/registration.c
    vendor/wakaama/core/reporting.c
    vendor/wakaama/core/uri.c
    vendor/wakaama/core/utils.c
    vendor/wakaama/data/data.c
    vendor/wakaama/data/tlv.c
    vendor/wakaama/coap/block.c
    vendor/wakaama/coap/transaction.c
    vendor/wakaama/coap/er-coap-13/er-coap-13.c)
set(lwm2m_profile_defines LWM2M_CLIENT_MODE LWM2M_VERSION_1_0 LWM2M_SUPPORT_TLV
    LWM2M_COAP_DEFAULT_BLOCK_SIZE=512 LWM2M_COAP_MAX_MESSAGE_SIZE=2048
    LWM2M_COAP_DEFAULT_MAX_RETRANSMIT=4 LWM2M_COAP_SEPARATE_TIMEOUT=15
    LWM2M_LOG_LEVEL=LWM2M_LOG_DISABLED)
if(CMAKE_C_BYTE_ORDER STREQUAL "BIG_ENDIAN")
    list(APPEND lwm2m_profile_defines LWM2M_BIG_ENDIAN)
else()
    list(APPEND lwm2m_profile_defines LWM2M_LITTLE_ENDIAN)
endif()
if(COMMAND idf_component_register)
    # The SDK's early requirements scan returns before invoking source patches
    # and target/source properties, which are not script-mode operations.
    idf_component_register(SRCS ${lwm2m_vendor_sources} src/Client.cpp src/UdpTransport.cpp src/WakaamaHooks.cpp
        src/DtlsTransport.cpp src/ProvisioningStore.cpp src/NvsProvisioningStore.cpp INCLUDE_DIRS include
        PRIV_INCLUDE_DIRS src vendor/wakaama/include vendor/wakaama/core vendor/wakaama/coap
        REQUIRES grasp PRIV_REQUIRES lwip esp_timer esp_hw_support mbedtls nvs_flash)
    include("${CMAKE_CURRENT_LIST_DIR}/src/DtlsIdfHardening.cmake")
    include("${CMAKE_CURRENT_LIST_DIR}/src/WakaamaHardening.cmake")
    if(MSVC)
        include("${CMAKE_CURRENT_LIST_DIR}/src/WakaamaMsvc.cmake")
    endif()
    set_property(TARGET ${COMPONENT_LIB} PROPERTY SOURCES "")
    target_sources(${COMPONENT_LIB} PRIVATE ${lwm2m_vendor_sources} src/Client.cpp src/UdpTransport.cpp src/WakaamaHooks.cpp
        src/DtlsTransport.cpp src/ProvisioningStore.cpp src/NvsProvisioningStore.cpp)
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ${lwm2m_profile_defines})
    set_target_properties(${COMPONENT_LIB} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
else()
    include("${CMAKE_CURRENT_LIST_DIR}/src/WakaamaHardening.cmake")
    if(MSVC)
        include("${CMAKE_CURRENT_LIST_DIR}/src/WakaamaMsvc.cmake")
    endif()
    if(NOT TARGET grasp::grasp)
        add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../grasp" "${CMAKE_CURRENT_BINARY_DIR}/grasp")
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/src/DtlsNative.cmake")
    add_library(lwm2m STATIC ${lwm2m_vendor_sources} src/Client.cpp src/UdpTransport.cpp src/WakaamaHooks.cpp
        src/DtlsTransport.cpp src/ProvisioningStore.cpp src/FileProvisioningStore.cpp)
    add_library(lwm2m::lwm2m ALIAS lwm2m)
    target_include_directories(lwm2m PUBLIC include
        PRIVATE src vendor/wakaama/include vendor/wakaama/core vendor/wakaama/coap)
    target_compile_features(lwm2m PUBLIC cxx_std_20)
    target_compile_definitions(lwm2m PRIVATE ${lwm2m_profile_defines})
    set_target_properties(lwm2m PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
    target_link_libraries(lwm2m PUBLIC grasp::grasp PRIVATE lwm2m_mbedtls)
    if(WIN32)
        target_link_libraries(lwm2m PRIVATE ws2_32 bcrypt)
    endif()
endif()

# Keep source properties after idf_component_register: the SDK's preliminary
# requirement scan returns from that call before non-scriptable commands.
# Isolate the provider's CoAP PRNG from application libc rand/srand state. A
# forced header includes CRT declarations first, retaining Windows dllimports.
if(MSVC)
    set_source_files_properties(${lwm2m_vendor_sources} PROPERTIES
        COMPILE_OPTIONS "/FI${CMAKE_CURRENT_LIST_DIR}/src/WakaamaRandom.h")
else()
    set_source_files_properties(${lwm2m_vendor_sources} PROPERTIES
        COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/src/WakaamaRandom.h")
endif()

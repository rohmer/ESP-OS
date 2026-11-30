cmake_minimum_required(VERSION 3.24)
project(ESPOSCrowPanelRgb565 LANGUAGES C CXX)
enable_testing()
get_filename_component(espos "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(lgfx "${espos}/components/lovyangfx/upstream/src")
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    message(FATAL_ERROR "Use clang-cl on Windows: the unmodified LovyanGFX image-decoder headers use GNU packed attributes")
endif()
# The embedded subset omits optional CJK font blobs. MSVC-ABI global font
# constructors keep references that embedded section GC normally discards.
# Supply host-only placeholders; this suite never renders or reads those fonts.
set(optional_fonts "${CMAKE_CURRENT_BINARY_DIR}/OptionalFonts.cpp")
file(WRITE "${optional_fonts}" "// Generated host-only unused optional font data.\nextern \"C\" {\n")
foreach(font_header IN ITEMS IPA/lgfx_font_japan.h efont/lgfx_efont_cn.h
        efont/lgfx_efont_ja.h efont/lgfx_efont_kr.h efont/lgfx_efont_tw.h)
    file(READ "${lgfx}/lgfx/Fonts/${font_header}" declarations)
    string(REGEX MATCHALL "extern const uint8_t [A-Za-z0-9_]+\\[\\]" symbols "${declarations}")
    foreach(symbol IN LISTS symbols)
        string(REGEX REPLACE "extern const uint8_t ([A-Za-z0-9_]+)\\[\\]"
            "extern const unsigned char \\1[64] = {};\n" definition "${symbol}")
        file(APPEND "${optional_fonts}" "${definition}")
    endforeach()
endforeach()
file(APPEND "${optional_fonts}" "}\n")
add_library(lgfx_native STATIC HostCore.cpp "${lgfx}/lgfx/v1/LGFXBase.cpp"
    "${lgfx}/lgfx/v1/lgfx_fonts.cpp" "${optional_fonts}"
    "${lgfx}/lgfx/utility/lgfx_miniz.c" "${lgfx}/lgfx/utility/lgfx_pngle.c"
    "${lgfx}/lgfx/utility/lgfx_qoi.c" "${lgfx}/lgfx/utility/lgfx_qrcode.c"
    "${lgfx}/lgfx/utility/lgfx_tjpgd.c")
target_include_directories(lgfx_native PUBLIC "${CMAKE_CURRENT_LIST_DIR}/platform")
target_include_directories(lgfx_native SYSTEM PUBLIC "${lgfx}")
target_compile_definitions(lgfx_native PUBLIC LGFX_USE_V1=1 LGFX_SDL=1)
target_compile_features(lgfx_native PUBLIC cxx_std_20)
add_executable(crowpanel_rgb565_tests Main.cpp)
target_link_libraries(crowpanel_rgb565_tests PRIVATE lgfx_native)
if(MSVC)
    target_compile_options(lgfx_native PRIVATE /utf-8 /EHsc /Gy /Gw /wd4996)
    target_compile_options(crowpanel_rgb565_tests PRIVATE /W4 /WX /utf-8 /EHsc /UNDEBUG)
    target_link_options(crowpanel_rgb565_tests PRIVATE /OPT:REF)
else()
    target_compile_options(lgfx_native PRIVATE -ffunction-sections -fdata-sections)
    target_compile_options(crowpanel_rgb565_tests PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
    target_link_options(crowpanel_rgb565_tests PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME CrowPanelRgb565_ActualLovyanGFX COMMAND crowpanel_rgb565_tests)
set_tests_properties(CrowPanelRgb565_ActualLovyanGFX PROPERTIES TIMEOUT 30)

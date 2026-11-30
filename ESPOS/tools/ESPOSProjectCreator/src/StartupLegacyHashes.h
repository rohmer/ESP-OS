#pragma once
#include <cstdint>
#include <string_view>

namespace espos::creator::detail {
// Pristine pre-Aspect and first Aspect-managed ESP-OS boot sources.
// Known content fingerprints may be upgraded without ownership metadata. The
// caller can normalize CRLF to LF to recognize pristine mixed-ending exports.
inline bool legacyStartupSource(std::string_view relative, std::uint64_t hash) {
    struct Entry { std::string_view path; std::uint64_t lf, crlf; };
    static constexpr Entry entries[]{
        // Boot-screen/SNTP releases before on-device graphical Wi-Fi setup.
        {"main/Startup.cpp", 0x389cbf0e429fb441ull, 0xf1d11d358dd57ea3ull},
        {"main/StartupPlan.h", 0xd3481b8a97ce0e49ull, 0xa1af6f9cd7cb1524ull},
        {"main/StartupPlan.cpp", 0xcfdd8145b22780a7ull, 0x66fde59c933dcc2cull},
        {"main/WifiStartup.h", 0xb432f880f499c51full, 0x046a2222ef99bbc8ull},
        {"main/OOBE_AP.cpp", 0x9ac3ea7c03c03f52ull, 0xd18f8620d330c5bfull},
        {"Keyboard/CMakeLists.txt", 0x7312134200544032ull, 0x07e232baeb49e2bfull},
        {"Keyboard/include/espos_keyboard/detail/UiRuntime.h", 0x4cf8440102b74cecull, 0x75073e4257194baaull},
        // Earlier generated projects before selectable application libraries
        // and before prediction moved to the pinned shared dependency.
        {"main/CMakeLists.txt", 0x83a5118fb0ea3e4dull, 0x4e30a4c5112248ebull},
        {"main/CMakeLists.txt", 0x29c3bec65463adbbull, 0x1f921aec4e8a920full},
        {"components/ngram_trie/CMakeLists.txt", 0x3f7e07410f12ffc2ull, 0xdf70969083244219ull},
        // Stock graphical exports from the source-copy era, archived by the
        // November 24 Creator regeneration/QEMU verification project.
        {"Keyboard/CMakeLists.txt", 0xa5f9d342e19599e5ull, 0x1d6cd1c8a850bd85ull},
        {"Keyboard/CrowPanelDisplayEsp.cpp", 0xefa63eb974ec07a4ull, 0x6ba06a2ccc98c9bcull},
        {"Keyboard/QemuDisplayEsp.cpp", 0x1d5abfb18ae296acull, 0x63b61c53e6e0cb91ull},
        {"Keyboard/AdvancedKeyboard/CMakeLists.txt", 0x7ca44fd74742c874ull, 0x1fd8813598c8cb68ull},
        // Older exported serializer declarations before the common Grasp JSON
        // provider replaced their direct desktop-only vendor includes.
        {"components/GeneratedUI/runtime/LVSerial/Serialization/ObjectSerializer.h", 0x73b335b736edf9edull, 0xa4d7b8dfb2bef3b3ull},
        {"components/GeneratedUI/runtime/LVSerial/Serialization/LVCheckBox.h", 0x3dcf4f6697545b74ull, 0xbf1934f6989d5cd4ull},
        {"main/CMakeLists.txt", 0x94c1cc12a328ee99ull, 0x8f1e83c7f40f687cull},
        {"main/main.cpp", 0x062cf6c7592964bcull, 0xc6df0536b2c98c19ull},
        {"main/minimal.cpp", 0x5cb546d9df2d3de3ull, 0x420c7bd811536fd9ull},
        {"main/OOBE_AP.cpp", 0x74d2df8946e50220ull, 0x6ca85bf234200beaull},
        {"components/Configuration/ConfiguredDrivers.h", 0x4c632ceb54111bd0ull, 0x66e422c34da7fa17ull},
        {"components/Configuration/ConfiguredDrivers.cpp", 0x9c21cd667f8b8126ull, 0x4f9d48dfcb86f9fdull},
        {"components/Configuration/ConfigurationRuntime.h", 0x8aa4e1e74db58169ull, 0x98a9cef952a5f57dull},
        {"Keyboard/CMakeLists.txt", 0x84bb5b8fca0048b1ull, 0x42ac45e63f05d7c1ull},
        {"Keyboard/StartupEsp.cpp", 0x2dfd2738ba52fd30ull, 0x2084d3e86dfebd45ull},
        {"Keyboard/QemuStartupEsp.cpp", 0x6a0904abb87010cfull, 0xefacdfd7f72802a9ull},
        {"Keyboard/GeneratedUIStartup.cpp", 0x7cef75e103a1192aull, 0xd03c9beeac18c9abull},
        {"Keyboard/CrowPanelDisplayEsp.cpp", 0xaf7e8f904b8caaf3ull, 0xac43dd7fe604a175ull},
        {"Keyboard/include/espos_keyboard/Startup.h", 0x2fed6fbc924ff721ull, 0x6645f5b1e8a69c6dull},
        {"components/espos_trace/CMakeLists.txt", 0x4dece43d28334618ull, 0x03bf0e55315e569dull},
        {"components/espos_trace/include/espos/Trace.h", 0x7c29c16015811da5ull, 0x4986df6033c9d9e9ull},
        {"components/espos_trace/src/trace_capture.c", 0x373f7fc2ebedf390ull, 0x546069936fa2c99dull},
        {"tools/python/espos_config.py", 0x2142424fc77d7bddull, 0xe1ecf21dd6b7a768ull},
        {"components/cron_scheduler/CMakeLists.txt", 0x95bbaa158ae2b4e3ull, 0x7aca9caa78456d07ull},
        {"components/cron_scheduler/src/CronScheduler.cpp", 0xcda337e37b6dec1bull, 0xb5e464036fc3ebe7ull},
        {"components/ngram_trie/CMakeLists.txt", 0x6895851ff02c54dfull, 0xda5d0702debb995full},
        {"components/ngram_trie/benchmark.cpp", 0xd3c3b354ae31a959ull, 0x18c3d96069bd3d58ull},
        // First Aspect integration, before early LVGL boot-screen support.
        {"main/Startup.cpp", 0x18d069dd50a7c0bbull, 0x7687f8792f729a27ull},
        {"main/StartupPlan.h", 0x9c898b39a7f5b407ull, 0xc6864039e3f36729ull},
        {"main/StartupPlan.cpp", 0x0c8f8b34cce96165ull, 0x1321b19100732543ull},
        {"main/Startup.h", 0x13e5430a3976ab44ull, 0x97dd3829ea0836a9ull},
        {"main/CMakeLists.txt", 0x1c089a1eb7ae86a9ull, 0x8b13781217c75675ull},
        {"Keyboard/StartupEsp.cpp", 0x24ff5097e400d124ull, 0x9c91d769ea52d823ull},
        {"Keyboard/QemuStartupEsp.cpp", 0xbe6d7f79ced8ea89ull, 0x03426272e6faaaa0ull},
        {"Keyboard/GeneratedUIStartup.cpp", 0xfcd2d49f58a04efaull, 0xb7da6fb62c0d4cbdull},
        {"Keyboard/include/espos_keyboard/detail/StartupController.h", 0x4bc3b91886059d53ull, 0x5ed1cb2bb7b5631full},
        {"Keyboard/include/espos_keyboard/Startup.h", 0x430591e780708de0ull, 0x044a06e3f04c5552ull},
        {"Keyboard/include/espos_keyboard/DisplayPort.h", 0xfa569946bf80b680ull, 0x688fe655c21adec6ull},
        {"Keyboard/CrowPanelDisplayEsp.cpp", 0xfca7375f79c4919dull, 0x49968912aa4215a3ull},
        {"Keyboard/QemuDisplayEsp.cpp", 0xf4b604e2cd05456aull, 0xe125d5269ece8860ull},
        // Graphical boot screen before configurable branding.
        {"Keyboard/include/espos_keyboard/detail/BootScreen.h", 0x123c9a7b2d81212dull, 0xf06771d31b8d3d86ull},
        {"tools/python/espos_config.py", 0xda038f08c33fe061ull, 0xc9e85907bd234e1eull},
        {"CMakeLists.txt", 0x7d84db046efdaa65ull, 0x50afdf927f5dfbadull},
        // Configurable boot branding, before native SNTP startup support.
        {"CMakeLists.txt", 0xfa319be484218378ull, 0xeee5020e31a30ca9ull},
        {"main/CMakeLists.txt", 0x72098450e138060cull, 0x3661953fe6a29e5aull},
        {"tools/python/espos_config.py", 0xfd852abc3d631cd3ull, 0xf95cbc4a295ef072ull},
        {"main/Startup.cpp", 0x5c54fed5c13be7abull, 0xcec551f9cedad33full},
        {"main/StartupPlan.h", 0x7b9ab4d51ea02266ull, 0x1d01897d3155889full},
        {"main/StartupPlan.cpp", 0x9ce61b3c0b40b182ull, 0xb622987b243ca767ull},
        {"main/StartupProgress.h", 0xc202ef71f7ce102full, 0x9857e6282ff0c8a7ull},
        {"main/StartupProgress.cpp", 0x7cd71b96e7c1b1eaull, 0x0c41929760922e76bull},
        {"main/WifiStartup.h", 0x6119cc196e1ecd72ull, 0xb78017e802dd01b0ull},
        {"main/OOBE_AP.cpp", 0x7332328c533799f0ull, 0x53caedfc9f70d42full},
    };
    for (const auto& item : entries)
        if (relative == item.path && (hash == item.lf || hash == item.crlf)) return true;
    // Earlier trace exports predate per-file ownership and the FAT wrapper.
    return relative == "components/espos_trace/src/trace_capture.c" &&
        (hash == 0x05efa45a83ca3391ull || hash == 0xa0c177a18b5619b6ull);
}
} // namespace espos::creator::detail

#pragma once
#include <cstdint>
#include <string_view>

namespace espos::creator::detail {
// Exact pristine LwM2M v0.1 source, guide and example fingerprints, including LF/CRLF variants.
// These predate per-file ownership metadata. A modified source is never claimed.
inline bool legacyLwm2mSource(std::string_view relative, std::uint64_t hash) {
    struct Entry { std::string_view path; std::uint64_t hash; };
    static constexpr Entry entries[]{
        {"components/lwm2m/CMakeLists.txt", 0x6bcc1b0be6072151ull},
        {"components/lwm2m/CMakeLists.txt", 0xbbf235e3c05d5a98ull},
        {"components/lwm2m/LICENSE.md", 0x0e4f0f16dbc3e320ull},
        {"components/lwm2m/LICENSE.md", 0x5fc96a343e5b9fc1ull},
        {"components/lwm2m/README.md", 0x2d9496622480b2b3ull},
        {"components/lwm2m/README.md", 0xa305dc4e6f9630afull},
        {"components/lwm2m/UPSTREAM.json", 0x01a2a9d7209a9278ull},
        {"components/lwm2m/UPSTREAM.json", 0x70fb7f992b685fc3ull},
        {"components/lwm2m/include/Lwm2m.h", 0x439d0c1933ddfadbull},
        {"components/lwm2m/include/Lwm2m.h", 0x4573bd4a7c577264ull},
        {"components/lwm2m/include/lwm2m/Client.h", 0x2b3de69b3ae1ca26ull},
        {"components/lwm2m/include/lwm2m/Client.h", 0x828e688c5a08e856ull},
        {"components/lwm2m/include/lwm2m/Resource.h", 0x19687dd9aa5c09c2ull},
        {"components/lwm2m/include/lwm2m/Resource.h", 0xdba8f69141cd2bdbull},
        {"components/lwm2m/include/lwm2m/Transport.h", 0x897908c011cfe42aull},
        {"components/lwm2m/include/lwm2m/Transport.h", 0xf83de91ef0e283e8ull},
        {"components/lwm2m/include/lwm2m/Types.h", 0x72303353aef97f2eull},
        {"components/lwm2m/include/lwm2m/Types.h", 0xaef86e99cffa06afull},
        {"components/lwm2m/include/lwm2m/UdpTransport.h", 0x7d8f5247bc354067ull},
        {"components/lwm2m/include/lwm2m/UdpTransport.h", 0xbabf391ec3a79446ull},
        {"components/lwm2m/src/Client.cpp", 0x0e6ceccbe4d02e26ull},
        {"components/lwm2m/src/Client.cpp", 0x7b49781e1e009d8full},
        {"components/lwm2m/src/UdpTransport.cpp", 0x1ca16deb40878944ull},
        {"components/lwm2m/src/UdpTransport.cpp", 0xc2587acf54cc2180ull},
        {"components/lwm2m/src/WakaamaHardening.cmake", 0x21c48f78c6ca2724ull},
        {"components/lwm2m/src/WakaamaHardening.cmake", 0xf2e8221fccab0ba3ull},
        {"components/lwm2m/src/WakaamaHooks.cpp", 0xe70c7c8048aacf0aull},
        {"components/lwm2m/src/WakaamaHooks.cpp", 0xebafc5c9f591881aull},
        {"components/lwm2m/src/WakaamaHooks.h", 0x6a49b2388c8fa1b4ull},
        {"components/lwm2m/src/WakaamaHooks.h", 0x8c7aa78dc27d5f08ull},
        {"components/lwm2m/src/WakaamaMsvc.cmake", 0x63fc71ada4c1f1fdull},
        {"components/lwm2m/src/WakaamaMsvc.cmake", 0x9759ea35cab89d3bull},
        {"components/lwm2m/src/WakaamaRandom.h", 0x06302c0cff17164cull},
        {"components/lwm2m/src/WakaamaRandom.h", 0x9019771e1aa8f0ecull},
        {"components/lwm2m/src/WakaamaTlv.cmake", 0x04e1baca906c6a07ull},
        {"components/lwm2m/src/WakaamaTlv.cmake", 0x47d9ff3f6279d9f4ull},
        {"docs/lwm2m.md", 0x934df9358371a66eull},
        {"docs/lwm2m.md", 0xf706a17783344ad2ull},
        {"examples/lwm2m/common/CounterModel.h", 0xbf5427987278bda5ull},
        {"examples/lwm2m/common/CounterModel.h", 0xeb5c77865f3c3c11ull},
        {"examples/lwm2m/esp_idf/CMakeLists.txt", 0xb61cf61137ba608full},
        {"examples/lwm2m/esp_idf/CMakeLists.txt", 0xbdff4ddbbaaa04abull},
        {"examples/lwm2m/esp_idf/dependencies.lock", 0x323207b9022e43d0ull},
        {"examples/lwm2m/esp_idf/dependencies.lock", 0x6d9b2433b8b2e2c5ull},
        {"examples/lwm2m/esp_idf/main/CMakeLists.txt", 0x5e2d3f4b928eba5eull},
        {"examples/lwm2m/esp_idf/main/CMakeLists.txt", 0xf5edb5e73945a2f9ull},
        {"examples/lwm2m/esp_idf/main/Kconfig.projbuild", 0x2aa7588239e7b41full},
        {"examples/lwm2m/esp_idf/main/Kconfig.projbuild", 0xd84efb192583e490ull},
        {"examples/lwm2m/esp_idf/main/main.cpp", 0x039e9379049c5839ull},
        {"examples/lwm2m/esp_idf/main/main.cpp", 0x179c78b5b6de3908ull},
        {"examples/lwm2m/esp_idf/README.md", 0x4a67dee66f8e6b38ull},
        {"examples/lwm2m/esp_idf/README.md", 0xc4323d031ec4ff65ull},
        {"examples/lwm2m/esp_idf/sdkconfig.defaults", 0x9e169a4993fc12d8ull},
        {"examples/lwm2m/esp_idf/sdkconfig.defaults", 0xdc2fdc3733e4da6full},
        {"examples/lwm2m/native/CMakeLists.txt", 0x73028fd9abb6d96dull},
        {"examples/lwm2m/native/CMakeLists.txt", 0xbf7a7a9644fdd0b3ull},
        {"examples/lwm2m/native/main.cpp", 0x194fa02e572ea8eaull},
        {"examples/lwm2m/native/main.cpp", 0xf7f5efe62018c3edull},
        {"examples/lwm2m/README.md", 0x4a448e336a718670ull},
        {"examples/lwm2m/README.md", 0xbf5d86df55903487ull},
    };
    for (const auto& entry : entries) if (entry.path == relative && entry.hash == hash) return true;
    return false;
}
} // namespace espos::creator::detail

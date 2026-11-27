#pragma once
#include <cstdint>
#include <string_view>
namespace espos::creator::detail {
// Exact published client-only WebSocket source/docs/examples, LF/CRLF variants.
// Only pristine fingerprints can be adopted before per-file ownership existed.
inline bool legacyWebSocketSource(std::string_view path, std::uint64_t hash) {
    struct Entry { std::string_view path; std::uint64_t hash; };
    static constexpr Entry entries[]{
        {"components/websocket/CMakeLists.txt", 0x5fe9888e85d0b571ull},
        {"components/websocket/CMakeLists.txt", 0x41364ee6fc5fffabull},
        {"components/websocket/include/websocket/Client.h", 0xf51b222a0cb6c30dull},
        {"components/websocket/include/websocket/Client.h", 0x9e37c784bc714844ull},
        {"components/websocket/include/websocket/Codec.h", 0xdc8a37f3c4f4b166ull},
        {"components/websocket/include/websocket/Codec.h", 0xa211502da98db83dull},
        {"components/websocket/include/websocket/SocketTransport.h", 0xe15590fc40698717ull},
        {"components/websocket/include/websocket/SocketTransport.h", 0xabf1369e671ddf50ull},
        {"components/websocket/include/websocket/Transport.h", 0xb1041cf9b8ec3dc2ull},
        {"components/websocket/include/websocket/Transport.h", 0xf8801be3005c4541ull},
        {"components/websocket/include/websocket/Types.h", 0x1c8ab402cd75af52ull},
        {"components/websocket/include/websocket/Types.h", 0x55b11ff379d581fdull},
        {"components/websocket/include/WebSocket.h", 0x008b975bba3312dbull},
        {"components/websocket/include/WebSocket.h", 0x0b2f11033626340dull},
        {"components/websocket/LICENSE.md", 0x0d9bb52fb0d3fd30ull},
        {"components/websocket/LICENSE.md", 0x47e6af34e66a2975ull},
        {"components/websocket/README.md", 0x3b38b7d4c4255eedull},
        {"components/websocket/README.md", 0x0543c6529a8dd29dull},
        {"components/websocket/SPECIFICATION.json", 0x11dda753865109b0ull},
        {"components/websocket/SPECIFICATION.json", 0x104844bb7fb1467eull},
        {"components/websocket/src/Client.cpp", 0x4762924af69f1eabull},
        {"components/websocket/src/Client.cpp", 0xeaacd72b66744bdcull},
        {"components/websocket/src/Codec.cpp", 0x3cf40b93ef22eab9ull},
        {"components/websocket/src/Codec.cpp", 0x77f234e9c5b4e35full},
        {"components/websocket/src/EspTransport.cpp", 0xaadde13f39b264e1ull},
        {"components/websocket/src/EspTransport.cpp", 0xb3bceb8f670ce990ull},
        {"components/websocket/src/SocketTransport.cpp", 0x327463c6633f3ebbull},
        {"components/websocket/src/SocketTransport.cpp", 0x95cbc1f3b83371c0ull},
        {"components/websocket/src/TlsIdfHardening.cmake", 0xac6861a598699fb7ull},
        {"components/websocket/src/TlsIdfHardening.cmake", 0xa730edf67c8e9cf2ull},
        {"docs/websocket.md", 0x607808e5d8fe81d4ull},
        {"docs/websocket.md", 0xe76a3c94cd97b668ull},
        {"examples/websocket/esp_idf/CMakeLists.txt", 0xcd4e679345e01d57ull},
        {"examples/websocket/esp_idf/CMakeLists.txt", 0x8775c341ee238b93ull},
        {"examples/websocket/esp_idf/main/CMakeLists.txt", 0x07f37d39dc746ec3ull},
        {"examples/websocket/esp_idf/main/CMakeLists.txt", 0x1f58009065d30eeeull},
        {"examples/websocket/esp_idf/main/Kconfig.projbuild", 0x40f480da52debae6ull},
        {"examples/websocket/esp_idf/main/Kconfig.projbuild", 0xa8abf30063ca7da9ull},
        {"examples/websocket/esp_idf/main/main.cpp", 0x7e0609e438053e75ull},
        {"examples/websocket/esp_idf/main/main.cpp", 0x210d28a82f1b3090ull},
        {"examples/websocket/esp_idf/README.md", 0x836e09fddbbd58c8ull},
        {"examples/websocket/esp_idf/README.md", 0x5489480d42a1f723ull},
        {"examples/websocket/esp_idf/sdkconfig.defaults", 0x4c9e7510dddbe7a7ull},
        {"examples/websocket/esp_idf/sdkconfig.defaults", 0xe6e8604f7a024627ull},
        {"examples/websocket/native/CMakeLists.txt", 0x37757f5dca44f282ull},
        {"examples/websocket/native/CMakeLists.txt", 0xe56ea09f49c33486ull},
        {"examples/websocket/native/echo_server.py", 0x153d9679ff0deabeull},
        {"examples/websocket/native/echo_server.py", 0x9de06813dcf1f878ull},
        {"examples/websocket/native/main.cpp", 0x45f2da81ae1c1962ull},
        {"examples/websocket/native/main.cpp", 0xcd735312d66b539aull},
        {"examples/websocket/native/README.md", 0x3444d16d9e8c02a9ull},
        {"examples/websocket/native/README.md", 0x9c2e799f9b81cd7aull},
        {"examples/websocket/README.md", 0x62b81396a144389bull},
        {"examples/websocket/README.md", 0x05c7cf139024ff3cull},
    };
    for (const auto& entry : entries) if (entry.path == path && entry.hash == hash) return true;
    return false;
}
} // namespace espos::creator::detail

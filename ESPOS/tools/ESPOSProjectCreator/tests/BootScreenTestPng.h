#pragma once
#include <cstdint>
#include <string>

namespace boot_test {
inline void be32(std::string& bytes, std::uint32_t value) {
    for (int shift : {24, 16, 8, 0}) bytes += static_cast<char>(value >> shift);
}
inline void chunk(std::string& bytes, const char* name, const std::string& body) {
    be32(bytes, static_cast<std::uint32_t>(body.size()));
    std::string content(name, 4); content += body; bytes += content;
    std::uint32_t crc = 0xffffffffu;
    for (unsigned char c : content) {
        crc ^= c;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    be32(bytes, crc ^ 0xffffffffu);
}
// Real RGBA PNG with stored DEFLATE blocks: no image/zip test dependency.
inline std::string png(unsigned width = 2, unsigned height = 1, unsigned red = 255) {
    std::string raw;
    for (unsigned y = 0; y < height; ++y) {
        raw += '\0';
        for (unsigned x = 0; x < width; ++x) { raw += static_cast<char>(red); raw += '\0'; raw += '\0'; raw += '\xff'; }
    }
    std::string compressed("\x78\x01", 2);
    for (std::size_t offset = 0; offset < raw.size();) {
        const auto size = static_cast<unsigned>((raw.size() - offset) > 65535 ? 65535 : raw.size() - offset);
        compressed += offset + size == raw.size() ? '\1' : '\0';
        compressed += static_cast<char>(size); compressed += static_cast<char>(size >> 8);
        compressed += static_cast<char>(~size); compressed += static_cast<char>((~size) >> 8);
        compressed.append(raw, offset, size); offset += size;
    }
    std::uint32_t a = 1, b = 0;
    for (unsigned char c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    be32(compressed, (b << 16) | a);
    std::string header; be32(header, width); be32(header, height); header += std::string("\x08\x06\0\0\0", 5);
    std::string bytes("\x89PNG\r\n\x1a\n", 8);
    chunk(bytes, "IHDR", header); chunk(bytes, "IDAT", compressed); chunk(bytes, "IEND", {});
    return bytes;
}
}

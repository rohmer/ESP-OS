#pragma once
#include <lwm2m/Security.h>
#include <array>
#include <cstdio>
#include <cstring>

// Demonstration file parser, not a secret manager. Exact two-line format:
// identity_hex=<1..128 bytes as hex>
// key_hex=<16..64 bytes as hex>
// Credentials are never printed. Protect the input file with OS permissions.
struct ExampleCredentials {
    std::array<std::uint8_t, lwm2m::MaxPskIdentityBytes> identity{};
    std::array<std::uint8_t, lwm2m::MaxPskKeyBytes> key{};
    std::size_t identitySize{0}, keySize{0};
    ~ExampleCredentials() { clear(); }
    ExampleCredentials() = default;
    ExampleCredentials(const ExampleCredentials&) = delete;
    ExampleCredentials& operator=(const ExampleCredentials&) = delete;

    void clear() noexcept {
        volatile std::uint8_t* target = identity.data();
        for (std::size_t i = 0; i < identity.size(); ++i) target[i] = 0;
        target = key.data();
        for (std::size_t i = 0; i < key.size(); ++i) target[i] = 0;
        identitySize = keySize = 0;
    }
    bool load(const char* path) noexcept {
        clear();
        auto* file = std::fopen(path, "rb");
        if (!file) return false;
        std::array<char, 300> line{};
        bool good = std::fgets(line.data(), static_cast<int>(line.size()), file) != nullptr &&
            parse(line.data(), "identity_hex=", identity, identitySize);
        good = good && std::fgets(line.data(), static_cast<int>(line.size()), file) != nullptr &&
            parse(line.data(), "key_hex=", key, keySize);
        good = good && std::fgetc(file) == EOF && !std::ferror(file) &&
            identitySize > 0 && keySize >= lwm2m::MinPskKeyBytes;
        (void)std::fclose(file);
        volatile char* wipe = line.data();
        for (std::size_t i = 0; i < line.size(); ++i) wipe[i] = 0;
        if (!good) clear();
        return good;
    }
    [[nodiscard]] lwm2m::SecurityConfig security() const noexcept {
        return {lwm2m::SecurityMode::PreSharedKey, {identity.data(), identitySize}, {key.data(), keySize}};
    }
private:
    static int digit(char value) noexcept {
        if (value >= '0' && value <= '9') return value - '0';
        if (value >= 'a' && value <= 'f') return value - 'a' + 10;
        if (value >= 'A' && value <= 'F') return value - 'A' + 10;
        return -1;
    }
    template<std::size_t N> static bool parse(const char* line, const char* prefix,
        std::array<std::uint8_t, N>& output, std::size_t& size) noexcept {
        const auto prefixSize = std::strlen(prefix);
        if (std::strncmp(line, prefix, prefixSize) != 0) return false;
        const auto* first = line + prefixSize;
        auto count = std::strlen(first);
        while (count && (first[count - 1] == '\r' || first[count - 1] == '\n')) --count;
        if (!count || count % 2 || count / 2 > output.size()) return false;
        for (std::size_t i = 0; i < count / 2; ++i) {
            const int a = digit(first[2 * i]), b = digit(first[2 * i + 1]);
            if (a < 0 || b < 0) return false;
            output[i] = static_cast<std::uint8_t>(a * 16 + b);
        }
        size = count / 2;
        return true;
    }
};

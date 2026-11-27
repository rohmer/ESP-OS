#include "lwm2m/ProvisioningStore.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace lwm2m {
namespace {
constexpr std::size_t HeaderBytes = 32;
void cleanse(void* data, std::size_t length) noexcept {
    auto* pointer = static_cast<volatile std::uint8_t*>(data);
    while (length--) *pointer++ = 0;
}
std::uint16_t read16(const std::uint8_t* value) noexcept {
    return static_cast<std::uint16_t>(value[0] | static_cast<unsigned>(value[1]) << 8);
}
std::uint32_t read32(const std::uint8_t* value) noexcept {
    return static_cast<std::uint32_t>(value[0]) | static_cast<std::uint32_t>(value[1]) << 8 |
        static_cast<std::uint32_t>(value[2]) << 16 | static_cast<std::uint32_t>(value[3]) << 24;
}
void write16(std::uint8_t* value, std::uint16_t number) noexcept {
    value[0] = static_cast<std::uint8_t>(number); value[1] = static_cast<std::uint8_t>(number >> 8);
}
void write32(std::uint8_t* value, std::uint32_t number) noexcept {
    for (unsigned i = 0; i < 4; ++i) value[i] = static_cast<std::uint8_t>(number >> (8 * i));
}
std::uint32_t checksum(Bytes value) noexcept {
    std::uint32_t result = 0xffffffffu;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const auto byte = i >= 12 && i < 16 ? std::uint8_t{0} : value[i];
        result ^= byte;
        for (unsigned bit = 0; bit < 8; ++bit)
            result = (result >> 1) ^ (0xedb88320u & (0u - (result & 1u)));
    }
    return ~result;
}
Result invalid(const char* message) noexcept { return Result::failure(Status::InvalidArgument, message); }
bool hostCharacter(unsigned char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
        (value >= '0' && value <= '9') || value == '-' || value == '_' || value == '.';
}
bool validUri(std::string_view uri, SecurityMode mode) noexcept {
    const std::string_view scheme = mode == SecurityMode::PreSharedKey ? "coaps://" : "coap://";
    if (!uri.starts_with(scheme)) return false;
    auto authority = uri.substr(scheme.size());
    if (authority.empty() || authority.find_first_of("/?#@%\\") != std::string_view::npos) return false;
    std::string_view host, port;
    if (authority.front() == '[') {
        const auto close = authority.find(']');
        if (close == std::string_view::npos || close == 1) return false;
        host = authority.substr(1, close - 1);
        if (host.find(':') == std::string_view::npos) return false;
        for (unsigned char character : host)
            if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f') ||
                (character >= 'A' && character <= 'F') || character == ':' || character == '.')) return false;
        if (close + 1 != authority.size()) {
            if (authority[close + 1] != ':') return false;
            port = authority.substr(close + 2);
            if (port.empty()) return false;
        }
    } else {
        const auto colon = authority.find(':');
        host = authority.substr(0, colon);
        if (host.empty()) return false;
        for (unsigned char character : host) if (!hostCharacter(character)) return false;
        if (colon != std::string_view::npos) {
            port = authority.substr(colon + 1);
            if (port.empty()) return false;
        }
    }
    if (!port.empty()) {
        if (port.size() > 5) return false;
        unsigned number = 0;
        for (char character : port) {
            if (character < '0' || character > '9') return false;
            number = number * 10 + static_cast<unsigned>(character - '0');
        }
        if (!number || number > 65535) return false;
    }
    return true;
}
} // namespace

ProvisionedServer::~ProvisionedServer() noexcept { clear(); }
void ProvisionedServer::clear() noexcept {
    cleanse(serverUri.data(), serverUri.size());
    cleanse(identity.data(), identity.size());
    cleanse(key.data(), key.size());
    uriSize = identitySize = keySize = 0;
    mode = SecurityMode::PreSharedKey;
    securityInstanceId = 1; serverInstanceId = 0; shortServerId = 1; lifetimeSeconds = 300;
}
std::string_view ProvisionedServer::uri() const noexcept {
    return uriSize <= MaxServerUriBytes ? std::string_view(serverUri.data(), uriSize) : std::string_view{};
}
Bytes ProvisionedServer::identityBytes() const noexcept {
    return identitySize <= identity.size() ? Bytes{identity.data(), identitySize} : Bytes{};
}
Bytes ProvisionedServer::keyBytes() const noexcept {
    return keySize <= key.size() ? Bytes{key.data(), keySize} : Bytes{};
}
SecuritySessionConfig ProvisionedServer::security() const noexcept { return {mode, identityBytes(), keyBytes()}; }

Result validateProvisionedServer(const ProvisionedServer& server) noexcept {
    if (!server.uriSize || server.uriSize > MaxServerUriBytes || server.identitySize > server.identity.size() ||
        server.keySize > server.key.size()) return invalid("invalid provisioning field length");
    if (server.securityInstanceId == 65535 || server.serverInstanceId == 65535 || !server.shortServerId || server.shortServerId == 65535 ||
        server.lifetimeSeconds < 30 || server.lifetimeSeconds > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
        return invalid("invalid provisioning identifiers or lifetime");
    if (server.mode != SecurityMode::PreSharedKey && server.mode != SecurityMode::NoSec)
        return Result::failure(Status::Unsupported, "unsupported provisioning security mode");
    if (!validUri(server.uri(), server.mode)) return invalid("invalid provisioning server URI or security binding");
    if (server.mode == SecurityMode::PreSharedKey) {
        if (!server.identitySize || server.keySize < MinPskKeyBytes) return invalid("incomplete PSK credentials");
    } else if (server.identitySize || server.keySize) return invalid("NoSec cannot contain credentials");
    return Result::success();
}

Result encodeProvisioning(const ProvisionedServer& server, MutableBytes output, std::size_t& written) noexcept {
    written = 0;
    const auto result = validateProvisionedServer(server);
    if (!result) return result;
    const auto total = HeaderBytes + server.uriSize + server.identitySize + server.keySize;
    if (output.size() < total || !output.data()) return Result::failure(Status::MessageTooLarge, "provisioning output is too small");
    // Staging also permits output that aliases one of the input arrays.
    std::array<std::uint8_t, ProvisioningMaxBytes> staged{};
    std::memcpy(staged.data(), "LWPS", 4);
    write16(staged.data() + 4, 1); write16(staged.data() + 6, HeaderBytes);
    write32(staged.data() + 8, static_cast<std::uint32_t>(total));
    staged[16] = static_cast<std::uint8_t>(server.mode);
    write16(staged.data() + 18, server.securityInstanceId); write16(staged.data() + 20, server.serverInstanceId);
    write16(staged.data() + 22, server.shortServerId); write32(staged.data() + 24, server.lifetimeSeconds);
    write16(staged.data() + 28, server.uriSize); staged[30] = static_cast<std::uint8_t>(server.identitySize);
    staged[31] = static_cast<std::uint8_t>(server.keySize);
    auto offset = HeaderBytes;
    std::memcpy(staged.data() + offset, server.serverUri.data(), server.uriSize); offset += server.uriSize;
    if (server.identitySize) std::memcpy(staged.data() + offset, server.identity.data(), server.identitySize);
    offset += server.identitySize;
    if (server.keySize) std::memcpy(staged.data() + offset, server.key.data(), server.keySize);
    write32(staged.data() + 12, checksum(Bytes{staged.data(), total}));
    std::memcpy(output.data(), staged.data(), total);
    cleanse(staged.data(), staged.size());
    written = total;
    return Result::success();
}

Result decodeProvisioning(Bytes input, ProvisionedServer& server) noexcept {
    // Stage first so even an input span into server's existing arrays is safe.
    if (input.size() < HeaderBytes || input.size() > ProvisioningMaxBytes || !input.data()) {
        server.clear(); return Result::failure(Status::Malformed, "invalid provisioning blob size");
    }
    std::array<std::uint8_t, ProvisioningMaxBytes> staged{};
    std::memcpy(staged.data(), input.data(), input.size());
    const auto finish = [&](Result result) {
        cleanse(staged.data(), staged.size());
        if (!result) server.clear();
        return result;
    };
    if (std::memcmp(staged.data(), "LWPS", 4) || read16(staged.data() + 4) != 1 ||
        read16(staged.data() + 6) != HeaderBytes || read32(staged.data() + 8) != input.size() || staged[17] != 0 ||
        read32(staged.data() + 12) != checksum(Bytes{staged.data(), input.size()}))
        return finish(Result::failure(Status::Malformed, "invalid provisioning header or checksum"));
    ProvisionedServer decoded;
    decoded.mode = static_cast<SecurityMode>(staged[16]);
    decoded.securityInstanceId = read16(staged.data() + 18); decoded.serverInstanceId = read16(staged.data() + 20);
    decoded.shortServerId = read16(staged.data() + 22); decoded.lifetimeSeconds = read32(staged.data() + 24);
    decoded.uriSize = read16(staged.data() + 28); decoded.identitySize = staged[30]; decoded.keySize = staged[31];
    const auto total = HeaderBytes + decoded.uriSize + decoded.identitySize + decoded.keySize;
    if (total != input.size() || decoded.uriSize > MaxServerUriBytes || decoded.identitySize > decoded.identity.size() ||
        decoded.keySize > decoded.key.size()) return finish(Result::failure(Status::Malformed, "invalid provisioning field sizes"));
    auto offset = HeaderBytes;
    std::memcpy(decoded.serverUri.data(), staged.data() + offset, decoded.uriSize); offset += decoded.uriSize;
    if (decoded.identitySize) std::memcpy(decoded.identity.data(), staged.data() + offset, decoded.identitySize);
    offset += decoded.identitySize;
    if (decoded.keySize) std::memcpy(decoded.key.data(), staged.data() + offset, decoded.keySize);
    if (!validateProvisionedServer(decoded)) return finish(Result::failure(Status::Malformed, "invalid provisioning values"));
    server.clear(); server = decoded;
    return finish(Result::success());
}
} // namespace lwm2m

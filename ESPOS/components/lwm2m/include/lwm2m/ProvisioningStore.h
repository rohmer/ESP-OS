#pragma once
#include "Security.h"
#include <array>

namespace lwm2m {

inline constexpr std::size_t ProvisioningMaxBytes = 512;
inline constexpr std::size_t MaxServerUriBytes = 255;

// The owned result of provisioning one management server. URI is not required
// to be NUL terminated; use uri(). Callback contexts are not persisted. Copies
// own their secrets and each copy must remain protected until destruction.
struct ProvisionedServer {
    std::array<char, MaxServerUriBytes + 1> serverUri{};
    std::uint16_t uriSize{0};
    SecurityMode mode{SecurityMode::PreSharedKey};
    std::uint16_t securityInstanceId{1};
    std::uint16_t serverInstanceId{0};
    std::uint16_t shortServerId{1};
    std::uint32_t lifetimeSeconds{300};
    std::array<std::uint8_t, MaxPskIdentityBytes> identity{};
    std::uint16_t identitySize{0};
    std::array<std::uint8_t, MaxPskKeyBytes> key{};
    std::uint16_t keySize{0};

    ProvisionedServer() noexcept = default;
    ProvisionedServer(const ProvisionedServer&) noexcept = default;
    ProvisionedServer& operator=(const ProvisionedServer&) noexcept = default;
    ~ProvisionedServer() noexcept;
    void clear() noexcept;
    [[nodiscard]] std::string_view uri() const noexcept;
    [[nodiscard]] Bytes identityBytes() const noexcept;
    [[nodiscard]] Bytes keyBytes() const noexcept;
    [[nodiscard]] SecuritySessionConfig security() const noexcept;
};

// Validate all lengths, IDs, lifetime, URI authority and security-mode binding.
// PSK requires coaps:// plus a binary identity and 16..64 key bytes. NoSec
// requires coap:// and empty credentials. Bootstrap additionally forbids NoSec.
[[nodiscard]] Result validateProvisionedServer(const ProvisionedServer& server) noexcept;

// Versioned little-endian format: 32-byte header, bounded URI/identity/key, CRC32.
// CRC detects corruption; it is not authentication, encryption or rollback
// protection. encode validates before writing and leaves output untouched on
// failure. decode clears output on every failure and requires exact input size.
[[nodiscard]] Result encodeProvisioning(const ProvisionedServer& server,
    MutableBytes output, std::size_t& written) noexcept;
[[nodiscard]] Result decodeProvisioning(Bytes input, ProvisionedServer& server) noexcept;

// The application owns/serializes the store and its lifetime. No store method
// may call a client. Only empty storage returns NotReady. Closed stores return
// InvalidArgument; corrupt/unreachable storage is an error
// and must never be treated as an empty store or trigger an automatic fallback.
// A commit publishes either the previous complete record or the new complete
// record. Ordinary pre-publish failures retain the prior record. A provider
// failure after publication can have an indeterminate durable outcome: report
// failure, withhold Bootstrap Finish acknowledgement and require explicit
// recovery; callers must not silently downgrade security or use partial data.
class ProvisioningStore {
public:
    virtual ~ProvisioningStore() = default;
    [[nodiscard]] virtual Result load(ProvisionedServer& output) noexcept = 0;
    [[nodiscard]] virtual Result commit(const ProvisionedServer& server) noexcept = 0;
};

} // namespace lwm2m

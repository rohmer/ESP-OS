#pragma once
#include "Transport.h"
#include <Grasp.h>

namespace lwm2m {
struct DtlsOptions {
    // Each SSL write is one application datagram. DTLS records are never
    // exposed partially; payloads above the negotiated/MTU limit are rejected.
    std::size_t maxPlaintextBytes{2048};
    std::size_t maxDatagramBytes{4096};
    std::uint16_t mtu{2304};
    std::uint32_t retransmitMinMs{250};
    std::uint32_t retransmitMaxMs{2000};
    unsigned badMacLimit{32};
    grasp::Placement placement{grasp::Placement::PreferExternal};
};

// DTLS 1.2 PSK with TLS_PSK_WITH_AES_128_CCM_8. Owns its SSL context, plaintext
// scratch and credential copies. Borrows the raw datagram transport/socket.
// Native builds use pinned Mbed TLS 3.6 LTS; ESP-IDF uses its SDK provider.
// Calls require one serialized owner; no background task or plaintext fallback.
class DtlsTransport final : public DatagramTransport {
    struct Impl;
    Impl* impl_{nullptr};
    int lastTlsError_{0};
public:
    DtlsTransport() noexcept = default;
    ~DtlsTransport() noexcept override;
    DtlsTransport(const DtlsTransport&) = delete;
    DtlsTransport& operator=(const DtlsTransport&) = delete;
    [[nodiscard]] Result configure(DatagramTransport& raw, const DtlsOptions& options = {}) noexcept;
    // openSession is bounded by timeoutMs and authenticates before success.
    // An already authenticated exact peer/credential match can be reused.
    [[nodiscard]] Result openSession(const Endpoint& peer, const SecuritySessionConfig& security,
        std::uint32_t timeoutMs) noexcept override;
    [[nodiscard]] bool authenticatedFor(const Endpoint& peer, Bytes identity, Bytes key) const noexcept override;
    void closeSession() noexcept override;
    void reset() noexcept;
    [[nodiscard]] bool isSecure() const noexcept override { return true; }
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] int lastTlsError() const noexcept { return lastTlsError_; }
    [[nodiscard]] std::size_t maxPayloadBytes() const noexcept;
    Result resolvePeer(std::string_view host, std::uint16_t port, Endpoint& output) noexcept override;
    IoResult sendTo(Bytes input, const Endpoint& peer, std::uint32_t timeoutMs) noexcept override;
    IoResult receive(MutableBytes output, Endpoint& peer, std::uint32_t timeoutMs) noexcept override;
};
} // namespace lwm2m

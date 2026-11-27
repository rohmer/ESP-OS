#include "lwm2m/DtlsTransport.h"
#include "WakaamaHooks.h"
#include <grasp/Buffer.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <new>
#include <mbedtls/build_info.h>
// SDK 4.1.0's PSA header lacks its own C++ linkage guard; native 3.6.8 has it.
extern "C" {
#include <mbedtls/constant_time.h>
}
#include <mbedtls/ssl.h>
#include <mbedtls/platform_util.h>
#if MBEDTLS_VERSION_MAJOR >= 4
#include <psa/crypto.h>
#endif
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#elif !defined(ESP_PLATFORM)
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#endif

#if defined(MBEDTLS_SSL_PROTO_DTLS) && defined(MBEDTLS_KEY_EXCHANGE_PSK_ENABLED) && \
    (defined(MBEDTLS_CCM_C) || defined(PSA_WANT_ALG_CCM)) && defined(MBEDTLS_SSL_CLI_C) && defined(MBEDTLS_SSL_DTLS_ANTI_REPLAY)
#define ESPOS_DTLS_AVAILABLE 1
#else
#define ESPOS_DTLS_AVAILABLE 0
#endif

namespace lwm2m {
namespace {
constexpr std::uint32_t MaxTimeout = 60000;
Result invalid(const char* message) noexcept { return Result::failure(Status::InvalidArgument, message); }
[[maybe_unused]] Result unavailable() noexcept {
    return Result::failure(Status::Unsupported, "DTLS requires SDK DTLS 1.2, PSK, CCM and anti-replay support");
}
bool placementValid(grasp::Placement placement) noexcept {
    return placement == grasp::Placement::Default || placement == grasp::Placement::Internal ||
        placement == grasp::Placement::PreferExternal || placement == grasp::Placement::RequireExternal;
}
bool inputValid(Bytes value) noexcept { return value.empty() || value.data(); }
#if ESPOS_DTLS_AVAILABLE
bool equalSecret(Bytes left, Bytes right) noexcept {
    if (left.size() != right.size() || !inputValid(left) || !inputValid(right)) return false;
    return mbedtls_ct_memcmp(left.data(), right.data(), left.size()) == 0;
}
#if MBEDTLS_VERSION_MAJOR < 4
int randomBytes(void*, unsigned char* output, std::size_t size) noexcept {
#if defined(_WIN32)
    if (size > std::numeric_limits<ULONG>::max() ||
        BCryptGenRandom(nullptr, output, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
#else
    const int descriptor = ::open("/dev/urandom", O_RDONLY);
    if (descriptor < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    std::size_t offset = 0;
    while (offset < size) {
        const auto count = ::read(descriptor, output + offset, size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { (void)::close(descriptor); return MBEDTLS_ERR_SSL_INTERNAL_ERROR; }
        offset += static_cast<std::size_t>(count);
    }
    (void)::close(descriptor);
#endif
    return 0;
}
#endif
#endif
} // namespace

#if ESPOS_DTLS_AVAILABLE
struct DtlsTransport::Impl {
    DatagramTransport* raw{};
    DtlsOptions options{};
    Endpoint endpoint{};
    mbedtls_ssl_context ssl{};
    mbedtls_ssl_config config{};
#if MBEDTLS_VERSION_MAJOR >= 4
    mbedtls_svc_key_id_t pskHandle = MBEDTLS_SVC_KEY_ID_INIT;
    bool pskImported{};
#endif
    grasp::Buffer plaintext{};
    std::uint8_t identity[MaxPskIdentityBytes]{}, key[MaxPskKeyBytes]{};
    std::size_t identitySize{}, keySize{};
    std::uint64_t deadline{}, timerStart{};
    std::uint32_t timerIntermediate{}, timerFinal{};
    Status ioStatus{Status::Ok};
    bool authenticated{}, initialized{}, timerActive{}, activeOperation{};
    int tlsError{};

    std::uint32_t remaining() const noexcept {
        const auto now = detail::monotonicMs();
        return now >= deadline ? 0 : static_cast<std::uint32_t>(deadline - now);
    }
    void clear() noexcept {
        authenticated = false;
        if (initialized) { mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&config); initialized = false; }
#if MBEDTLS_VERSION_MAJOR >= 4
        // Opaque PSKs retain external PSA key-slot ownership. Release only after
        // the SSL configuration and any in-progress handshake are destroyed.
        if (pskImported) { (void)psa_destroy_key(pskHandle); pskImported = false; pskHandle = MBEDTLS_SVC_KEY_ID_INIT; }
#endif
        mbedtls_platform_zeroize(identity, sizeof(identity));
        mbedtls_platform_zeroize(key, sizeof(key));
        if (!plaintext.empty()) mbedtls_platform_zeroize(plaintext.data(), plaintext.size());
        identitySize = keySize = 0;
        endpoint = {}; timerActive = false;
    }
    ~Impl() { clear(); }
    static void setTimer(void* context, std::uint32_t intermediate, std::uint32_t final) noexcept {
        auto& self = *static_cast<Impl*>(context);
        self.timerStart = detail::monotonicMs();
        self.timerIntermediate = intermediate; self.timerFinal = final; self.timerActive = final != 0;
    }
    static int getTimer(void* context) noexcept {
        const auto& self = *static_cast<Impl*>(context);
        if (!self.timerActive) return -1;
        const auto elapsed = detail::monotonicMs() - self.timerStart;
        return elapsed >= self.timerFinal ? 2 : elapsed >= self.timerIntermediate ? 1 : 0;
    }
    static int send(void* context, const unsigned char* bytes, std::size_t size) noexcept {
        auto& self = *static_cast<Impl*>(context);
        if (size > self.options.maxDatagramBytes || size > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            self.ioStatus = Status::MessageTooLarge; return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        }
        const auto result = self.raw->sendTo({bytes, size}, self.endpoint, self.remaining());
        if (!result || result.count != size) {
            self.ioStatus = result ? Status::TransportError : result.status;
            return result.status == Status::Timeout ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        }
        return static_cast<int>(size);
    }
    static int receiveTimeout(void* context, unsigned char* output, std::size_t capacity, std::uint32_t requested) noexcept {
        auto& self = *static_cast<Impl*>(context);
        const auto until = detail::monotonicMs() + std::min(requested, self.remaining());
        // Ignore bounded unrelated/truncated datagrams; none enter the crypto
        // parser or alter its authenticated endpoint identity.
        for (unsigned ignored = 0; ignored < 32; ++ignored) {
            const auto now = detail::monotonicMs();
            const auto wait = now >= until ? 0 : static_cast<std::uint32_t>(until - now);
            Endpoint source;
            const auto result = self.raw->receive({output, std::min(capacity, self.options.maxDatagramBytes)}, source, wait);
            if (!result) {
                if (result.status == Status::Timeout) return requested ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_SSL_WANT_READ;
                if (result.status == Status::MessageTooLarge) continue;
                self.ioStatus = result.status;
                return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
            }
            if (result.count > std::min(capacity, self.options.maxDatagramBytes)) {
                self.ioStatus = Status::TransportError;
                return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
            }
            if (!(source == self.endpoint) || result.count == 0) continue;
            return static_cast<int>(result.count);
        }
        return MBEDTLS_ERR_SSL_WANT_READ;
    }
    static int receive(void* context, unsigned char* output, std::size_t capacity) noexcept {
        return receiveTimeout(context, output, capacity, 0);
    }
    Result failure(int error, bool handshake = false) noexcept {
        tlsError = error;
        if (ioStatus != Status::Ok) return Result::failure(ioStatus, "DTLS underlying datagram operation failed");
        if (error == MBEDTLS_ERR_SSL_TIMEOUT || error == MBEDTLS_ERR_SSL_WANT_READ || error == MBEDTLS_ERR_SSL_WANT_WRITE)
            return Result::failure(Status::Timeout, handshake ? "DTLS handshake deadline expired" : "DTLS operation deadline expired");
        if (error == MBEDTLS_ERR_SSL_ALLOC_FAILED) return Result::failure(Status::NoMemory, "DTLS provider allocation failed");
        if (error == MBEDTLS_ERR_SSL_FEATURE_UNAVAILABLE) return Result::failure(Status::Unsupported, "DTLS provider does not support the selected parameters");
        if (error == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || error == 0)
            return Result::failure(Status::SessionLost, "DTLS peer closed the session");
        return Result::failure(Status::AuthenticationFailed, handshake ? "DTLS authentication or handshake failed" : "DTLS authenticated record failed");
    }
};
#endif

DtlsTransport::~DtlsTransport() noexcept { reset(); }
Result DtlsTransport::configure(DatagramTransport& raw, const DtlsOptions& options) noexcept {
    if (impl_) return Result::failure(Status::Busy, "reset the existing DTLS transport before configuring");
    if (&raw == this || raw.isSecure()) return invalid("DTLS requires a plain datagram transport");
    if (options.maxPlaintextBytes < 128 || options.maxPlaintextBytes > 4096 ||
        options.maxDatagramBytes < 512 || options.maxDatagramBytes > 16384 ||
        options.mtu < 256 || options.mtu > options.maxDatagramBytes ||
        !options.retransmitMinMs || options.retransmitMinMs > options.retransmitMaxMs || options.retransmitMaxMs > MaxTimeout ||
        !options.badMacLimit || options.badMacLimit > 1024 || !placementValid(options.placement)) return invalid("invalid DTLS limits");
#if ESPOS_DTLS_AVAILABLE
    auto* storage = grasp::allocate(sizeof(Impl), grasp::Placement::Internal);
    if (!storage) return Result::failure(Status::NoMemory, "DTLS control allocation failed");
    auto* self = new (storage) Impl;
    self->raw = &raw; self->options = options;
    self->plaintext = grasp::Buffer(options.maxPlaintextBytes, options.placement);
    if (self->plaintext.empty()) {
        self->~Impl(); grasp::free(self);
        return Result::failure(Status::NoMemory, "DTLS plaintext allocation failed");
    }
    impl_ = self;
    return Result::success();
#else
    (void)raw;
    return unavailable();
#endif
}

Result DtlsTransport::openSession(const Endpoint& peer, const SecuritySessionConfig& security, std::uint32_t timeoutMs) noexcept {
    if (!peer.valid() || peer.multicast() || !timeoutMs || timeoutMs > MaxTimeout) return invalid("invalid DTLS peer or handshake deadline");
    if (security.mode != SecurityMode::PreSharedKey) return Result::failure(Status::Unsupported, "DTLS transport supports PSK mode only");
    if (!inputValid(security.identity) || !inputValid(security.key) || security.identity.empty() ||
        security.identity.size() > MaxPskIdentityBytes || security.key.size() < MinPskKeyBytes || security.key.size() > MaxPskKeyBytes)
        return invalid("invalid DTLS PSK identity or key length");
#if ESPOS_DTLS_AVAILABLE
    if (!impl_) return Result::failure(Status::NotReady, "configure DTLS transport before opening a session");
    auto& self = *impl_;
    if (self.activeOperation) return Result::failure(Status::Busy, "DTLS operation is in progress");
#if MBEDTLS_VERSION_MAJOR < 4
    if (security.key.size() > MBEDTLS_PSK_MAX_LEN) return Result::failure(Status::Unsupported, "PSK exceeds this TLS provider's key limit");
#endif
    if (authenticatedFor(peer, security.identity, security.key)) return Result::success();
    self.clear();
    lastTlsError_ = 0; self.tlsError = 0; self.ioStatus = Status::Ok;
    self.endpoint = peer;
    std::memcpy(self.identity, security.identity.data(), security.identity.size()); self.identitySize = security.identity.size();
    std::memcpy(self.key, security.key.data(), security.key.size()); self.keySize = security.key.size();
    mbedtls_ssl_init(&self.ssl); mbedtls_ssl_config_init(&self.config); self.initialized = true;
    int error = 0;
#if MBEDTLS_VERSION_MAJOR >= 4
    if (psa_crypto_init() != PSA_SUCCESS) error = MBEDTLS_ERR_SSL_INTERNAL_ERROR;
#endif
    if (!error) error = mbedtls_ssl_config_defaults(&self.config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (!error) {
        static const int suites[]{MBEDTLS_TLS_PSK_WITH_AES_128_CCM_8, 0};
        mbedtls_ssl_conf_min_tls_version(&self.config, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&self.config, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_ciphersuites(&self.config, suites);
        mbedtls_ssl_conf_dtls_anti_replay(&self.config, MBEDTLS_SSL_ANTI_REPLAY_ENABLED);
        mbedtls_ssl_conf_dtls_badmac_limit(&self.config, self.options.badMacLimit);
        mbedtls_ssl_conf_handshake_timeout(&self.config, self.options.retransmitMinMs, self.options.retransmitMaxMs);
#if MBEDTLS_VERSION_MAJOR < 4
        mbedtls_ssl_conf_rng(&self.config, randomBytes, nullptr);
#endif
#if defined(MBEDTLS_SSL_RENEGOTIATION)
        mbedtls_ssl_conf_renegotiation(&self.config, MBEDTLS_SSL_RENEGOTIATION_DISABLED);
#endif
#if MBEDTLS_VERSION_MAJOR >= 4
        // Mbed TLS 4 uses PSA for the TLS 1.2 PRF. Opaque key import supports
        // the full public 16..64-byte PSK range without changing SDK global
        // MBEDTLS_PSK_MAX_LEN or exposing the key to an application key store.
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_DERIVE);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_DERIVE);
        psa_set_key_algorithm(&attributes, PSA_ALG_TLS12_PSK_TO_MS(PSA_ALG_SHA_256));
        psa_set_key_bits(&attributes, self.keySize * 8);
        const auto status = psa_import_key(&attributes, self.key, self.keySize, &self.pskHandle);
        psa_reset_key_attributes(&attributes);
        if (status == PSA_SUCCESS) {
            self.pskImported = true;
            error = mbedtls_ssl_conf_psk_opaque(&self.config, self.pskHandle, self.identity, self.identitySize);
        } else if (status == PSA_ERROR_INSUFFICIENT_MEMORY) error = MBEDTLS_ERR_SSL_ALLOC_FAILED;
        else if (status == PSA_ERROR_NOT_SUPPORTED) error = MBEDTLS_ERR_SSL_FEATURE_UNAVAILABLE;
        else error = MBEDTLS_ERR_SSL_INTERNAL_ERROR;
#else
        error = mbedtls_ssl_conf_psk(&self.config, self.key, self.keySize, self.identity, self.identitySize);
#endif
    }
    if (!error) error = mbedtls_ssl_setup(&self.ssl, &self.config);
    if (!error) {
        mbedtls_ssl_set_timer_cb(&self.ssl, &self, Impl::setTimer, Impl::getTimer);
        mbedtls_ssl_set_bio(&self.ssl, &self, Impl::send, Impl::receive, Impl::receiveTimeout);
        mbedtls_ssl_set_mtu(&self.ssl, self.options.mtu);
        mbedtls_ssl_set_datagram_packing(&self.ssl, 0);
        self.deadline = detail::monotonicMs() + timeoutMs;
        self.activeOperation = true;
        do {
            error = mbedtls_ssl_handshake(&self.ssl);
            if (error != MBEDTLS_ERR_SSL_WANT_READ && error != MBEDTLS_ERR_SSL_WANT_WRITE) break;
        } while (self.remaining());
        self.activeOperation = false;
    }
    if (!error && self.ioStatus == Status::Ok) { self.authenticated = true; return Result::success(); }
    const auto result = self.failure(error, true);
    lastTlsError_ = error;
    self.clear();
    return result;
#else
    (void)security;
    return unavailable();
#endif
}

bool DtlsTransport::authenticatedFor(const Endpoint& peer, Bytes identity, Bytes key) const noexcept {
#if ESPOS_DTLS_AVAILABLE
    return impl_ && impl_->authenticated && impl_->endpoint == peer &&
        equalSecret(identity, {impl_->identity, impl_->identitySize}) && equalSecret(key, {impl_->key, impl_->keySize});
#else
    (void)peer; (void)identity; (void)key; return false;
#endif
}
bool DtlsTransport::connected() const noexcept {
#if ESPOS_DTLS_AVAILABLE
    return impl_ && impl_->authenticated;
#else
    return false;
#endif
}
std::size_t DtlsTransport::maxPayloadBytes() const noexcept {
#if ESPOS_DTLS_AVAILABLE
    if (!connected()) return 0;
    const auto limit = mbedtls_ssl_get_max_out_record_payload(&impl_->ssl);
    return limit < 0 ? 0 : std::min(static_cast<std::size_t>(limit), impl_->options.maxPlaintextBytes);
#else
    return 0;
#endif
}
void DtlsTransport::closeSession() noexcept {
#if ESPOS_DTLS_AVAILABLE
    if (impl_ && !impl_->activeOperation) impl_->clear();
#endif
}
void DtlsTransport::reset() noexcept {
#if ESPOS_DTLS_AVAILABLE
    if (impl_ && !impl_->activeOperation) { auto* self = impl_; impl_ = nullptr; self->~Impl(); grasp::free(self); }
#endif
}
Result DtlsTransport::resolvePeer(std::string_view host, std::uint16_t port, Endpoint& output) noexcept {
#if ESPOS_DTLS_AVAILABLE
    return impl_ ? impl_->raw->resolvePeer(host, port, output) : Result::failure(Status::NotReady, "configure DTLS before resolving a peer");
#else
    (void)host; (void)port; (void)output; return unavailable();
#endif
}
IoResult DtlsTransport::sendTo(Bytes input, const Endpoint& peer, std::uint32_t timeoutMs) noexcept {
    if (!inputValid(input) || input.empty() || timeoutMs > MaxTimeout) return {Status::InvalidArgument, 0};
#if ESPOS_DTLS_AVAILABLE
    if (!connected()) return {Status::NotReady, 0};
    auto& self = *impl_;
    if (self.activeOperation) return {Status::Busy, 0};
    if (!(peer == self.endpoint)) return {Status::InvalidArgument, 0};
    if (input.size() > maxPayloadBytes()) return {Status::MessageTooLarge, 0};
    self.ioStatus = Status::Ok; self.deadline = detail::monotonicMs() + timeoutMs; self.activeOperation = true;
    int result;
    do {
        result = mbedtls_ssl_write(&self.ssl, input.data(), input.size());
        if (result != MBEDTLS_ERR_SSL_WANT_READ && result != MBEDTLS_ERR_SSL_WANT_WRITE) break;
    } while (self.remaining());
    self.activeOperation = false;
    if (result == static_cast<int>(input.size()) && self.ioStatus == Status::Ok) return {Status::Ok, input.size()};
    const auto failure = self.failure(result);
    lastTlsError_ = result;
    self.clear(); // No pending SSL write can be reused with a different caller buffer.
    return {failure.status, 0};
#else
    (void)peer; return {Status::Unsupported, 0};
#endif
}
IoResult DtlsTransport::receive(MutableBytes output, Endpoint& peer, std::uint32_t timeoutMs) noexcept {
    if (output.empty() || !output.data() || timeoutMs > MaxTimeout) return {Status::InvalidArgument, 0};
#if ESPOS_DTLS_AVAILABLE
    if (!connected()) return {Status::NotReady, 0};
    auto& self = *impl_;
    if (self.activeOperation) return {Status::Busy, 0};
    self.ioStatus = Status::Ok; self.deadline = detail::monotonicMs() + timeoutMs; self.activeOperation = true;
    mbedtls_ssl_conf_read_timeout(&self.config, timeoutMs);
    int result;
    do {
        result = mbedtls_ssl_read(&self.ssl, self.plaintext.data<unsigned char>(), self.plaintext.size());
        if (result != MBEDTLS_ERR_SSL_WANT_READ && result != MBEDTLS_ERR_SSL_WANT_WRITE) break;
    } while (self.remaining());
    if (result > 0 && self.ioStatus == Status::Ok) {
        const auto size = static_cast<std::size_t>(result);
        bool tooLarge = size > output.size() || mbedtls_ssl_get_bytes_avail(&self.ssl) != 0;
        if (!tooLarge) std::memcpy(output.data(), self.plaintext.data(), size);
        while (mbedtls_ssl_get_bytes_avail(&self.ssl)) {
            const auto drained = mbedtls_ssl_read(&self.ssl, self.plaintext.data<unsigned char>(), self.plaintext.size());
            if (drained <= 0) { self.ioStatus = Status::TransportError; break; }
        }
        mbedtls_platform_zeroize(self.plaintext.data(), self.plaintext.size());
        self.activeOperation = false;
        if (self.ioStatus != Status::Ok) { self.clear(); return {Status::TransportError, 0}; }
        if (tooLarge) return {Status::MessageTooLarge, 0};
        peer = self.endpoint;
        return {Status::Ok, size};
    }
    self.activeOperation = false;
    const auto failure = self.failure(result);
    lastTlsError_ = result;
    if (failure.status != Status::Timeout) self.clear();
    return {failure.status, 0};
#else
    (void)peer; return {Status::Unsupported, 0};
#endif
}
} // namespace lwm2m

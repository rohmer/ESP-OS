#pragma once
#include <lwm2m/DtlsTransport.h>
#include <array>
#include <algorithm>
#include <cstring>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/build_info.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_cookie.h>
#include <psa/crypto.h>

// Test-only independent SDK Mbed TLS server. Datagram queues are fixed storage;
// no network interface or shared production DTLS codec is used by this peer.
class SecurityPeer final : public lwm2m::DatagramTransport {
    struct Queue {
        std::array<std::array<std::uint8_t, 4096>, 4> data{};
        std::array<std::size_t, 4> size{};
        unsigned head{}, count{};
        void clear() { head = count = 0; size.fill(0); }
        bool push(lwm2m::Bytes value) {
            if (value.size() > data[0].size() || count == data.size()) return false;
            const auto index = (head + count) % data.size();
            if (!value.empty()) std::memcpy(data[index].data(), value.data(), value.size());
            size[index] = value.size(); ++count; return true;
        }
        int pop(unsigned char* output, std::size_t capacity) {
            if (!count) return MBEDTLS_ERR_SSL_WANT_READ;
            const auto length = size[head];
            const bool fits = length <= capacity;
            if (fits && length) std::memcpy(output, data[head].data(), length);
            head = (head + 1) % data.size(); --count;
            return fits ? static_cast<int>(length) : MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL;
        }
    } toServer_, toClient_;
    mbedtls_ssl_context ssl_{};
    mbedtls_ssl_config config_{};
    mbedtls_ssl_cookie_ctx cookie_{};
    mbedtls_svc_key_id_t psk_{};
    bool started_{}, ready_{}, pumping_{};
    std::uint64_t timerStart_{};
    std::uint32_t intermediate_{}, final_{};
    std::array<std::uint8_t, 2048> plaintext_{}, reply_{};
    using Application = void (*)(lwm2m::Bytes, lwm2m::MutableBytes, std::size_t&, void*);
    Application application_{};
    void* context_{};

    static std::uint64_t milliseconds() { return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000; }
    static void setTimer(void* context, std::uint32_t intermediate, std::uint32_t final) {
        auto& self = *static_cast<SecurityPeer*>(context);
        self.timerStart_ = milliseconds(); self.intermediate_ = intermediate; self.final_ = final;
    }
    static int getTimer(void* context) {
        auto& self = *static_cast<SecurityPeer*>(context);
        if (!self.final_) return -1;
        const auto elapsed = milliseconds() - self.timerStart_;
        return elapsed >= self.final_ ? 2 : elapsed >= self.intermediate_ ? 1 : 0;
    }
    static int send(void* context, const unsigned char* data, std::size_t size) {
        return static_cast<SecurityPeer*>(context)->toClient_.push({data, size}) ? static_cast<int>(size) : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    static int receive(void* context, unsigned char* data, std::size_t size) {
        return static_cast<SecurityPeer*>(context)->toServer_.pop(data, size);
    }
    static int receiveTimeout(void* context, unsigned char* data, std::size_t size, std::uint32_t) {
        return receive(context, data, size);
    }
    void bind() {
        mbedtls_ssl_set_bio(&ssl_, this, send, receive, receiveTimeout);
        mbedtls_ssl_set_timer_cb(&ssl_, this, setTimer, getTimer);
        mbedtls_ssl_set_mtu(&ssl_, 2304);
        const unsigned char id[]{127, 0, 0, 2};
        error = mbedtls_ssl_set_client_transport_id(&ssl_, id, sizeof(id));
    }
    void pump() {
        if (!started_ || pumping_ || error) return;
        pumping_ = true;
        for (unsigned i = 0; i < 32; ++i) {
            int result;
            if (!ready_) {
                result = mbedtls_ssl_handshake(&ssl_);
                if (result == MBEDTLS_ERR_SSL_HELLO_VERIFY_REQUIRED) {
                    result = mbedtls_ssl_session_reset(&ssl_);
                    if (!result) bind();
                    if (result || error) { error = result ? result : error; break; }
                    continue;
                }
                if (!result) { ready_ = true; continue; }
            } else {
                result = mbedtls_ssl_read(&ssl_, plaintext_.data(), plaintext_.size());
                if (result > 0) {
                    ++applicationPackets;
                    std::size_t replySize = 0;
                    if (application_) application_({plaintext_.data(), static_cast<std::size_t>(result)}, reply_, replySize, context_);
                    if (replySize) {
                        result = mbedtls_ssl_write(&ssl_, reply_.data(), replySize);
                        if (result != static_cast<int>(replySize)) { error = result; break; }
                    }
                    continue;
                }
            }
            if (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE || result == MBEDTLS_ERR_SSL_TIMEOUT) break;
            error = result ? result : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
            break;
        }
        pumping_ = false;
    }
public:
    lwm2m::Endpoint endpoint{};
    unsigned ciphertextPackets{}, applicationPackets{};
    bool plaintextObserved{};
    int error{};
    SecurityPeer() { endpoint.address[0] = 127; endpoint.address[3] = 1; endpoint.port = 5684; }
    ~SecurityPeer() override { stop(); }
    int start(lwm2m::Bytes identity, lwm2m::Bytes key, Application application, void* context) {
        stop();
        error = 0; ready_ = pumping_ = false; ciphertextPackets = applicationPackets = 0; plaintextObserved = false;
        application_ = application; context_ = context; toServer_.clear(); toClient_.clear(); final_ = 0;
        mbedtls_ssl_init(&ssl_); mbedtls_ssl_config_init(&config_); mbedtls_ssl_cookie_init(&cookie_); started_ = true;
        if (psa_crypto_init() != PSA_SUCCESS) return error = MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        int result = mbedtls_ssl_config_defaults(&config_, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
        if (!result) result = mbedtls_ssl_cookie_setup(&cookie_);
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_DERIVE);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_DERIVE);
        psa_set_key_algorithm(&attributes, PSA_ALG_TLS12_PSK_TO_MS(PSA_ALG_SHA_256));
        psa_set_key_bits(&attributes, key.size() * 8);
        if (!result && psa_import_key(&attributes, key.data(), key.size(), &psk_) != PSA_SUCCESS) result = MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        psa_reset_key_attributes(&attributes);
        if (!result) result = mbedtls_ssl_conf_psk_opaque(&config_, psk_, identity.data(), identity.size());
        if (!result) {
            static const int suites[]{MBEDTLS_TLS_PSK_WITH_AES_128_CCM_8, 0};
            mbedtls_ssl_conf_ciphersuites(&config_, suites);
            mbedtls_ssl_conf_min_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_2);
            mbedtls_ssl_conf_max_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_2);
            mbedtls_ssl_conf_dtls_cookies(&config_, mbedtls_ssl_cookie_write, mbedtls_ssl_cookie_check, &cookie_);
            mbedtls_ssl_conf_handshake_timeout(&config_, 100, 500);
            result = mbedtls_ssl_setup(&ssl_, &config_);
        }
        if (!result) bind();
        if (result) error = result;
        return error;
    }
    void stop() {
        if (started_) { mbedtls_ssl_free(&ssl_); mbedtls_ssl_config_free(&config_); mbedtls_ssl_cookie_free(&cookie_); started_ = false; }
        if (!mbedtls_svc_key_id_is_null(psk_)) { (void)psa_destroy_key(psk_); psk_ = {}; }
        ready_ = false; toServer_.clear(); toClient_.clear();
    }
    int request(lwm2m::Bytes plaintext) { return mbedtls_ssl_write(&ssl_, plaintext.data(), plaintext.size()); }
    lwm2m::Result resolvePeer(std::string_view host, std::uint16_t port, lwm2m::Endpoint& output) noexcept override {
        if (host != "127.0.0.1" || port != endpoint.port) return lwm2m::Result::failure(lwm2m::Status::InvalidArgument, "fixture endpoint mismatch");
        output = endpoint; return lwm2m::Result::success();
    }
    lwm2m::IoResult sendTo(lwm2m::Bytes data, const lwm2m::Endpoint& destination, std::uint32_t) noexcept override {
        if (!(destination == endpoint)) return {lwm2m::Status::InvalidArgument, 0};
        if (data.empty() || data[0] < 20 || data[0] > 23) plaintextObserved = true;
        ++ciphertextPackets;
        if (!toServer_.push(data)) return {lwm2m::Status::MessageTooLarge, 0};
        pump(); return {lwm2m::Status::Ok, data.size()};
    }
    lwm2m::IoResult receive(lwm2m::MutableBytes output, lwm2m::Endpoint& source, std::uint32_t timeoutMs) noexcept override {
        const auto until = milliseconds() + timeoutMs;
        for (;;) {
            pump();
            const int result = toClient_.pop(output.data(), output.size());
            if (result >= 0) { source = endpoint; return {lwm2m::Status::Ok, static_cast<std::size_t>(result)}; }
            if (result != MBEDTLS_ERR_SSL_WANT_READ) return {lwm2m::Status::MessageTooLarge, 0};
            if (milliseconds() >= until) return {lwm2m::Status::Timeout, 0};
            vTaskDelay(1);
        }
    }
};

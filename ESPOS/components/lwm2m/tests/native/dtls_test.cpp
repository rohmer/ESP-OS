#include <lwm2m/DtlsTransport.h>
#include <lwm2m/UdpTransport.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_cookie.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

namespace {
unsigned checks = 0;
void check(bool result, unsigned line) {
    ++checks;
    if (!result) { std::fprintf(stderr, "DTLS_CHECK_FAILED line=%u checks=%u\n", line, checks); std::abort(); }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)
using namespace lwm2m;
using Clock = std::chrono::steady_clock;
std::uint64_t milliseconds() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}
const std::array<std::uint8_t, 4> identity{0x45, 0, 0x53, 0x50};
const std::array<std::uint8_t, 16> key{0x17,0x35,0x53,0x71,0x93,0xb5,0xd7,0xf9,1,3,5,7,9,11,13,15};
int randomBytes(void*, unsigned char* output, std::size_t count) {
    // Test-only server randomness; std::random_device uses the native OS source.
    static thread_local std::random_device random;
    for (std::size_t index = 0; index < count; ++index) output[index] = static_cast<unsigned char>(random());
    return 0;
}
Endpoint openLoopback(UdpTransport& socket, AddressFamily family = AddressFamily::IPv4) {
    UdpOptions options;
    options.family = family;
    options.bindHost = family == AddressFamily::IPv4 ? "127.0.0.1" : "::1";
    CHECK(socket.open(options));
    Endpoint result;
    CHECK(socket.localEndpoint(result));
    return result;
}

struct Trace final : DatagramTransport {
    UdpTransport& raw;
    std::vector<std::vector<std::uint8_t>> writes;
    explicit Trace(UdpTransport& raw) : raw(raw) {}
    IoResult sendTo(Bytes data, const Endpoint& peer, std::uint32_t timeout) noexcept override {
        writes.emplace_back(data.begin(), data.end());
        return raw.sendTo(data, peer, timeout);
    }
    IoResult receive(MutableBytes bytes, Endpoint& peer, std::uint32_t timeout) noexcept override { return raw.receive(bytes, peer, timeout); }
    Result resolvePeer(std::string_view host, std::uint16_t port, Endpoint& peer) noexcept override { return raw.resolve(host, port, peer); }
};

// Actual DTLS peer on UDP loopback. Cookie, encrypted record, anti-replay,
// truncation and failed-authentication paths use the real Mbed TLS provider.
struct Server {
    UdpTransport& raw;
    Endpoint client;
    mbedtls_ssl_context ssl{};
    mbedtls_ssl_config config{};
    mbedtls_ssl_cookie_ctx cookies{};
    std::uint64_t timerStart{}, deadline{};
    std::uint32_t intermediate{}, final{};
    std::vector<std::uint8_t> lastCipher;
    bool tamperFirst{true}, scripted{true};
    Bytes secret{key};
    std::atomic<int> error{0};
    std::atomic<bool> done{false};

    Server(UdpTransport& raw, Endpoint client, bool scripted = true, Bytes secret = key) : raw(raw), client(client), scripted(scripted), secret(secret) {
        mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&config); mbedtls_ssl_cookie_init(&cookies);
    }
    ~Server() { mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&config); mbedtls_ssl_cookie_free(&cookies); }
    static int send(void* context, const unsigned char* data, std::size_t size) {
        auto& self = *static_cast<Server*>(context);
        if (size && data[0] == 23) {
            self.lastCipher.assign(data, data + size);
            if (self.tamperFirst) {
                self.tamperFirst = false;
                auto corrupt = self.lastCipher;
                corrupt.back() ^= 1;
                const auto ignored = self.raw.sendTo(corrupt, self.client, 100);
                (void)ignored;
            }
        }
        const auto sent = self.raw.sendTo({data, size}, self.client, 100);
        return sent && sent.count == size ? static_cast<int>(size) : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    static int receive(void* context, unsigned char* data, std::size_t size) { return receiveTimeout(context, data, size, 0); }
    static int receiveTimeout(void* context, unsigned char* data, std::size_t size, std::uint32_t timeout) {
        auto& self = *static_cast<Server*>(context);
        const auto now = milliseconds();
        const auto remaining = now >= self.deadline ? 0u : static_cast<std::uint32_t>(self.deadline - now);
        Endpoint peer;
        const auto result = self.raw.receive({data, size}, peer, std::min(timeout, remaining));
        if (!result || !(peer == self.client)) return timeout ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_SSL_WANT_READ;
        return static_cast<int>(result.count);
    }
    static void setTimer(void* context, std::uint32_t intermediate, std::uint32_t final) {
        auto& self = *static_cast<Server*>(context);
        self.timerStart = milliseconds(); self.intermediate = intermediate; self.final = final;
    }
    static int getTimer(void* context) {
        auto& self = *static_cast<Server*>(context);
        if (!self.final) return -1;
        const auto elapsed = milliseconds() - self.timerStart;
        return elapsed >= self.final ? 2 : elapsed >= self.intermediate ? 1 : 0;
    }
    bool read(std::string_view expected) {
        std::array<unsigned char, 4096> data{};
        int result;
        do {
            result = mbedtls_ssl_read(&ssl, data.data(), data.size());
            if (result > 0) return text({data.data(), static_cast<std::size_t>(result)}) == expected;
        } while (milliseconds() < deadline && (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE || result == MBEDTLS_ERR_SSL_TIMEOUT));
        error = result; return false;
    }
    bool write(Bytes value) { const int result = mbedtls_ssl_write(&ssl, value.data(), value.size()); error = result < 0 ? result : 0; return result == static_cast<int>(value.size()); }
    void run() {
        deadline = milliseconds() + 6000;
        int result = mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
        if (!result) result = mbedtls_ssl_cookie_setup(&cookies, randomBytes, nullptr);
        if (!result) result = mbedtls_ssl_conf_psk(&config, secret.data(), secret.size(), identity.data(), identity.size());
        if (!result) {
            mbedtls_ssl_conf_rng(&config, randomBytes, nullptr);
            mbedtls_ssl_conf_dtls_cookies(&config, mbedtls_ssl_cookie_write, mbedtls_ssl_cookie_check, &cookies);
            mbedtls_ssl_conf_read_timeout(&config, 50);
            mbedtls_ssl_conf_handshake_timeout(&config, 100, 500);
            result = mbedtls_ssl_setup(&ssl, &config);
        }
        if (!result) {
            const unsigned char clientIdentity[]{127,0,0,1};
            do {
                mbedtls_ssl_set_bio(&ssl, this, send, receive, receiveTimeout);
                mbedtls_ssl_set_timer_cb(&ssl, this, setTimer, getTimer);
                mbedtls_ssl_set_mtu(&ssl, 4096);
                result = mbedtls_ssl_set_client_transport_id(&ssl, clientIdentity, sizeof(clientIdentity));
                if (result) break;
                do { result = mbedtls_ssl_handshake(&ssl); }
                while (milliseconds() < deadline && (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE));
                if (result == MBEDTLS_ERR_SSL_HELLO_VERIFY_REQUIRED) {
                    const int reset = mbedtls_ssl_session_reset(&ssl);
                    if (reset) { result = reset; break; }
                } else break;
            } while (milliseconds() < deadline);
        }
        if (!result && scripted) {
            if (!read("hello") || !write(bytes("world"))) { error = -1; done = true; return; }
            // Resend a valid record verbatim: the client must drop its replay.
            (void)raw.sendTo(lastCipher, client, 100);
            if (!read("big")) { error = -2; done = true; return; }
            const std::array<std::uint8_t, 600> big{};
            if (!write(big) || !write(bytes("after")) || !read("huge")) { error = -3; done = true; return; }
            const std::array<std::uint8_t, 3000> huge{};
            if (!write(huge) || !write(bytes("after2")) || !read("done") || !write(bytes("bye"))) { error = -4; done = true; return; }
        }
        error = result; done = true;
    }
};

void successfulSession(AddressFamily family) {
    UdpTransport clientSocket, serverSocket;
    const auto localClient = openLoopback(clientSocket, family);
    const auto serverEndpoint = openLoopback(serverSocket, family);
    Server server(serverSocket, localClient);
    Trace trace(clientSocket);
    DtlsTransport transport;
    CHECK(transport.configure(trace));
    std::thread worker([&] { server.run(); });
    const SecurityConfig security{SecurityMode::PreSharedKey, identity, key};
    const auto result = transport.openSession(serverEndpoint, security, 2500);
    if (!result) std::fprintf(stderr, "handshake status=%u tls=%d server=%d\n", static_cast<unsigned>(result.status), transport.lastTlsError(), server.error.load());
    CHECK(result); CHECK(transport.connected()); CHECK(transport.authenticatedFor(serverEndpoint, identity, key));
    auto wrongKey = key; wrongKey[1] ^= 1;
    CHECK(!transport.authenticatedFor(serverEndpoint, identity, wrongKey));
    auto wrongPeer = serverEndpoint; wrongPeer.port ^= 1;
    CHECK(!transport.authenticatedFor(wrongPeer, identity, key));
    const auto count = trace.writes.size();
    CHECK(transport.openSession(serverEndpoint, security, 100)); CHECK(trace.writes.size() == count);
    CHECK(transport.maxPayloadBytes() >= 2048);
    CHECK(transport.sendTo(bytes("hello"), serverEndpoint, 1000));
    std::array<std::uint8_t, 32> output{};
    Endpoint source;
    auto received = transport.receive(output, source, 1000);
    CHECK(received && text({output.data(), received.count}) == "world" && source == serverEndpoint);
    CHECK(transport.receive(output, source, 30).status == Status::Timeout); // replay only
    CHECK(transport.connected());
    CHECK(transport.sendTo(bytes("big"), serverEndpoint, 1000));
    output.fill(0xaa);
    CHECK(transport.receive(output, source, 1000).status == Status::MessageTooLarge);
    CHECK(std::all_of(output.begin(), output.end(), [](auto value) { return value == 0xaa; }));
    received = transport.receive(output, source, 1000);
    CHECK(received && text({output.data(), received.count}) == "after");
    CHECK(transport.sendTo(bytes("huge"), serverEndpoint, 1000));
    CHECK(transport.receive(output, source, 1000).status == Status::MessageTooLarge);
    received = transport.receive(output, source, 1000);
    CHECK(received && text({output.data(), received.count}) == "after2");
    std::array<std::uint8_t, 2049> tooLarge{};
    CHECK(transport.sendTo(tooLarge, serverEndpoint, 0).status == Status::MessageTooLarge);
    CHECK(transport.sendTo(bytes("bad"), wrongPeer, 10).status == Status::InvalidArgument);
    CHECK(transport.sendTo(bytes("done"), serverEndpoint, 1000));
    received = transport.receive(output, source, 1000);
    CHECK(received && text({output.data(), received.count}) == "bye");
    worker.join(); CHECK(server.done && server.error == 0);
    for (const auto& value : trace.writes) CHECK(!value.empty() && value[0] >= 20 && value[0] <= 23);
    transport.closeSession(); CHECK(!transport.connected()); CHECK(clientSocket.isOpen());
    CHECK(!transport.authenticatedFor(serverEndpoint, identity, key));
    CHECK(transport.sendTo(bytes("plaintext"), serverEndpoint, 1).status == Status::NotReady);
}

void rejectedSession(bool wrongIdentity) {
    UdpTransport clientSocket, serverSocket;
    const auto clientEndpoint = openLoopback(clientSocket);
    const auto serverEndpoint = openLoopback(serverSocket);
    Server server(serverSocket, clientEndpoint, false);
    Trace trace(clientSocket); DtlsTransport transport;
    CHECK(transport.configure(trace));
    auto badKey = key; badKey[0] ^= 1;
    auto badIdentity = identity; badIdentity[0] ^= 1;
    const SecurityConfig security{SecurityMode::PreSharedKey, wrongIdentity ? Bytes(badIdentity) : Bytes(identity), wrongIdentity ? Bytes(key) : Bytes(badKey)};
    std::thread worker([&] { server.run(); });
    const auto start = Clock::now();
    const auto result = transport.openSession(serverEndpoint, security, 1000);
    CHECK(!result && (result.status == Status::AuthenticationFailed || result.status == Status::Timeout));
    CHECK(Clock::now() - start < std::chrono::seconds(2));
    CHECK(!transport.connected()); CHECK(!transport.authenticatedFor(serverEndpoint, security.identity, security.key));
    CHECK(transport.sendTo(bytes("plaintext"), serverEndpoint, 10).status == Status::NotReady);
    for (const auto& value : trace.writes) CHECK(!value.empty() && value[0] != 23); // no application data before authentication
    worker.join(); CHECK(server.done);
}
void keyBoundary(std::size_t size) {
    std::array<std::uint8_t, 64> value{};
    for (std::size_t i = 0; i < value.size(); ++i) value[i] = static_cast<std::uint8_t>(i + 1);
    const auto secret = Bytes(value).first(size);
    UdpTransport clientSocket, serverSocket;
    const auto clientEndpoint = openLoopback(clientSocket);
    const auto serverEndpoint = openLoopback(serverSocket);
    Server server(serverSocket, clientEndpoint, false, secret);
    DtlsTransport transport;
    CHECK(transport.configure(clientSocket));
    std::thread worker([&] { server.run(); });
    CHECK(transport.openSession(serverEndpoint, {SecurityMode::PreSharedKey, identity, secret}, 2500));
    CHECK(transport.authenticatedFor(serverEndpoint, identity, secret));
    const auto retained = value;
    value.fill(0); // The transport owns its credential copy, not caller storage.
    CHECK(transport.authenticatedFor(serverEndpoint, identity, Bytes(retained).first(size)));
    transport.closeSession(); CHECK(clientSocket.isOpen());
    worker.join(); CHECK(server.done && server.error == 0);
}
void validation() {
    UdpTransport raw;
    const auto endpoint = openLoopback(raw);
    DtlsTransport transport;
    CHECK(transport.isSecure()); CHECK(!transport.connected()); CHECK(transport.maxPayloadBytes() == 0);
    CHECK(transport.openSession(endpoint, {SecurityMode::PreSharedKey, identity, key}, 100).status == Status::NotReady);
    auto options = DtlsOptions{}; options.mtu = 1;
    CHECK(transport.configure(raw, options).status == Status::InvalidArgument);
    CHECK(transport.configure(raw)); CHECK(transport.configure(raw).status == Status::Busy);
    CHECK(transport.openSession(endpoint, {}, 10).status == Status::Unsupported);
    CHECK(transport.openSession(endpoint, {SecurityMode::PreSharedKey, {}, key}, 10).status == Status::InvalidArgument);
    CHECK(transport.openSession(endpoint, {SecurityMode::PreSharedKey, identity, Bytes(key).first(15)}, 10).status == Status::InvalidArgument);
    CHECK(transport.openSession(endpoint, {SecurityMode::PreSharedKey, identity, key}, 0).status == Status::InvalidArgument);
    Endpoint resolved;
    CHECK(transport.resolvePeer("127.0.0.1", 5684, resolved)); CHECK(resolved.port == 5684);
    CHECK(raw.openSession(endpoint, {SecurityMode::PreSharedKey, identity, key}, 10).status == Status::Unsupported);
    CHECK(raw.openSession(endpoint, {SecurityMode::NoSec, {}, key}, 10).status == Status::InvalidArgument);
    CHECK(!raw.authenticatedFor(endpoint, identity, key));
    transport.reset(); CHECK(!transport.connected()); CHECK(raw.isOpen());
    for (unsigned cycle = 0; cycle < 128; ++cycle) { CHECK(transport.configure(raw)); transport.reset(); }
}
}
int main() {
    validation(); successfulSession(AddressFamily::IPv4); successfulSession(AddressFamily::IPv6);
    rejectedSession(false); rejectedSession(true); keyBoundary(32); keyBoundary(64);
    std::printf("LWM2M_DTLS_OK checks=%u ownership_cycles=128 actual_sessions=6 psk_lengths=16,32,64\n", checks);
}

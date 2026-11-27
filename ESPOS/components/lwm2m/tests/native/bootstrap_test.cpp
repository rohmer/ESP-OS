#include <Lwm2m.h>
#include <lwm2m/ProvisioningStore.h>
#include "WakaamaHooks.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <thread>
#include <vector>

namespace {
std::size_t checks = 0;
#define CHECK(value) do { ++checks; if (!(value)) { std::fprintf(stderr, "BOOTSTRAP failed line=%u: %s\n", __LINE__, #value); std::abort(); } } while (false)
using Buffer = std::vector<std::uint8_t>;
struct Option { unsigned number; Buffer bytes; };
struct Packet { unsigned type{}, code{}, mid{}; Buffer token, payload; std::string path; };
Buffer raw(std::string_view value) { return {value.begin(), value.end()}; }
Buffer encode(unsigned code, unsigned mid, std::string_view path, Buffer payload = {}, unsigned format = 11542,
    unsigned type = 0, Buffer token = {0x11}, std::vector<Option> extra = {}) {
    std::vector<Option> options;
    while (!path.empty()) {
        if (path.front() == '/') path.remove_prefix(1);
        if (path.empty()) break;
        auto slash = path.find('/');
        options.push_back({11, raw(path.substr(0, slash))});
        path = slash == std::string_view::npos ? std::string_view{} : path.substr(slash);
    }
    if (!payload.empty()) options.push_back({12, {static_cast<std::uint8_t>(format >> 8), static_cast<std::uint8_t>(format)}});
    options.insert(options.end(), extra.begin(), extra.end());
    std::stable_sort(options.begin(), options.end(), [](const Option& a, const Option& b) { return a.number < b.number; });
    Buffer result{static_cast<std::uint8_t>(0x40 | (type << 4) | token.size()), static_cast<std::uint8_t>(code),
        static_cast<std::uint8_t>(mid >> 8), static_cast<std::uint8_t>(mid)};
    result.insert(result.end(), token.begin(), token.end());
    unsigned previous = 0;
    for (const auto& option : options) {
        const auto delta = option.number - previous;
        const auto size = option.bytes.size();
        CHECK(delta < 269 && size < 269);
        result.push_back(static_cast<std::uint8_t>(((delta < 13 ? delta : 13) << 4) | (size < 13 ? size : 13)));
        if (delta >= 13) result.push_back(static_cast<std::uint8_t>(delta - 13));
        if (size >= 13) result.push_back(static_cast<std::uint8_t>(size - 13));
        result.insert(result.end(), option.bytes.begin(), option.bytes.end()); previous = option.number;
    }
    if (!payload.empty()) { result.push_back(255); result.insert(result.end(), payload.begin(), payload.end()); }
    return result;
}
Packet parse(lwm2m::Bytes input) {
    CHECK(input.size() >= 4);
    Packet output;
    output.type = (input[0] >> 4) & 3; output.code = input[1]; output.mid = (input[2] << 8) | input[3];
    const auto tokenSize = input[0] & 15;
    output.token.assign(input.begin() + 4, input.begin() + 4 + tokenSize);
    std::size_t offset = 4 + tokenSize, number = 0;
    auto extended = [&](std::size_t size) { return size == 13 ? 13u + input[offset++] : size; };
    while (offset < input.size()) {
        const auto head = input[offset++];
        if (head == 255) { output.payload.assign(input.begin() + offset, input.end()); break; }
        number += extended(head >> 4); const auto size = extended(head & 15);
        CHECK(size <= input.size() - offset);
        if (number == 11) { output.path += '/'; output.path.append(reinterpret_cast<const char*>(input.data() + offset), size); }
        offset += size;
    }
    return output;
}
Buffer tlv(unsigned id, Buffer value, unsigned kind = 3) {
    Buffer result;
    CHECK(id < 256 && value.size() < 256);
    result.push_back(static_cast<std::uint8_t>((kind << 6) | (value.size() < 8 ? value.size() : 8)));
    result.push_back(static_cast<std::uint8_t>(id));
    if (value.size() >= 8) result.push_back(static_cast<std::uint8_t>(value.size()));
    result.insert(result.end(), value.begin(), value.end());
    return result;
}
void append(Buffer& target, Buffer value) { target.insert(target.end(), value.begin(), value.end()); }
lwm2m::Endpoint endpoint(std::uint16_t port) {
    lwm2m::Endpoint value; value.port = port; value.address[0] = 127; value.address[3] = 1; return value;
}
constexpr std::uint16_t bootstrapPort = 5784, managementPort = 5684;
const Buffer bootIdentity{'b', 0, 's'}, managementIdentity{'m', 0, 'g'};
const Buffer bootKey(16, 0x11), managementKey(16, 0x22);

struct Store final : lwm2m::ProvisioningStore {
    lwm2m::ProvisionedServer record;
    bool present{}, failCommit{}, corrupt{};
    unsigned commits{}, loads{};
    lwm2m::Result load(lwm2m::ProvisionedServer& output) noexcept override {
        ++loads;
        if (corrupt) return lwm2m::Result::failure(lwm2m::Status::Malformed, "test corruption");
        if (!present) return lwm2m::Result::failure(lwm2m::Status::NotReady, "empty");
        output = record; return {};
    }
    lwm2m::Result commit(const lwm2m::ProvisionedServer& value) noexcept override {
        ++commits;
        if (failCommit) return lwm2m::Result::failure(lwm2m::Status::TransportError, "test storage failure");
        record = value; present = true; return {};
    }
};

// Authentication is a deliberate test double. Actual DTLS encryption, peer
// authentication and bad-PSK behavior have separate provider/interop tests.
struct Peer final : lwm2m::DatagramTransport {
    struct Datagram { Buffer data; lwm2m::Endpoint from; };
    std::deque<Datagram> incoming;
    std::vector<Packet> sent;
    std::vector<lwm2m::Endpoint> destinations;
    Buffer identity, key;
    lwm2m::Endpoint activePeer;
    bool active{}, failOpen{}, fakeAuthenticated{true}, resolverNotReady{}, sessionNotReady{};
    unsigned opens{}, closes{}, resolves{}, registrations{};
    bool isSecure() const noexcept override { return true; }
    lwm2m::Result openSession(const lwm2m::Endpoint& target, const lwm2m::SecuritySessionConfig& security, std::uint32_t) noexcept override {
        lwm2m::detail::AllocationBudget budget;
        lwm2m::detail::EngineScope scope(budget);
        CHECK(scope.acquired()); // Handshake is outside the global engine gate.
        ++opens;
        if (sessionNotReady) return lwm2m::Result::failure(lwm2m::Status::NotReady, "test unconfigured session");
        if (failOpen) return lwm2m::Result::failure(lwm2m::Status::AuthenticationFailed, "test authentication failure");
        CHECK(security.mode == lwm2m::SecurityMode::PreSharedKey);
        activePeer = target; active = true;
        identity.assign(security.identity.begin(), security.identity.end()); key.assign(security.key.begin(), security.key.end());
        return {};
    }
    bool authenticatedFor(const lwm2m::Endpoint& target, lwm2m::Bytes id, lwm2m::Bytes secret) const noexcept override {
        return fakeAuthenticated && active && target == activePeer && id.size() == identity.size() && secret.size() == key.size() &&
            std::equal(id.begin(), id.end(), identity.begin()) && std::equal(secret.begin(), secret.end(), key.begin());
    }
    void closeSession() noexcept override { ++closes; active = false; identity.clear(); key.clear(); }
    lwm2m::Result resolvePeer(std::string_view host, std::uint16_t port, lwm2m::Endpoint& output) noexcept override {
        lwm2m::detail::AllocationBudget budget;
        lwm2m::detail::EngineScope scope(budget);
        CHECK(scope.acquired());
        ++resolves;
        if (resolverNotReady) return lwm2m::Result::failure(lwm2m::Status::NotReady, "test unconfigured resolver");
        CHECK(host == "127.0.0.1"); output = endpoint(port); return {};
    }
    lwm2m::IoResult sendTo(lwm2m::Bytes input, const lwm2m::Endpoint& target, std::uint32_t) noexcept override {
        CHECK(active && target == activePeer);
        auto message = parse(input); sent.push_back(message); destinations.push_back(target);
        if (message.type == 0 && message.code == 2 && message.path == "/bs") {
            CHECK(target.port == bootstrapPort && key == bootKey && identity == bootIdentity);
            incoming.push_back({encode(68, message.mid, {}, {}, 0, 2, message.token), target});
        } else if (message.type == 0 && message.code == 2 && message.path == "/rd") {
            CHECK(target.port == managementPort && key == managementKey && identity == managementIdentity);
            ++registrations;
            incoming.push_back({encode(65, message.mid, {}, {}, 0, 2, message.token, {{8, raw("rd")}, {8, raw("unit")}}), target});
        }
        return {lwm2m::Status::Ok, input.size()};
    }
    lwm2m::IoResult receive(lwm2m::MutableBytes output, lwm2m::Endpoint& from, std::uint32_t) noexcept override {
        if (incoming.empty()) return {lwm2m::Status::Timeout, 0};
        auto value = std::move(incoming.front()); incoming.pop_front(); from = value.from;
        if (value.data.size() > output.size()) return {lwm2m::Status::MessageTooLarge, 0};
        std::memcpy(output.data(), value.data.data(), value.data.size()); return {lwm2m::Status::Ok, value.data.size()};
    }
    void inject(Buffer message, lwm2m::Endpoint from = endpoint(bootstrapPort)) { incoming.push_back({std::move(message), from}); }
};
lwm2m::Config settings() {
    lwm2m::Config config; config.endpointName = "bootstrap-unit";
    config.serverUri = "coaps://127.0.0.1:5784"; config.security = {lwm2m::SecurityMode::PreSharedKey, bootIdentity, bootKey};
    config.duplicateCacheEntries = 32; config.memoryBudgetBytes = 128 * 1024; config.bootstrapHandoffDelayMs = 0;
    return config;
}
Buffer security(unsigned shortId = 1, std::string_view uri = "coaps://127.0.0.1:5684", unsigned mode = 0) {
    Buffer value;
    append(value, tlv(0, raw(uri))); append(value, tlv(1, {0})); append(value, tlv(2, {static_cast<std::uint8_t>(mode)}));
    append(value, tlv(3, managementIdentity)); append(value, tlv(4, {})); append(value, tlv(5, managementKey));
    append(value, tlv(10, {static_cast<std::uint8_t>(shortId)})); return value;
}
Buffer server(unsigned shortId = 1, unsigned lifetime = 300) {
    Buffer value;
    append(value, tlv(0, {static_cast<std::uint8_t>(shortId)}));
    append(value, tlv(1, {static_cast<std::uint8_t>(lifetime >> 8), static_cast<std::uint8_t>(lifetime)}));
    append(value, tlv(2, {0})); append(value, tlv(3, {0})); append(value, tlv(6, {0})); append(value, tlv(7, raw("U")));
    return value;
}
unsigned nextMid = 100;
Packet exchange(lwm2m::Client& client, Peer& peer, unsigned code, std::string_view path, Buffer payload = {}, unsigned expected = 68,
    std::vector<Option> extra = {}) {
    const auto count = peer.sent.size(); peer.inject(encode(code, nextMid++, path, std::move(payload), 11542, 0, {0x11}, std::move(extra)), peer.activePeer);
    CHECK(client.poll()); CHECK(peer.sent.size() > count); CHECK(peer.sent.back().code == expected); return peer.sent.back();
}
void start(lwm2m::Client& client, Peer& peer, Store& store, const lwm2m::Config& config = settings(),
    std::span<const lwm2m::Resource> resources = {}) {
    CHECK(client.configureBootstrap(peer, endpoint(bootstrapPort), config, store, resources));
    CHECK(client.state() == lwm2m::State::Bootstrapping); CHECK(peer.sent.empty());
    CHECK(client.poll()); CHECK(peer.sent.size() == 1 && peer.sent[0].path == "/bs");
}
void provision(lwm2m::Client& client, Peer& peer) {
    exchange(client, peer, 4, "/", {}, 66);
    exchange(client, peer, 3, "/0/1", security());
    exchange(client, peer, 3, "/1/0", server());
}

void happyAndRestore() {
    Store store; Peer peer; unsigned reads = 0;
    const lwm2m::Resource resource{{10250, 0, 1}, lwm2m::ValueType::Integer,
        +[](lwm2m::Path, lwm2m::Value& output, void* context) noexcept {
            ++*static_cast<unsigned*>(context); output = lwm2m::Value::integer(7); return lwm2m::Result::success();
        }, nullptr, nullptr, &reads};
    lwm2m::Client client;
    start(client, peer, store, settings(), {&resource, 1});
    exchange(client, peer, 1, "/10250/0/1", {}, 133); CHECK(reads == 0);
    exchange(client, peer, 2, "/bs", {}, 128); CHECK(store.commits == 0); // Incomplete transaction.
    exchange(client, peer, 3, "/0", tlv(1, security(), 0)); // Object-level container form.
    exchange(client, peer, 2, "/bs", {}, 128); CHECK(store.commits == 0);
    exchange(client, peer, 3, "/1", tlv(0, server(), 0));
    const auto finish = encode(2, nextMid++, "/bs");
    peer.inject(finish); peer.inject(finish);
    const auto sent = peer.sent.size();
    CHECK(client.poll()); CHECK(peer.sent.size() == sent + 2);
    CHECK(peer.sent[sent].code == 68 && peer.sent[sent + 1].code == 68);
    CHECK(peer.sent[sent].mid == peer.sent[sent + 1].mid); CHECK(store.commits == 1);
    CHECK(store.record.securityInstanceId == 1 && store.record.serverInstanceId == 0 && store.record.keyBytes().size() == 16);
    CHECK(peer.opens == 1 && peer.registrations == 0);
    CHECK(client.poll()); CHECK(client.state() == lwm2m::State::Configured); CHECK(peer.opens == 2 && peer.resolves == 1);
    CHECK(client.poll()); CHECK(client.registered()); CHECK(peer.registrations == 1);
    CHECK(exchange(client, peer, 1, "/10250/0/1", {}, 69, {{17, {}}}).payload == raw("7")); CHECK(reads == 1);
    exchange(client, peer, 1, "/0/1/5", {}, 129); // Management cannot read the new Security object.
    CHECK(client.reset()); CHECK(!peer.active);
    const auto before = peer.sent.size();
    auto base = settings(); base.serverUri = {}; // Store is authoritative.
    CHECK(client.restore(peer, base, store, {&resource, 1})); CHECK(peer.resolves == 2);
    CHECK(client.poll()); CHECK(client.registered()); CHECK(peer.sent[before].path == "/rd"); CHECK(store.commits == 1);
    CHECK(exchange(client, peer, 1, "/10250/0/1", {}, 69, {{17, {}}}).payload == raw("7")); CHECK(reads == 2);
}
void validationAndRollback() {
    Store store; Peer peer; lwm2m::Client client; start(client, peer, store);
    exchange(client, peer, 4, "/0/0", {}, 133); // Factory bootstrap account is immutable.
    exchange(client, peer, 3, "/0/0", security(), 128);
    exchange(client, peer, 3, "/0/1", security(1, "coap://127.0.0.1:5683"), 128);
    exchange(client, peer, 3, "/0/1", security(1, "coaps://127.0.0.1:5684", 3), 128);
    exchange(client, peer, 1, "/10250/0/1", {}, 133);
    exchange(client, peer, 3, "/0/1", security());
    exchange(client, peer, 3, "/1/0", server(2));
    exchange(client, peer, 2, "/bs", {}, 128); CHECK(store.commits == 0);
    exchange(client, peer, 3, "/1/0", server(1, 29), 128);
    exchange(client, peer, 3, "/1/0", server());
    auto invalid = security(0); // Changes URI first, then fails short-ID validation; all changes must roll back.
    exchange(client, peer, 3, "/0/1", invalid, 128);
    exchange(client, peer, 3, "/0/2", security(), 133); // One management server capacity.
    exchange(client, peer, 3, "/0/1", {0xc1, 0, 1, 0xff}, 128); // Invalid trailing TLV.
    exchange(client, peer, 3, "/0/1", security(), 130, {{99, {1}}});
    exchange(client, peer, 3, "/0/1", security(), 130, {{27, {0}}});
    auto rogue = endpoint(bootstrapPort); ++rogue.port;
    const auto count = peer.sent.size(); peer.inject(encode(3, nextMid++, "/0/1", security()), rogue);
    CHECK(client.poll()); CHECK(peer.sent.size() == count);
    exchange(client, peer, 2, "/bs"); CHECK(store.commits == 1);
    CHECK(store.record.shortServerId == 1 && store.record.lifetimeSeconds == 300 && store.record.mode == lwm2m::SecurityMode::PreSharedKey);
    CHECK(client.poll()); CHECK(client.poll()); CHECK(client.registered());
}
void failures() {
    {
        Store store; Peer peer; lwm2m::Client client; start(client, peer, store); provision(client, peer);
        store.failCommit = true;
        peer.inject(encode(2, nextMid++, "/bs"));
        const auto result = client.poll(); CHECK(!result && result.status == lwm2m::Status::TransportError);
        CHECK(peer.sent.back().code == 160); CHECK(store.commits == 1 && !store.present);
        CHECK(client.state() == lwm2m::State::Failed && peer.opens == 1 && peer.registrations == 0);
    }
    {
        Store store; Peer peer; lwm2m::Client client; start(client, peer, store); provision(client, peer);
        exchange(client, peer, 2, "/bs"); peer.failOpen = true;
        CHECK(client.poll().status == lwm2m::Status::AuthenticationFailed);
        CHECK(client.state() == lwm2m::State::Failed && store.present && peer.registrations == 0);
    }
    {
        Store store; Peer peer; lwm2m::Client client; auto config = settings(); config.bootstrapTimeoutMs = 1000;
        start(client, peer, store, config);
        std::this_thread::sleep_for(std::chrono::milliseconds(1050));
        CHECK(client.poll().status == lwm2m::Status::Timeout); CHECK(!store.present && peer.opens == 1);
    }
    {
        Store store; Peer peer; lwm2m::Client client; CHECK(client.restore(peer, settings(), store).status == lwm2m::Status::NotReady);
        CHECK(peer.opens == 0 && peer.resolves == 0); store.corrupt = true;
        CHECK(client.restore(peer, settings(), store).status == lwm2m::Status::Malformed);
        CHECK(peer.opens == 0 && peer.resolves == 0);
    }
}
void finishGraceAndRestart() {
    Store store; Peer peer; lwm2m::Client client;
    auto config = settings(); config.bootstrapHandoffDelayMs = 2500;
    start(client, peer, store, config); provision(client, peer);
    exchange(client, peer, 2, "/bs");
    CHECK(store.commits == 1 && client.state() == lwm2m::State::Bootstrapping && peer.opens == 1);
    exchange(client, peer, 2, "/bs"); // A new MID still cannot commit the transaction twice.
    exchange(client, peer, 3, "/0/1", security(), 133);
    CHECK(store.commits == 1 && peer.opens == 1);
    CHECK(client.reset()); // Simulate restart while Finish responses are draining.
    CHECK(client.restore(peer, settings(), store)); CHECK(client.poll()); CHECK(client.registered());
    CHECK(peer.registrations == 1 && store.commits == 1);
}
void securityBinding() {
    auto config = settings(); Peer peer; lwm2m::Client client;
    config.security.key = {bootKey.data(), 15}; CHECK(client.configure(peer, endpoint(bootstrapPort), config).status == lwm2m::Status::InvalidArgument);
    config = settings(); config.serverUri = "coap://127.0.0.1:5784";
    CHECK(client.configure(peer, endpoint(bootstrapPort), config).status == lwm2m::Status::Unsupported);
    config = settings(); config.shortServerId = 65535;
    CHECK(client.configure(peer, endpoint(bootstrapPort), config).status == lwm2m::Status::InvalidArgument);
    config = settings(); peer.failOpen = true;
    CHECK(client.configure(peer, endpoint(bootstrapPort), config).status == lwm2m::Status::AuthenticationFailed); CHECK(!client.configured());
    peer.failOpen = false; peer.fakeAuthenticated = false;
    CHECK(client.configure(peer, endpoint(bootstrapPort), config).status == lwm2m::Status::AuthenticationFailed); CHECK(!client.configured());
    peer.fakeAuthenticated = true;
    CHECK(client.configure(peer, endpoint(bootstrapPort), config));
    CHECK(peer.identity == bootIdentity); // Binary identity includes an embedded NUL.
    peer.fakeAuthenticated = false;
    const auto before = peer.sent.size();
    CHECK(client.poll().status == lwm2m::Status::AuthenticationFailed);
    CHECK(peer.sent.size() == before && client.state() == lwm2m::State::Failed);
}
void ownedCredentialCopies() {
    Peer peer; Store store; lwm2m::Client client;
    auto config = settings(); Buffer id = bootIdentity, key = bootKey;
    config.security.identity = id; config.security.key = key;
    CHECK(client.configureBootstrap(peer, endpoint(bootstrapPort), config, store));
    std::fill(id.begin(), id.end(), std::uint8_t{0xff}); std::fill(key.begin(), key.end(), std::uint8_t{0xff});
    config.security = {};
    CHECK(client.poll()); CHECK(peer.sent.size() == 1 && peer.sent.back().path == "/bs");
    CHECK(client.state() == lwm2m::State::Bootstrapping);
}
void restoreErrorClassification() {
    Store store; Peer peer; lwm2m::Client client;
    start(client, peer, store); provision(client, peer); exchange(client, peer, 2, "/bs");
    CHECK(client.reset()); CHECK(store.present && store.commits == 1);
    peer.resolverNotReady = true;
    auto result = client.restore(peer, settings(), store);
    CHECK(!result && result.status == lwm2m::Status::TransportError);
    CHECK(!client.configured() && client.lastResult().status == lwm2m::Status::TransportError);
    peer.resolverNotReady = false; peer.sessionNotReady = true;
    result = client.restore(peer, settings(), store);
    CHECK(!result && result.status == lwm2m::Status::TransportError);
    CHECK(!client.configured() && client.lastResult().status == lwm2m::Status::TransportError);
    CHECK(store.commits == 1 && peer.registrations == 0);
}
}

int main() {
    happyAndRestore(); validationAndRollback(); failures(); finishGraceAndRestart(); securityBinding(); ownedCredentialCopies(); restoreErrorClassification();
    std::printf("LWM2M_BOOTSTRAP_OK checks=%zu\n", checks);
}

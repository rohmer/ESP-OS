#include <Coap.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace {
unsigned checks = 0;
#define CHECK(expression) do { ++checks; if (!(expression)) { std::fprintf(stderr, "CoAP session check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); std::abort(); } } while (false)
struct Clock final : coap::Runtime {
    std::uint64_t now{0};
    bool fail{false};
    std::uint64_t nowMs() noexcept override { return now; }
    bool random(coap::MutableBytes output) noexcept override {
        if (fail) return false;
        std::fill(output.begin(), output.end(), std::uint8_t{0});
        return true;
    }
};
coap::Endpoint endpoint(std::uint16_t port = 5683) {
    coap::Endpoint result;
    result.address[0] = 127; result.address[3] = 1; result.port = port;
    return result;
}
struct Packet { std::vector<std::uint8_t> bytes; coap::Endpoint peer; std::uint64_t at{0}; };
struct Peer final : coap::DatagramTransport {
    Clock& clock;
    std::deque<Packet> input;
    std::vector<Packet> output;
    std::function<void(coap::Bytes, const coap::Endpoint&)> sent;
    coap::Status sendStatus{coap::Status::Ok};
    bool partialSend{false}, overread{false};
    explicit Peer(Clock& runtime) : clock(runtime) {}
    coap::IoResult sendTo(coap::Bytes bytes, const coap::Endpoint& peer, std::uint32_t) noexcept override {
        output.push_back({{bytes.begin(), bytes.end()}, peer, clock.now});
        if (sendStatus != coap::Status::Ok) return {sendStatus, 0};
        if (sent) sent(bytes, peer);
        return {coap::Status::Ok, partialSend ? bytes.size() - 1 : bytes.size()};
    }
    coap::IoResult receive(coap::MutableBytes bytes, coap::Endpoint& peer, std::uint32_t timeout) noexcept override {
        if (overread) return {coap::Status::Ok, bytes.size() + 1};
        if (input.empty() || input.front().at > clock.now + timeout) { clock.now += timeout; return {coap::Status::Timeout, 0}; }
        auto packet = std::move(input.front()); input.pop_front();
        clock.now = std::max(clock.now, packet.at);
        peer = packet.peer;
        if (packet.bytes.size() > bytes.size()) return {coap::Status::MessageTooLarge, 0};
        std::copy(packet.bytes.begin(), packet.bytes.end(), bytes.begin());
        return {coap::Status::Ok, packet.bytes.size()};
    }
    void push(std::vector<std::uint8_t> bytes, coap::Endpoint peer = endpoint(), std::uint64_t at = 0) {
        input.push_back({std::move(bytes), peer, at});
    }
};
std::vector<std::uint8_t> wire(unsigned type, unsigned code, std::uint16_t mid, coap::Bytes token = {}, std::string_view payload = {}) {
    std::vector<std::uint8_t> packet{static_cast<std::uint8_t>(0x40 | type << 4 | token.size()),
        static_cast<std::uint8_t>(code), static_cast<std::uint8_t>(mid >> 8), static_cast<std::uint8_t>(mid)};
    packet.insert(packet.end(), token.begin(), token.end());
    if (!payload.empty()) { packet.push_back(0xff); packet.insert(packet.end(), payload.begin(), payload.end()); }
    return packet;
}
std::uint16_t mid(coap::Bytes packet) { CHECK(packet.size() >= 4); return static_cast<std::uint16_t>((packet[2] << 8) | packet[3]); }
coap::Bytes token(coap::Bytes packet) { CHECK(packet.size() >= 4 + (packet[0] & 15u)); return packet.subspan(4, packet[0] & 15); }
coap::ClientConfig fastConfig() {
    coap::ClientConfig cfg;
    cfg.ackTimeoutMs = 10; cfg.ackRandomFactorPermille = 1000; cfg.responseTimeoutMs = 1000; cfg.exchangeLifetimeMs = 1000;
    return cfg;
}

void testPiggybackAndOwnership() {
    Clock clock; Peer peer(clock); coap::Client client;
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock));
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) { peer.push(wire(2, 69, mid(request), token(request), "first")); };
    coap::Response first;
    CHECK(client.request({}, first)); CHECK(coap::text(first.payload()) == "first");
    CHECK(first.code() == coap::Code::Content); CHECK(first.ownedBytes() == 18);
    coap::Response moved(std::move(first)); CHECK(first.payload().empty()); CHECK(first.message().token.empty());
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) { peer.push(wire(2, 132, mid(request), token(request), "second")); };
    coap::Response second;
    CHECK(client.request({}, second)); CHECK(second.code() == coap::Code::NotFound);
    CHECK(coap::text(moved.payload()) == "first"); CHECK(coap::text(second.payload()) == "second");
    CHECK(peer.output.size() == 2); CHECK(mid(peer.output[0].bytes) != mid(peer.output[1].bytes));
}
void testRetransmit() {
    Clock clock; Peer peer(clock); coap::Client client;
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock)); coap::Response reply;
    CHECK(client.request({}, reply).status == coap::Status::Timeout);
    CHECK(peer.output.size() == 5); CHECK(clock.now == 310);
    const std::array<std::uint64_t, 5> expected{0, 10, 30, 70, 150};
    for (unsigned i = 0; i < expected.size(); ++i) { CHECK(peer.output[i].at == expected[i]); CHECK(peer.output[i].bytes == peer.output[0].bytes); }
    clock.now = 1000; peer.output.clear();
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) { if (peer.output.size() == 3) peer.push(wire(2, 69, mid(request), token(request), "retry")); };
    CHECK(client.request({}, reply)); CHECK(peer.output.size() == 3); CHECK(coap::text(reply.payload()) == "retry");
}
void testSeparateAndCorrelation() {
    Clock clock; Peer peer(clock); coap::Client client;
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock)); coap::Response reply;
    std::vector<std::uint8_t> previous;
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) {
        if (request.size() == 4) return;
        peer.push(wire(2, 69, static_cast<std::uint16_t>(mid(request) + 1), token(request), "wrong-mid"));
        const std::array<std::uint8_t, 1> wrongToken{99};
        peer.push(wire(1, 69, 100, wrongToken, "wrong-token"));
        peer.push(wire(1, 69, 101, token(request), "wrong-peer"), endpoint(9999));
        peer.push(wire(2, 0, mid(request)));
        previous = wire(0, 69, 900, token(request), "separate"); peer.push(previous, endpoint(), 500);
    };
    CHECK(client.request({}, reply)); CHECK(clock.now == 500); CHECK(coap::text(reply.payload()) == "separate");
    CHECK(peer.output.size() == 2); CHECK(peer.output.back().bytes == wire(2, 0, 900));
    peer.push(previous); CHECK(client.poll()); CHECK(peer.output.back().bytes == wire(2, 0, 900));
    peer.push(wire(0, 69, 901, {}, "unknown")); CHECK(client.poll()); CHECK(peer.output.back().bytes == wire(3, 0, 901));
    CHECK(coap::text(reply.payload()) == "separate");
}
void testNonResetAndFailures() {
    Clock clock; Peer peer(clock); coap::Client client; coap::Response reply;
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock));
    coap::Request request; request.type = coap::Type::NonConfirmable;
    CHECK(client.request(request, reply).status == coap::Status::Timeout); CHECK(peer.output.size() == 1);
    peer.output.clear(); peer.sent = [&](coap::Bytes data, const coap::Endpoint&) { peer.push(wire(3, 0, mid(data))); };
    CHECK(client.request({}, reply).status == coap::Status::Reset);
    peer.sent = {}; peer.partialSend = true;
    CHECK(client.request({}, reply).status == coap::Status::TransportError);
    peer.partialSend = false; peer.overread = true;
    CHECK(client.request({}, reply).status == coap::Status::TransportError);
    peer.overread = false; clock.fail = true;
    const auto sent = peer.output.size(); CHECK(client.request({}, reply).status == coap::Status::NotReady); CHECK(peer.output.size() == sent);
    clock.fail = false;
    request.method = static_cast<coap::Code>(5); CHECK(client.request(request, reply).status == coap::Status::InvalidArgument);
    const std::array<coap::OptionView, 1> block{{{23, {}}}}; request = {}; request.options = block;
    CHECK(client.request(request, reply).status == coap::Status::Unsupported);
}
void testResponseOptionSemantics() {
    Clock clock; Peer peer(clock); coap::Client client; coap::Response reply;
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock));
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) {
        auto response = wire(2, 69, mid(request), token(request));
        response.insert(response.end(), {0xc3, 0, 0, 0, 0x01, 50}); // Invalid ContentFormat length, then duplicate.
        peer.push(std::move(response));
    };
    CHECK(client.request({}, reply)); CHECK(reply.message().optionCount == 0);
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) {
        peer.push(wire(2, 96, mid(request), token(request), "undefined 3.xx"));
    };
    CHECK(client.request({}, reply).status == coap::Status::Unsupported);
    peer.sent = [&](coap::Bytes request, const coap::Endpoint&) {
        if (request.size() == 4) return;
        auto response = wire(0, 69, 2000, token(request)); response.push_back(0x90); peer.push(std::move(response));
    };
    CHECK(client.request({}, reply).status == coap::Status::Unsupported);
    CHECK(peer.output.back().bytes == wire(3, 0, 2000));
}
struct HandlerState { unsigned calls{0}; bool oversized{false}; coap::Server* server{nullptr}; coap::Result reentrant; };
void handler(const coap::Endpoint&, const coap::MessageView& request, coap::ResponseBuilder& response, void* context) noexcept {
    auto& state = *static_cast<HandlerState*>(context); ++state.calls;
    if (state.server) state.reentrant = state.server->poll(handler, context);
    std::array<std::uint8_t, 2000> large{};
    std::array<std::uint8_t, 17> local{};
    std::memcpy(local.data(), "owned local reply", local.size());
    CHECK(response.setContentFormat(0));
    const auto payload = state.oversized ? coap::Bytes(large) : coap::Bytes(local);
    const auto copied = response.setPayload(payload);
    CHECK(state.oversized ? !copied : bool(copied));
    std::fill(local.begin(), local.end(), std::uint8_t{0x7f}); // The builder must already own the bytes.
    if (request.code == coap::Code::Post) response.setCode(coap::Code::Changed);
}
coap::MessageView decode(const Packet& packet) {
    coap::MessageView result; CHECK(coap::decodeMessage(packet.bytes, result)); return result;
}
void testServerDuplicateAndCache() {
    Clock clock; Peer peer(clock); coap::Server server;
    coap::ServerConfig config; config.duplicateEntries = 2; config.exchangeLifetimeMs = 1000;
    CHECK(server.configure(peer, config, clock)); HandlerState state; state.server = &server;
    const std::array<std::uint8_t, 2> t{1, 2}; const auto post = wire(0, 2, 20, t, "post");
    peer.push(post); CHECK(server.poll(handler, &state)); CHECK(state.calls == 1); CHECK(state.reentrant.status == coap::Status::Busy);
    auto result = decode(peer.output.back()); CHECK(result.type == coap::Type::Acknowledgement); CHECK(result.messageId == 20);
    CHECK(result.code == coap::Code::Changed); CHECK(coap::text(result.payload) == "owned local reply");
    const auto original = peer.output.back().bytes;
    peer.push(post); CHECK(server.poll(handler, &state)); CHECK(state.calls == 1); CHECK(peer.output.back().bytes == original);
    const auto non = wire(1, 2, 21, t, "non"); peer.push(non); CHECK(server.poll(handler, &state)); CHECK(state.calls == 2);
    const auto count = peer.output.size(); peer.push(non); CHECK(server.poll(handler, &state)); CHECK(state.calls == 2); CHECK(peer.output.size() == count);
    peer.push(wire(0, 2, 22, t, "full")); CHECK(server.poll(handler, &state)); CHECK(state.calls == 2);
    CHECK(decode(peer.output.back()).code == coap::Code::ServiceUnavailable);
    clock.now = 1001; peer.push(wire(0, 2, 22, t)); CHECK(server.poll(handler, &state)); CHECK(state.calls == 3);
    state.oversized = true; peer.push(wire(0, 1, 23, t)); CHECK(server.poll(handler, &state));
    CHECK(decode(peer.output.back()).code == coap::Code::InternalServerError);
}
void testServerOptionsAndMalformed() {
    Clock clock; Peer peer(clock); coap::Server server; HandlerState state;
    CHECK(server.configure(peer, {}, clock)); const std::array<std::uint8_t, 1> t{9};
    auto unknown = wire(0, 1, 100, t); unknown.push_back(0x90); peer.push(unknown);
    CHECK(server.poll(handler, &state)); CHECK(state.calls == 0); CHECK(decode(peer.output.back()).code == coap::Code::BadOption);
    auto elective = wire(0, 1, 101, t); elective.push_back(0xa0); peer.push(elective);
    CHECK(server.poll(handler, &state)); CHECK(state.calls == 1); CHECK(decode(peer.output.back()).code == coap::Code::Content);
    peer.push({0x40, 1, 0, 102, 0xff}); CHECK(server.poll(handler, &state).status == coap::Status::Malformed);
    CHECK(peer.output.back().bytes == wire(3, 0, 102)); CHECK(state.calls == 1);
    peer.push(wire(0, 0, 103)); CHECK(server.poll(handler, &state)); CHECK(peer.output.back().bytes == wire(3, 0, 103));
    auto observe = wire(0, 1, 104, t); observe.push_back(0x60); peer.push(observe);
    CHECK(server.poll(handler, &state)); CHECK(state.calls == 2); CHECK(decode(peer.output.back()).code == coap::Code::Content);
    auto invalidProxy = wire(0, 1, 105, t); invalidProxy.insert(invalidProxy.end(), {0xd0, 22}); peer.push(invalidProxy);
    CHECK(server.poll(handler, &state)); CHECK(decode(peer.output.back()).code == coap::Code::BadOption);
    auto proxy = wire(0, 1, 106, t); proxy.insert(proxy.end(), {0xd1, 22, 'a'}); peer.push(proxy);
    CHECK(server.poll(handler, &state)); CHECK(decode(peer.output.back()).code == coap::Code::ProxyingNotSupported);
}
void testUriAndBounds() {
    coap::UriOptions uri;
    CHECK(uri.parse("/a%2fb//c/?x=a%26b&y=%23")); const auto opts = uri.options();
    CHECK(opts.size() == 6); CHECK(coap::text(opts[0].value) == "a/b"); CHECK(opts[1].value.empty()); CHECK(opts[3].value.empty());
    CHECK(coap::text(opts[4].value) == "x=a&b"); CHECK(coap::text(opts[5].value) == "y=#");
    CHECK(!uri.parse("/bad%G0")); CHECK(uri.options().empty()); CHECK(!uri.parse("coap://host/a")); CHECK(!uri.parse("/x#frag"));
    Clock clock; Peer peer(clock); coap::Client client;
    auto cfg = fastConfig(); cfg.maxDatagramBytes = 11; CHECK(!client.configure(peer, endpoint(), cfg, clock));
    cfg = fastConfig(); cfg.maxOptions = 33; CHECK(!client.configure(peer, endpoint(), cfg, clock));
    cfg = fastConfig(); cfg.exchangeLifetimeMs = 1; CHECK(!client.configure(peer, endpoint(), cfg, clock));
    auto bad = endpoint(); bad.address[0] = 224; CHECK(!client.configure(peer, bad, fastConfig(), clock));
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock)); client.reset(); CHECK(!client.ready());
    coap::Response reply; CHECK(client.request({}, reply).status == coap::Status::NotReady);
    CHECK(client.configure(peer, endpoint(), fastConfig(), clock)); Clock other;
    CHECK(!client.configure(peer, endpoint(), fastConfig(), other));
}
}
int main() {
    testPiggybackAndOwnership(); testRetransmit(); testSeparateAndCorrelation(); testNonResetAndFailures(); testResponseOptionSemantics();
    testServerDuplicateAndCache(); testServerOptionsAndMalformed(); testUriAndBounds();
    std::printf("COAP_SESSION_OK checks=%u\n", checks);
}

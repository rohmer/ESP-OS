#include <Lwm2m.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <vector>

namespace {
std::size_t checks = 0;
#define CHECK(expression) do { ++checks; if (!(expression)) { std::fprintf(stderr, "CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #expression); std::abort(); } } while(false)
using Buffer = std::vector<std::uint8_t>;
struct Option { unsigned number; Buffer value; };
struct Packet { unsigned type{}, code{}, mid{}; Buffer token, payload; std::vector<Option> options; bool valid{}; };
Buffer raw(std::string_view value) { return {value.begin(), value.end()}; }
Buffer integer(unsigned value) {
    if (!value) return {};
    if (value < 256) return {static_cast<std::uint8_t>(value)};
    return {static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
}
Buffer encode(unsigned type, unsigned code, unsigned mid, Buffer token = {}, std::vector<Option> options = {}, Buffer payload = {}) {
    Buffer output{static_cast<std::uint8_t>(0x40u | (type << 4) | token.size()), static_cast<std::uint8_t>(code),
        static_cast<std::uint8_t>(mid >> 8), static_cast<std::uint8_t>(mid)};
    output.insert(output.end(), token.begin(), token.end());
    unsigned previous = 0;
    for (const auto& option : options) {
        const auto delta = option.number - previous;
        const auto length = option.value.size();
        CHECK(delta < 269 && length < 269);
        output.push_back(static_cast<std::uint8_t>(((delta < 13 ? delta : 13u) << 4) | (length < 13 ? length : 13u)));
        if (delta >= 13) output.push_back(static_cast<std::uint8_t>(delta - 13));
        if (length >= 13) output.push_back(static_cast<std::uint8_t>(length - 13));
        output.insert(output.end(), option.value.begin(), option.value.end()); previous = option.number;
    }
    if (!payload.empty()) { output.push_back(255); output.insert(output.end(), payload.begin(), payload.end()); }
    return output;
}
Packet parse(lwm2m::Bytes bytes) {
    Packet result;
    if (bytes.size() < 4 || bytes[0] >> 6 != 1 || (bytes[0] & 15) > 8 || bytes.size() < 4u + (bytes[0] & 15)) return result;
    result.type = (bytes[0] >> 4) & 3; result.code = bytes[1]; result.mid = (bytes[2] << 8) | bytes[3];
    result.token.assign(bytes.begin() + 4, bytes.begin() + 4 + (bytes[0] & 15));
    std::size_t cursor = 4 + result.token.size(); unsigned number = 0;
    while (cursor < bytes.size()) {
        const auto item = bytes[cursor++];
        if (item == 255) { if (cursor == bytes.size()) return result; result.payload.assign(bytes.begin() + cursor, bytes.end()); break; }
        unsigned delta = item >> 4; std::size_t length = item & 15;
        if (delta == 13) { if (cursor == bytes.size()) return result; delta = 13 + bytes[cursor++]; }
        else if (delta >= 14) return result;
        if (length == 13) { if (cursor == bytes.size()) return result; length = 13 + bytes[cursor++]; }
        else if (length >= 14) return result;
        if (bytes.size() - cursor < length) return result;
        number += delta;
        result.options.push_back({number, {bytes.begin() + cursor, bytes.begin() + cursor + length}}); cursor += length;
    }
    result.valid = true; return result;
}
std::string string(lwm2m::Bytes value) { return {reinterpret_cast<const char*>(value.data()), value.size()}; }
std::string path(const Packet& packet) {
    std::string output;
    for (const auto& option : packet.options) if (option.number == 11) output += "/" + string(option.value);
    return output;
}
bool has(const Packet& packet, unsigned optionNumber) { for (const auto& option : packet.options) if (option.number == optionNumber) return true; return false; }
lwm2m::Endpoint server() { lwm2m::Endpoint endpoint; endpoint.address[0] = 127; endpoint.address[3] = 1; endpoint.port = 5683; return endpoint; }
struct Peer : lwm2m::DatagramTransport {
    struct Datagram { Buffer bytes; lwm2m::Endpoint sender; };
    std::deque<Datagram> incoming;
    std::vector<Packet> sent;
    bool answerRegistration{true}, answerUpdate{true}, answerDeregister{true}, failSend{};
    unsigned registrationCode{65};
    std::size_t calls{};
    lwm2m::IoResult sendTo(lwm2m::Bytes bytes, const lwm2m::Endpoint& destination, std::uint32_t) noexcept override {
        ++calls; CHECK(destination == server());
        if (failSend) return {lwm2m::Status::TransportError, 0};
        auto packet = parse(bytes); CHECK(packet.valid); sent.push_back(packet);
        const auto uri = path(packet);
        if (packet.type == 0 && packet.code == 2 && uri == "/rd" && answerRegistration) {
            incoming.push_back({encode(2, registrationCode, packet.mid, packet.token, registrationCode == 65 ? std::vector<Option>{{8, raw("rd")}, {8, raw("unit-test")}} : std::vector<Option>{}), server()});
        } else if (packet.type == 0 && packet.code == 2 && uri == "/rd/unit-test" && answerUpdate) incoming.push_back({encode(2, 68, packet.mid, packet.token), server()});
        else if (packet.type == 0 && packet.code == 4 && uri == "/rd/unit-test" && answerDeregister) incoming.push_back({encode(2, 66, packet.mid, packet.token), server()});
        return {lwm2m::Status::Ok, bytes.size()};
    }
    lwm2m::IoResult receive(lwm2m::MutableBytes output, lwm2m::Endpoint& sender, std::uint32_t) noexcept override {
        ++calls;
        if (incoming.empty()) return {lwm2m::Status::Timeout, 0};
        auto value = std::move(incoming.front()); incoming.pop_front(); sender = value.sender;
        if (value.bytes.size() > output.size()) return {lwm2m::Status::MessageTooLarge, 0};
        std::memcpy(output.data(), value.bytes.data(), value.bytes.size()); return {lwm2m::Status::Ok, value.bytes.size()};
    }
    void inject(Buffer packet, lwm2m::Endpoint endpoint = server()) { incoming.push_back({std::move(packet), endpoint}); }
};
lwm2m::Config config() {
    lwm2m::Config value; value.endpointName = "espos-unit"; value.serverUri = "coap://127.0.0.1:5683"; value.allowInsecure = true;
    value.duplicateCacheEntries = 32; value.memoryBudgetBytes = 128 * 1024; return value;
}
struct Model {
    std::int64_t counter{7}; double temperature{23.5}; bool enabled{true}; std::string label{"hello"}; Buffer opaque{1, 2, 0, 255}; Buffer tooLarge = Buffer(1025);
    unsigned reads{}, writes{}, executes{}, reentries{}; lwm2m::Client* client{}; bool invalidFloat{}, oversize{};
};
lwm2m::Result read(lwm2m::Path pathValue, lwm2m::Value& output, void* context) noexcept {
    auto& model = *static_cast<Model*>(context); ++model.reads;
    if (model.client) { CHECK(model.client->poll().status == lwm2m::Status::Busy); CHECK(model.client->reset().status == lwm2m::Status::Busy); ++model.reentries; }
    switch (pathValue.resource) {
    case 1: output = lwm2m::Value::integer(model.counter); break;
    case 3: output = lwm2m::Value::real(model.invalidFloat ? std::numeric_limits<double>::infinity() : model.temperature); break;
    case 4: output = lwm2m::Value::boolean(model.enabled); break;
    case 5: output = lwm2m::Value::string(model.label); break;
    case 6: output = lwm2m::Value::opaque(model.opaque); break;
    default: return lwm2m::Result::failure(lwm2m::Status::Unsupported, "unknown resource", 132);
    }
    if (model.oversize) output = lwm2m::Value::opaque(model.tooLarge);
    return {};
}
lwm2m::Result write(lwm2m::Path pathValue, const lwm2m::Value& value, void* context) noexcept {
    auto& model = *static_cast<Model*>(context); ++model.writes;
    switch (pathValue.resource) {
    case 1: model.counter = value.asInteger; break;
    case 3: model.temperature = value.asFloat; break;
    case 4: model.enabled = value.asBoolean; break;
    case 5: model.label = string(value.data); break;
    case 6: model.opaque.assign(value.data.begin(), value.data.end()); break;
    default: return lwm2m::Result::failure(lwm2m::Status::Unsupported, "unknown resource");
    }
    return {};
}
lwm2m::Result execute(lwm2m::Path, lwm2m::Bytes arguments, void* context) noexcept {
    auto& model = *static_cast<Model*>(context); ++model.executes;
    if (!arguments.empty()) return lwm2m::Result::failure(lwm2m::Status::InvalidArgument, "expected no arguments");
    model.counter = 0; return {};
}
std::vector<lwm2m::Resource> resources(Model& model) {
    return {{{10250, 0, 1}, lwm2m::ValueType::Integer, read, write, nullptr, &model},
        {{10250, 0, 2}, lwm2m::ValueType::Integer, nullptr, nullptr, execute, &model},
        {{10250, 0, 3}, lwm2m::ValueType::Float, read, write, nullptr, &model},
        {{10250, 0, 4}, lwm2m::ValueType::Boolean, read, write, nullptr, &model},
        {{10250, 0, 5}, lwm2m::ValueType::String, read, write, nullptr, &model},
        {{10250, 0, 6}, lwm2m::ValueType::Opaque, read, write, nullptr, &model},
        {{10251, 7, 1}, lwm2m::ValueType::Integer, read, nullptr, nullptr, &model}};
}
Buffer request(unsigned code, unsigned mid, unsigned resource, Buffer payload = {}, std::vector<Option> before = {}, std::vector<Option> after = {}) {
    if (code == 1 && after.empty()) after.push_back({17, {}}); // explicit text Accept
    before.push_back({11, raw("10250")}); before.push_back({11, raw("0")}); before.push_back({11, raw(std::to_string(resource))});
    before.insert(before.end(), after.begin(), after.end()); return encode(0, code, mid, {0xa1}, std::move(before), std::move(payload));
}
Packet exchange(lwm2m::Client& client, Peer& peer, Buffer packet) {
    const auto sent = peer.sent.size(); peer.inject(std::move(packet)); CHECK(client.poll()); CHECK(peer.sent.size() > sent); return peer.sent.back();
}
void validation() {
    Peer peer; lwm2m::Client client; auto settings = config(); Model model; auto list = resources(model);
    CHECK(client.state() == lwm2m::State::Unconfigured); CHECK(!client.configured()); CHECK(!client.registered());
    CHECK(client.poll().status == lwm2m::Status::NotReady); CHECK(client.updateRegistration().status == lwm2m::Status::NotReady);
    CHECK(client.notify({10250, 0, 1}).status == lwm2m::Status::NotReady); CHECK(client.deregister().status == lwm2m::Status::NotReady); CHECK(client.reset());
    auto bad = settings; bad.allowInsecure = false; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::Unsupported);
    bad = settings; bad.serverUri = "coaps://127.0.0.1:5683"; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::Unsupported);
    for (const auto* uri : {"", "http://example.org", "coap://a@b", "coap://example.org/path", "coap://example.org?x=y", "coap://127.0.0.1:0", "coap://127.0.0.1:123", "coap://[::1]:5683", "coap://:5683", "coap://host:", "coap://host:abc", "coap://host:999999"}) {
        bad = settings; bad.serverUri = uri; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument);
    }
    for (const auto* name : {"", "bad&lwm2m=1.1", "a b", "a/b", "a?b", "a=b", "a%b"}) { bad = settings; bad.endpointName = name; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument); }
    bad = settings; bad.lifetimeSeconds = 29; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument);
    bad = settings; bad.shortServerId = 0; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument);
    bad = settings; bad.maxPacketBytes = 4096; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument);
    bad = settings; bad.maxResources = 0; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument);
    bad = settings; bad.maxValueBytes = 0; CHECK(client.configure(peer, server(), bad).status == lwm2m::Status::InvalidArgument);
    auto wrong = list; wrong[0].path.object = 3; CHECK(client.configure(peer, server(), settings, wrong).status == lwm2m::Status::InvalidArgument);
    wrong = list; wrong[1].path = wrong[0].path; CHECK(client.configure(peer, server(), settings, wrong).status == lwm2m::Status::InvalidArgument);
    wrong = list; wrong[0].execute = execute; CHECK(client.configure(peer, server(), settings, wrong).status == lwm2m::Status::InvalidArgument);
    auto endpoint = server(); endpoint.address[0] = 224; CHECK(client.configure(peer, endpoint, settings).status == lwm2m::Status::InvalidArgument);
    CHECK(peer.calls == 0);
    CHECK(client.configure(peer, server(), settings, list)); CHECK(client.configured()); CHECK(client.state() == lwm2m::State::Configured);
    CHECK(client.configure(peer, server(), settings, list).status == lwm2m::Status::Busy); CHECK(client.poll(60001).status == lwm2m::Status::InvalidArgument);
    CHECK(peer.calls == 0); CHECK(client.reset()); CHECK(client.memoryUsage().usedBytes == 0);
}
void session() {
    Peer peer; lwm2m::Client client; Model model; auto list = resources(model); auto settings = config();
    CHECK(client.configure(peer, server(), settings, list)); model.client = &client;
    CHECK(client.poll()); CHECK(client.registered());
    CHECK(peer.sent.size() == 1); CHECK(path(peer.sent.front()) == "/rd");
    CHECK(has(peer.sent.front(), 15)); const auto advertisement = string(peer.sent.front().payload);
    CHECK(advertisement.find("</10250/0>") != std::string::npos); CHECK(advertisement.find("</10251/7>") != std::string::npos); CHECK(advertisement.find("</0/") == std::string::npos);
    CHECK(client.memoryUsage().usedBytes > 0); CHECK(client.memoryUsage().usedBytes <= settings.memoryBudgetBytes);
    auto reply = exchange(client, peer, request(1, 100, 1)); CHECK(reply.code == 69); CHECK(string(reply.payload) == "7");
    reply = exchange(client, peer, request(3, 101, 1, raw("123"), {}, {{12, {}}})); CHECK(reply.code == 68); CHECK(model.counter == 123); CHECK(model.writes == 1);
    reply = exchange(client, peer, request(3, 102, 1, raw("invalid"), {}, {{12, {}}})); CHECK(reply.code == 128); CHECK(model.writes == 1);
    reply = exchange(client, peer, request(1, 103, 3)); CHECK(reply.code == 69); CHECK(std::abs(std::stod(string(reply.payload)) - 23.5) < .001);
    reply = exchange(client, peer, request(3, 104, 3, raw("19.25"), {}, {{12, {}}})); CHECK(reply.code == 68); CHECK(model.temperature == 19.25);
    reply = exchange(client, peer, request(1, 105, 4)); CHECK(reply.code == 69); CHECK(string(reply.payload) == "1");
    reply = exchange(client, peer, request(3, 106, 4, raw("0"), {}, {{12, {}}})); CHECK(reply.code == 68); CHECK(!model.enabled);
    reply = exchange(client, peer, request(1, 107, 5)); CHECK(reply.code == 69); CHECK(string(reply.payload) == "hello");
    reply = exchange(client, peer, request(3, 108, 5, raw("updated"), {}, {{12, {}}})); CHECK(reply.code == 68); CHECK(model.label == "updated");
    reply = exchange(client, peer, request(1, 109, 6, {}, {}, {{17, integer(42)}})); CHECK(reply.code == 69); CHECK(reply.payload == model.opaque);
    reply = exchange(client, peer, request(3, 110, 6, {0, 255, 1}, {}, {{12, integer(42)}})); CHECK(reply.code == 68); CHECK(model.opaque == Buffer({0, 255, 1}));
    reply = exchange(client, peer, request(2, 111, 2)); CHECK(reply.code == 68); CHECK(model.counter == 0); CHECK(model.executes == 1);
    reply = exchange(client, peer, request(2, 111, 2)); CHECK(reply.code == 68); CHECK(model.executes == 1);
    reply = exchange(client, peer, request(2, 112, 2, raw("bad"))); CHECK(reply.code == 128); CHECK(model.executes == 2);
    reply = exchange(client, peer, request(1, 113, 2)); CHECK(reply.code == 133);
    reply = exchange(client, peer, request(1, 114, 99)); CHECK(reply.code == 132);
    reply = exchange(client, peer, encode(0, 1, 115, {0xb1}, {{11, raw("0")}, {11, raw("0")}, {11, raw("0")}})); CHECK(reply.code == 129);
    reply = exchange(client, peer, encode(0, 1, 116, {0xb2}, {{11, raw("3")}, {11, raw("0")}, {11, raw("0")}, {17, {}}})); CHECK(reply.code == 69); CHECK(string(reply.payload) == "ESP-OS");
    reply = exchange(client, peer, encode(0, 1, 117, {0xb3}, {{11, raw("10250")}, {11, raw("0")}, {17, integer(40)}})); CHECK(reply.code == 69); CHECK(string(reply.payload).find("</10250/0/1>") != std::string::npos);
    model.invalidFloat = true; reply = exchange(client, peer, request(1, 118, 3)); CHECK(reply.code == 160); model.invalidFloat = false;
    model.oversize = true; reply = exchange(client, peer, request(1, 119, 6)); CHECK(reply.code == 141); model.oversize = false;
    CHECK(model.reentries > 0); CHECK(client.lastResult());
    reply = exchange(client, peer, request(1, 120, 1, {}, {{6, {}}})); CHECK(reply.code == 69); CHECK(has(reply, 6));
    model.counter = 99; CHECK(client.notify({10250, 0, 1})); const auto beforeNotify = peer.sent.size(); CHECK(client.poll());
    CHECK(peer.sent.size() > beforeNotify); CHECK(peer.sent.back().code == 69); CHECK(string(peer.sent.back().payload) == "99"); CHECK(has(peer.sent.back(), 6));
    reply = exchange(client, peer, request(1, 121, 1, {}, {{6, integer(1)}})); CHECK(reply.code == 69); CHECK(!has(reply, 6));
    CHECK(client.notify({10250, 0, 2}).status == lwm2m::Status::InvalidArgument); CHECK(client.notify({}).status == lwm2m::Status::InvalidArgument);
    const auto initialReads = model.reads; const auto initialSends = peer.sent.size();
    auto stranger = server(); stranger.port = 5684; peer.inject(request(1, 122, 1), stranger); peer.inject({0x40, 1}); peer.inject({0x49, 1, 0, 1}); peer.inject({0x40, 1, 0, 1, 0xff}); peer.inject({0x40, 1, 0, 1, 0xff, 1});
    CHECK(client.poll()); CHECK(model.reads == initialReads); CHECK(peer.sent.size() >= initialSends);
    CHECK(client.updateRegistration(true)); CHECK(client.poll()); CHECK(client.registered()); CHECK(path(peer.sent.back()) == "/rd/unit-test"); CHECK(peer.sent.back().code == 2);
    CHECK(client.deregister()); CHECK(client.state() == lwm2m::State::Deregistering); CHECK(client.poll()); CHECK(client.state() == lwm2m::State::Stopped); CHECK(!client.registered());
    const auto stoppedSends = peer.sent.size(); CHECK(client.poll()); CHECK(peer.sent.size() == stoppedSends); CHECK(client.deregister()); CHECK(client.updateRegistration().status == lwm2m::Status::NotReady);
    CHECK(client.reset()); CHECK(peer.sent.size() == stoppedSends); CHECK(client.state() == lwm2m::State::Unconfigured);
}
void failuresAndCycles() {
    {
        Peer peer; peer.registrationCode = 131; lwm2m::Client client; CHECK(client.configure(peer, server(), config()));
        const auto result = client.poll(); CHECK(result.status == lwm2m::Status::ServerError); CHECK(result.coapCode == 131); CHECK(client.state() == lwm2m::State::Failed); CHECK(client.reset());
    }
    {
        Peer peer; peer.failSend = true; lwm2m::Client client; CHECK(client.configure(peer, server(), config())); CHECK(client.poll().status == lwm2m::Status::TransportError); CHECK(client.state() == lwm2m::State::Failed); CHECK(client.reset());
    }
    for (unsigned i = 0; i < 64; ++i) {
        Peer peer; lwm2m::Client client; Model model; auto list = resources(model); CHECK(client.configure(peer, server(), config(), list));
        if (i % 4 == 0) peer.answerRegistration = false;
        CHECK(client.poll());
        if (client.registered() && i % 4 == 1) { peer.answerUpdate = false; CHECK(client.updateRegistration(true)); CHECK(client.poll()); }
        if (client.registered() && i % 4 == 2) { peer.answerDeregister = false; CHECK(client.deregister()); }
        const auto sent = peer.sent.size(); CHECK(client.reset()); CHECK(peer.sent.size() == sent); CHECK(client.memoryUsage().usedBytes == 0);
    }
}
void duplicateAdmission() {
    Peer peer; lwm2m::Client client; Model model; auto list = resources(model); auto settings = config(); settings.duplicateCacheEntries = 2;
    CHECK(client.configure(peer, server(), settings, list)); CHECK(client.poll()); CHECK(client.registered());
    auto non = request(2, 300, 2); non[0] = static_cast<std::uint8_t>((non[0] & 0xcf) | 0x10);
    peer.inject(non); CHECK(client.poll()); CHECK(model.executes == 1);
    const auto sent = peer.sent.size(); peer.inject(non); CHECK(client.poll()); CHECK(model.executes == 1); CHECK(peer.sent.size() == sent);
    auto reply = exchange(client, peer, request(1, 301, 1)); CHECK(reply.code == 69);
    reply = exchange(client, peer, request(2, 302, 2)); CHECK(reply.code == 163); CHECK(model.executes == 1);
    non = request(2, 303, 2); non[0] = static_cast<std::uint8_t>((non[0] & 0xcf) | 0x10);
    const auto before = peer.sent.size(); peer.inject(non); CHECK(client.poll()); CHECK(model.executes == 1); CHECK(peer.sent.size() == before);
    reply = exchange(client, peer, request(1, 301, 1)); CHECK(reply.code == 69);
    CHECK(client.reset());
}
void budgetSweeps() {
    std::size_t allocationsRejected = 0, successfulSessions = 0;
    for (std::size_t limit = 8; limit < 80; ++limit) {
        Peer peer; lwm2m::Client client; Model model; auto list = resources(model); auto settings = config(); settings.maxAllocationBlocks = limit;
        const auto configured = client.configure(peer, server(), settings, list);
        if (!configured) { CHECK(configured.status == lwm2m::Status::NoMemory); ++allocationsRejected; continue; }
        auto result = client.poll();
        if (!result) { CHECK(result.status == lwm2m::Status::NoMemory); ++allocationsRejected; CHECK(client.reset()); continue; }
        CHECK(client.registered()); ++successfulSessions;
        peer.inject(request(1, 500, 1, {}, {{6, {}}})); result = client.poll();
        if (!result) { CHECK(result.status == lwm2m::Status::NoMemory); ++allocationsRejected; }
        else {
            CHECK(client.notify({10250, 0, 1})); CHECK(client.poll());
            peer.inject(request(3, 501, 5, raw("budget"), {}, {{12, {}}})); result = client.poll();
            if (!result) { CHECK(result.status == lwm2m::Status::NoMemory); ++allocationsRejected; }
        }
        CHECK(client.reset());
    }
    for (std::size_t limit = 8192; limit < 40000; limit += 511) {
        Peer peer; lwm2m::Client client; Model model; auto list = resources(model); auto settings = config();
        settings.duplicateCacheEntries = 8; settings.memoryBudgetBytes = limit;
        const auto configured = client.configure(peer, server(), settings, list);
        if (!configured) { CHECK(configured.status == lwm2m::Status::NoMemory); ++allocationsRejected; continue; }
        auto result = client.poll();
        if (!result) { CHECK(result.status == lwm2m::Status::NoMemory); ++allocationsRejected; }
        CHECK(client.reset());
    }
    CHECK(allocationsRejected > 10); CHECK(successfulSessions > 10);
}
} // namespace
int main() {
    validation(); session(); failuresAndCycles(); duplicateAdmission(); budgetSweeps();
    std::printf("LWM2M_CLIENT_OK checks=%zu cycles=64\n", checks);
}

#include <coap/Client.h>
#include <coap/Server.h>
#include <coap/UdpTransport.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
using namespace std::string_view_literals;
unsigned checks = 0;
void check(bool condition, unsigned line) {
    ++checks;
    if (!condition) {
        std::printf("COAP_FIRMWARE_FAILED line=%u checks=%u\n", line, checks);
        std::fflush(stdout);
        std::abort();
    }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)

coap::Endpoint endpoint(std::uint16_t port = 5683) {
    coap::Endpoint value;
    value.address[0] = 127; value.address[3] = 1; value.port = port;
    return value;
}
class FakeRuntime final : public coap::Runtime {
public:
    std::uint64_t now{100};
    std::uint8_t entropy{1};
    std::uint64_t nowMs() noexcept override { return now; }
    bool random(coap::MutableBytes output) noexcept override {
        for (auto& value : output) value = entropy++;
        return true;
    }
};
class Wire final : public coap::DatagramTransport {
public:
    FakeRuntime& runtime;
    std::array<std::uint8_t, 1152> incoming{}, outgoing{};
    std::size_t incomingSize{0}, outgoingSize{0};
    coap::Endpoint source{endpoint()};
    bool autoReply{false};
    unsigned sends{0};
    explicit Wire(FakeRuntime& clock) : runtime(clock) {}
    coap::IoResult sendTo(coap::Bytes input, const coap::Endpoint&, std::uint32_t) noexcept override {
        if (input.size() > outgoing.size()) return {coap::Status::MessageTooLarge, 0};
        std::copy(input.begin(), input.end(), outgoing.begin());
        outgoingSize = input.size(); ++sends;
        if (autoReply) {
            coap::MessageView request;
            if (!coap::decodeMessage(input, request)) return {coap::Status::Malformed, 0};
            if (coap::isRequest(request.code)) {
                const coap::Message response{
                    request.type == coap::Type::Confirmable ? coap::Type::Acknowledgement : coap::Type::NonConfirmable,
                    coap::Code::Content, request.messageId, request.token, {}, coap::bytes("SDK binary\0reply"sv)};
                if (!coap::encodeMessage(response, incoming, incomingSize)) return {coap::Status::Malformed, 0};
            }
        }
        return {coap::Status::Ok, input.size()};
    }
    coap::IoResult receive(coap::MutableBytes output, coap::Endpoint& peer, std::uint32_t timeout) noexcept override {
        if (!incomingSize) { runtime.now += timeout; return {coap::Status::Timeout, 0}; }
        if (incomingSize > output.size()) { incomingSize = 0; return {coap::Status::MessageTooLarge, 0}; }
        const auto count = incomingSize;
        std::copy_n(incoming.begin(), count, output.begin());
        incomingSize = 0; peer = source;
        return {coap::Status::Ok, count};
    }
    void enqueue(const coap::Message& message) {
        CHECK(coap::encodeMessage(message, incoming, incomingSize));
    }
};
void codecContracts() {
    std::array<std::uint8_t, 256> encoded{};
    const std::array<std::uint8_t, 3> token{1, 0, 255};
    const std::array<coap::OptionView, 2> options{{{11, coap::bytes("sensor")}, {15, coap::bytes("x=1")}}};
    const coap::Message message{coap::Type::Confirmable, coap::Code::Post, 0x1234, token, options,
                               coap::bytes("binary\0payload"sv)};
    std::size_t used = 0;
    CHECK(coap::encodeMessage(message, encoded, used));
    CHECK(encoded[0] == 0x43 && encoded[1] == 2 && encoded[2] == 0x12 && encoded[3] == 0x34);
    coap::MessageView view;
    CHECK(coap::decodeMessage(coap::Bytes(encoded).first(used), view));
    CHECK(view.messageId == 0x1234 && view.optionCount == 2 && view.token.size() == token.size());
    CHECK(coap::text(view.payload) == "binary\0payload"sv);
    CHECK(coap::findOption(view, coap::OptionNumber::UriQuery) != nullptr);
    for (std::size_t capacity = 0; capacity < used; ++capacity) {
        std::array<std::uint8_t, 256> shortOutput{};
        std::size_t written = 99;
        CHECK(!coap::encodeMessage(message, coap::MutableBytes(shortOutput).first(capacity), written));
        CHECK(written == 0);
    }
    for (std::size_t size = 0; size < 4; ++size) {
        coap::MessageView untouched;
        untouched.messageId = 99;
        CHECK(!coap::decodeMessage(coap::Bytes(encoded).first(size), untouched));
        CHECK(untouched.messageId == 99);
    }
    const std::array<std::uint8_t, 5> badMarker{0x40, 1, 0, 1, 0xff};
    CHECK(!coap::decodeMessage(badMarker, view));
    coap::BlockOption block{123, true, 6}, decoded;
    std::array<std::uint8_t, 3> blockWire{};
    CHECK(coap::encodeBlock(block, blockWire, used));
    CHECK(coap::decodeBlock(coap::Bytes(blockWire).first(used), decoded));
    CHECK(decoded.number == 123 && decoded.more && decoded.blockSize() == 1024);
    std::printf("COAP_CODEC_SDK_OK checks=%u\n", checks);
}

void clientContracts() {
    FakeRuntime runtime;
    Wire wire(runtime); wire.autoReply = true;
    coap::Client client;
    CHECK(client.configure(wire, endpoint(), {}, runtime));
    coap::UriOptions uri;
    CHECK(uri.parse("/sensor/%CE%B1?unit=c&d=%2F"));
    CHECK(uri.options().size() == 4);
    coap::Request request; request.options = uri.options();
    coap::Response first;
    CHECK(client.request(request, first));
    CHECK(first.code() == coap::Code::Content && coap::text(first.payload()) == "SDK binary\0reply"sv);
    coap::Response moved(std::move(first));
    CHECK(first.payload().empty() && first.ownedBytes() == 0);
    CHECK(coap::text(moved.payload()) == "SDK binary\0reply"sv);
    request.type = coap::Type::NonConfirmable;
    CHECK(client.request(request, first));
    CHECK(first.code() == coap::Code::Content && coap::text(moved.payload()) == "SDK binary\0reply"sv);
    client.reset();
    CHECK(!client.ready() && coap::text(moved.payload()) == "SDK binary\0reply"sv);
    CHECK(client.request(request, first).status == coap::Status::NotReady);
    coap::ClientConfig external;
    external.framePlacement = grasp::Placement::RequireExternal;
    CHECK(client.configure(wire, endpoint(), external, runtime).status == coap::Status::NoMemory);
    CHECK(!client.ready());
    std::printf("COAP_CLIENT_SDK_OK checks=%u\n", checks);
}

void respond(const coap::Endpoint&, const coap::MessageView& request, coap::ResponseBuilder& reply, void* context) noexcept {
    ++*static_cast<unsigned*>(context);
    CHECK(request.code == coap::Code::Get);
    CHECK(reply.setContentFormat(static_cast<std::uint16_t>(coap::ContentFormat::Json)));
    std::array<std::uint8_t, 9> local{'{','"','v','"',':','1','2','3','}'};
    CHECK(reply.setPayload(local));
    std::fill(local.begin(), local.end(), 0); // Builder must own a copy.
}
void serverContracts() {
    FakeRuntime runtime;
    Wire wire(runtime);
    coap::Server server;
    coap::ServerConfig config; config.duplicateEntries = 2;
    CHECK(server.configure(wire, config, runtime));
    unsigned calls = 0;
    const std::array<std::uint8_t, 2> token{1, 2};
    coap::Message request{coap::Type::Confirmable, coap::Code::Get, 1234, token, {}, {}};
    wire.enqueue(request);
    CHECK(server.poll(respond, &calls));
    CHECK(calls == 1);
    coap::MessageView reply;
    CHECK(coap::decodeMessage(coap::Bytes(wire.outgoing).first(wire.outgoingSize), reply));
    CHECK(reply.type == coap::Type::Acknowledgement && reply.code == coap::Code::Content && reply.messageId == request.messageId);
    CHECK(coap::text(reply.payload) == "{\"v\":123}");
    const auto previous = wire.outgoing;
    const auto size = wire.outgoingSize;
    wire.enqueue(request); CHECK(server.poll(respond, &calls));
    CHECK(calls == 1 && wire.outgoingSize == size);
    CHECK(std::equal(previous.begin(), previous.begin() + size, wire.outgoing.begin()));
    request.type = coap::Type::NonConfirmable; ++request.messageId;
    wire.enqueue(request); CHECK(server.poll(respond, &calls));
    CHECK(calls == 2);
    wire.enqueue(request); CHECK(server.poll(respond, &calls));
    CHECK(calls == 2);
    ++request.messageId;
    wire.enqueue(request); CHECK(server.poll(respond, &calls));
    CHECK(calls == 2); // Full retained cache must not repeat application effects.
    CHECK(coap::decodeMessage(coap::Bytes(wire.outgoing).first(wire.outgoingSize), reply));
    CHECK(reply.code == coap::Code::ServiceUnavailable);
    runtime.now += config.exchangeLifetimeMs + 1;
    wire.enqueue(request); CHECK(server.poll(respond, &calls));
    CHECK(calls == 3);
    CHECK(server.poll(respond, &calls).status == coap::Status::Timeout);
    std::printf("COAP_SERVER_SDK_OK checks=%u\n", checks);
}

void portContracts() {
    coap::UdpTransport transport;
    std::array<std::uint8_t, 32> input{};
    coap::Endpoint peer;
    CHECK(transport.receive(input, peer, 0).status == coap::Status::NotReady);
    CHECK(transport.sendTo(input, endpoint(), 0).status == coap::Status::NotReady);
    coap::UdpOptions invalid;
    invalid.family = static_cast<coap::AddressFamily>(99);
    CHECK(transport.open(invalid).status == coap::Status::InvalidArgument);
    CHECK(!transport.isOpen());
    CHECK(coap::systemRuntime().random(input));
    const auto first = coap::systemRuntime().nowMs();
    vTaskDelay(pdMS_TO_TICKS(10));
    CHECK(coap::systemRuntime().nowMs() >= first);
    std::printf("COAP_PORT_GUARDS_OK checks=%u\n", checks);
}
} // namespace

extern "C" void app_main() {
    codecContracts(); clientContracts(); serverContracts(); portContracts();
    const auto before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for (unsigned cycle = 0; cycle < 20; ++cycle) {
        clientContracts(); serverContracts();
        CHECK(heap_caps_check_integrity_all(true));
    }
    const auto after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    CHECK(before == after);
    std::printf("COAP_FIRMWARE_DONE checks=%u heap_before=%u heap_after=%u stack_free=%u\n", checks,
                static_cast<unsigned>(before), static_cast<unsigned>(after),
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    std::fflush(stdout);
}

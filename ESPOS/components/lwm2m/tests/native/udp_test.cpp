#include <lwm2m/UdpTransport.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) {
        std::fprintf(stderr, "LWM2M_UDP_FAILED line=%u checks=%u\n", line, checks);
        std::abort();
    }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)

void datagrams(lwm2m::AddressFamily family) {
    lwm2m::UdpOptions options;
    options.family = family;
    options.bindHost = family == lwm2m::AddressFamily::IPv4 ? "127.0.0.1" : "::1";
    lwm2m::UdpTransport server, client;
    auto result = server.open(options);
    if (!result && family == lwm2m::AddressFamily::IPv6) {
        std::puts("LWM2M_UDP_IPV6_SKIP host has no IPv6 loopback");
        return;
    }
    CHECK(result);
    CHECK(client.open(options));
    CHECK(server.isOpen() && client.isOpen() && !server.isSecure());
    lwm2m::Endpoint destination, sender, resolved;
    CHECK(server.localEndpoint(destination));
    CHECK(client.localEndpoint(sender));
    CHECK(destination.valid() && sender.valid() && destination.port != sender.port);
    CHECK(client.resolve(options.bindHost, destination.port, resolved));
    CHECK(resolved == destination);
    CHECK(client.resolve(options.bindHost, 0, resolved).status == lwm2m::Status::InvalidArgument);
    CHECK(client.resolve(std::string_view("bad\0host", 8), 1234, resolved).status == lwm2m::Status::InvalidArgument);
    std::array<std::uint8_t, 32> output{};
    lwm2m::Endpoint peer;
    CHECK(server.receive(output, peer, 0).status == lwm2m::Status::Timeout);
    const std::array<std::uint8_t, 7> input{0, 128, 255, 0, 13, 10, 42};
    auto sent = client.sendTo(input, destination, 1000);
    CHECK(sent && sent.count == input.size());
    auto received = server.receive(output, peer, 1000);
    CHECK(received && received.count == input.size() && peer == sender);
    CHECK(std::equal(input.begin(), input.end(), output.begin()));
    sent = server.sendTo(lwm2m::Bytes(output).first(received.count), peer, 1000);
    CHECK(sent && sent.count == input.size());
    received = client.receive(output, peer, 1000);
    CHECK(received && received.count == input.size() && peer == destination);

    // A zero-byte UDP datagram is data, not stream EOF. Datagram boundaries
    // survive zero length, truncation and the following complete packet.
    sent = client.sendTo({}, destination, 1000);
    CHECK(sent && sent.count == 0);
    received = server.receive(output, peer, 1000);
    CHECK(received && received.count == 0 && peer == sender);
    CHECK(client.sendTo(input, destination, 1000));
    std::array<std::uint8_t, 2> tiny{};
    received = server.receive(tiny, peer, 1000);
    CHECK(received.status == lwm2m::Status::MessageTooLarge && received.count == 0);
    CHECK(server.receive(output, peer, 0).status == lwm2m::Status::Timeout);
    CHECK(client.sendTo(input, destination, 1000));
    received = server.receive(output, peer, 1000);
    CHECK(received && received.count == input.size());
    CHECK(std::equal(input.begin(), input.end(), output.begin()));

    auto invalid = destination;
    invalid.port = 0;
    CHECK(client.sendTo(input, invalid, 1).status == lwm2m::Status::InvalidArgument);
    invalid = destination;
    invalid.family = family == lwm2m::AddressFamily::IPv4 ? lwm2m::AddressFamily::IPv6 : lwm2m::AddressFamily::IPv4;
    CHECK(client.sendTo(input, invalid, 1).status == lwm2m::Status::InvalidArgument);
    const auto start = std::chrono::steady_clock::now();
    CHECK(server.receive(output, peer, 10).status == lwm2m::Status::Timeout);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    server.close(); client.close();
    CHECK(!server.isOpen() && !client.isOpen());
    CHECK(server.receive(output, peer, 0).status == lwm2m::Status::NotReady);
    CHECK(server.sendTo(input, destination, 0).status == lwm2m::Status::NotReady);
    CHECK(!server.localEndpoint(peer));
    CHECK(client.open(options));
    client.close();
}
} // namespace

int main() {
    lwm2m::UdpTransport transport;
    lwm2m::UdpOptions invalid;
    invalid.family = static_cast<lwm2m::AddressFamily>(99);
    CHECK(transport.open(invalid).status == lwm2m::Status::InvalidArgument);
    CHECK(!transport.isOpen());
    invalid = {};
    invalid.bindHost = "not-a-numeric-interface";
    CHECK(!transport.open(invalid));
    CHECK(!transport.isOpen());
    datagrams(lwm2m::AddressFamily::IPv4);
    datagrams(lwm2m::AddressFamily::IPv6);
    std::printf("LWM2M_UDP_OK checks=%u\n", checks);
}

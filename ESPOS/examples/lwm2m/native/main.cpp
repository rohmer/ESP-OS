#include "../common/CounterModel.h"
#include <lwm2m/UdpTransport.h>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <string_view>

namespace {
bool number(std::string_view text, unsigned& result) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}
int failure(const char* operation, lwm2m::Result result) {
    std::fprintf(stderr, "%s: status=%u code=%u %s\n", operation,
        static_cast<unsigned>(result.status), result.coapCode, result.message);
    return 1;
}
}

int main(int argc, char** argv) {
    if (argc < 4 || argc > 5) {
        std::fprintf(stderr, "Usage: lwm2m_example HOST PORT ENDPOINT [SECONDS=10]\n"
            "Explicit NoSec demonstration for an isolated test server.\n");
        return 2;
    }
    unsigned port = 0, seconds = 10;
    if (!number(argv[2], port) || port == 0 || port > 65535 ||
        (argc == 5 && (!number(argv[4], seconds) || seconds == 0 || seconds > 3600))) return 2;
    char serverUri[512];
    const auto count = std::snprintf(serverUri, sizeof(serverUri), "coap://%s%s%s:%u",
        std::string_view(argv[1]).find(':') != std::string_view::npos ? "[" : "", argv[1],
        std::string_view(argv[1]).find(':') != std::string_view::npos ? "]" : "", port);
    if (count < 0 || static_cast<std::size_t>(count) >= sizeof(serverUri)) return 2;
    lwm2m::UdpTransport transport;
    lwm2m::UdpOptions udp;
    if (std::string_view(argv[1]).find(':') != std::string_view::npos) udp.family = lwm2m::AddressFamily::IPv6;
    auto result = transport.open(udp);
    if (!result) return failure("open", result);
    lwm2m::Endpoint server;
    result = transport.resolve(argv[1], static_cast<std::uint16_t>(port), server);
    if (!result) return failure("resolve", result);
    CounterModel model;
    const auto resources = model.resources();
    lwm2m::Config config;
    config.endpointName = argv[3];
    config.serverUri = serverUri;
    config.allowInsecure = true; // Explicitly enable NoSec for this example.
    config.duplicateCacheEntries = 32;
    config.memoryBudgetBytes = 128 * 1024;
    lwm2m::Client client; // Destroyed before model, transport and their data.
    result = client.configure(transport, server, config, resources);
    if (!result) return failure("configure", result);
    bool registered = false, updated = false;
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < std::chrono::seconds(seconds)) {
        result = client.poll(20);
        if (!result && result.status != lwm2m::Status::Timeout) return failure("poll", result);
        if (client.registered()) {
            if (!registered) {
                registered = true;
                std::printf("LWM2M_REGISTERED endpoint=%s\n", argv[3]);
                std::fflush(stdout);
            }
            result = model.flushNotifications(client);
            if (!result) return failure("notify", result);
            if (!updated && std::chrono::steady_clock::now() - start >= std::chrono::seconds(1)) {
                result = client.updateRegistration();
                if (!result) return failure("update", result);
                updated = true;
            }
        }
        if (client.state() == lwm2m::State::Failed) return failure("session", client.lastResult());
    }
    if (!registered) return failure("registration", lwm2m::Result::failure(lwm2m::Status::Timeout, "not acknowledged"));
    result = client.deregister();
    if (!result) return failure("deregister", result);
    const auto stopAt = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (client.state() != lwm2m::State::Stopped && std::chrono::steady_clock::now() < stopAt) {
        result = client.poll(20);
        if (!result && result.status != lwm2m::Status::Timeout) return failure("deregister poll", result);
    }
    if (client.state() != lwm2m::State::Stopped) return failure("deregister", lwm2m::Result::failure(lwm2m::Status::Timeout, "not acknowledged"));
    const auto usage = client.memoryUsage();
    result = client.reset();
    if (!result) return failure("reset", result);
    std::printf("LWM2M_EXAMPLE_OK counter=%lld executions=%u peak_bytes=%zu peak_blocks=%zu\n",
        static_cast<long long>(model.counter), model.executeCount, usage.peakBytes, usage.peakBlocks);
    return 0;
}

#include "../common/CounterModel.h"
#include "../common/ExampleCredentials.h"
#include <lwm2m/DtlsTransport.h>
#include <lwm2m/FileProvisioningStore.h>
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
    std::fprintf(stderr, "LWM2M_SECURE_ERROR operation=%s status=%u coap=%u %s\n", operation,
        static_cast<unsigned>(result.status), result.coapCode, result.message);
    return 1;
}
int usage() {
    std::fprintf(stderr,
        "Usage:\n"
        "  lwm2m_secure_example psk HOST PORT ENDPOINT CREDENTIAL_FILE SECONDS\n"
        "  lwm2m_secure_example bootstrap HOST PORT ENDPOINT CREDENTIAL_FILE STORE_FILE SECONDS\n"
        "  lwm2m_secure_example resume ENDPOINT STORE_FILE SECONDS\n"
        "Credentials stay in the input file; they are never command-line values.\n");
    return 2;
}
}

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const auto mode = std::string_view(argv[1]);
    const bool bootstrap = mode == "bootstrap", resume = mode == "resume", psk = mode == "psk";
    if ((!psk && !bootstrap && !resume) || (psk && argc != 7) ||
        (bootstrap && argc != 8) || (resume && argc != 5)) return usage();
    unsigned seconds = 0, port = 0;
    if (!number(argv[argc - 1], seconds) || !seconds || seconds > 3600) return usage();
    const char* endpointName = argv[resume ? 2 : 4];
    if (!resume && (!number(argv[3], port) || !port || port > 65535)) return usage();
    ExampleCredentials credentials;
    if (!resume && !credentials.load(argv[5])) {
        std::fprintf(stderr, "Invalid or inaccessible credential file\n");
        return 2;
    }
    lwm2m::FileProvisioningStore store;
    if (bootstrap || resume) {
        const auto result = store.open(argv[resume ? 3 : 6]);
        if (!result) return failure("open store", result);
    }
    lwm2m::UdpOptions udp;
    if (!resume && std::string_view(argv[2]).find(':') != std::string_view::npos) udp.family = lwm2m::AddressFamily::IPv6;
    if (resume) {
        lwm2m::ProvisionedServer saved;
        const auto result = store.load(saved);
        if (!result) return failure("load store", result); // No automatic bootstrap fallback.
        if (saved.uri().starts_with("coaps://[")) udp.family = lwm2m::AddressFamily::IPv6;
    }
    lwm2m::UdpTransport raw;
    auto result = raw.open(udp);
    if (!result) return failure("open UDP", result);
    lwm2m::DtlsTransport transport;
    result = transport.configure(raw);
    if (!result) return failure("configure DTLS", result);
    CounterModel model;
    const auto resources = model.resources();
    lwm2m::Config config;
    config.endpointName = endpointName;
    config.memoryBudgetBytes = 128 * 1024;
    config.duplicateCacheEntries = 32;
    config.handshakeTimeoutMs = 3000;
    config.bootstrapTimeoutMs = 20000;
    char uri[512]{};
    lwm2m::Endpoint peer;
    if (!resume) {
        const bool ipv6 = udp.family == lwm2m::AddressFamily::IPv6;
        const auto size = std::snprintf(uri, sizeof(uri), "coaps://%s%s%s:%u", ipv6 ? "[" : "", argv[2], ipv6 ? "]" : "", port);
        if (size < 0 || static_cast<std::size_t>(size) >= sizeof(uri)) return usage();
        config.serverUri = uri;
        config.security = credentials.security();
        result = raw.resolve(argv[2], static_cast<std::uint16_t>(port), peer);
        if (!result) return failure("resolve", result);
    }
    lwm2m::Client client;
    if (resume) result = client.restore(transport, config, store, resources);
    else if (bootstrap) result = client.configureBootstrap(transport, peer, config, store, resources);
    else result = client.configure(transport, peer, config, resources);
    if (!result) return failure("configure session", result);
    credentials.clear(); // The client and DTLS session now own their credential copies.
    config.security = {};
    using Clock = std::chrono::steady_clock;
    const auto registrationDeadline = Clock::now() + std::chrono::seconds(30);
    auto end = registrationDeadline;
    bool registered = false;
    while (Clock::now() < end) {
        result = client.poll(20);
        if (!result) return failure("poll", result);
        if (client.state() == lwm2m::State::Failed) return failure("session", client.lastResult());
        if (client.registered()) {
            if (!registered) {
                registered = true;
                end = Clock::now() + std::chrono::seconds(seconds);
                std::printf("LWM2M_SECURE_REGISTERED mode=%s endpoint=%s\n", argv[1], endpointName);
                std::fflush(stdout);
            }
            result = model.flushNotifications(client);
            if (!result) return failure("notify", result);
        }
    }
    if (!registered) return failure("registration", lwm2m::Result::failure(lwm2m::Status::Timeout, "not acknowledged"));
    result = client.deregister();
    if (!result) return failure("deregister", result);
    const auto until = Clock::now() + std::chrono::seconds(3);
    while (client.state() != lwm2m::State::Stopped && Clock::now() < until) {
        result = client.poll(20);
        if (!result) return failure("deregister poll", result);
    }
    if (client.state() != lwm2m::State::Stopped) return failure("deregister", lwm2m::Result::failure(lwm2m::Status::Timeout, "not acknowledged"));
    const auto memory = client.memoryUsage();
    result = client.reset();
    if (!result) return failure("reset", result);
    transport.reset();
    std::printf("LWM2M_SECURE_EXAMPLE_OK mode=%s counter=%lld executions=%u peak_bytes=%zu\n",
        argv[1], static_cast<long long>(model.counter), model.executeCount, memory.peakBytes);
    return 0;
}

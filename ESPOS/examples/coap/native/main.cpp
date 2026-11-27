#include <Coap.h>
#include <coap/UdpTransport.h>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {
volatile std::sig_atomic_t stopping = 0;
void stop(int) { stopping = 1; }
bool check(coap::Result result, const char* operation) {
    if (result) return true;
    std::fprintf(stderr, "%s: %s (status %u)\n", operation, result.message, static_cast<unsigned>(result.status));
    return false;
}
bool portNumber(std::string_view text, std::uint16_t& port) {
    unsigned value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value == 0 || value > 65535) return false;
    port = static_cast<std::uint16_t>(value); return true;
}
bool pathEquals(const coap::MessageView& message, std::string_view expected) {
    std::size_t offset = 0;
    for (std::size_t i = 0; i < message.optionCount; ++i) {
        const auto& option = message.options[i];
        if (option.number != coap::optionNumber(coap::OptionNumber::UriPath)) continue;
        if (offset >= expected.size() || expected[offset++] != '/') return false;
        const auto segment = coap::text(option.value);
        if (expected.substr(offset, segment.size()) != segment) return false;
        offset += segment.size();
    }
    return offset == expected.size();
}
void handler(const coap::Endpoint&, const coap::MessageView& request, coap::ResponseBuilder& response, void*) noexcept {
    if (pathEquals(request, "/.well-known/core") && request.code == coap::Code::Get) {
        (void)response.setContentFormat(static_cast<std::uint16_t>(coap::ContentFormat::LinkFormat));
        (void)response.setPayload(coap::bytes("</hello>;ct=0,</echo>;ct=42"));
    } else if (pathEquals(request, "/hello") && request.code == coap::Code::Get) {
        (void)response.setContentFormat(static_cast<std::uint16_t>(coap::ContentFormat::TextPlain));
        (void)response.setPayload(coap::bytes("Hello from ESP-OS"));
    } else if (pathEquals(request, "/echo")) {
        response.setCode(request.code == coap::Code::Delete ? coap::Code::Deleted :
            (request.code == coap::Code::Get ? coap::Code::Content : coap::Code::Changed));
        if (request.code != coap::Code::Delete) {
            (void)response.setContentFormat(static_cast<std::uint16_t>(coap::ContentFormat::OctetStream));
            (void)response.setPayload(request.payload);
        }
    } else {
        response.setCode(pathEquals(request, "/hello") || pathEquals(request, "/.well-known/core") ?
            coap::Code::MethodNotAllowed : coap::Code::NotFound);
        (void)response.setPayload(coap::bytes("Resource not found"));
    }
    // Builder failures are sticky; Server caches a 5.00 reply on overflow.
}
} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string_view(argv[1]) == "server") {
        if (argc > 4) return 2;
        coap::UdpOptions options; options.bindHost = argc > 3 ? argv[3] : "127.0.0.1";
        options.bindPort = 5683;
        if (argc > 2 && !portNumber(argv[2], options.bindPort)) return 2;
        if (options.bindHost.find(':') != std::string_view::npos) options.family = coap::AddressFamily::IPv6;
        coap::UdpTransport transport;
        coap::Server server;
        coap::ServerConfig config;
        config.duplicateEntries = 16;
        if (!check(transport.open(options), "UDP bind") || !check(server.configure(transport, config), "server configure")) return 1;
        std::signal(SIGINT, stop); std::signal(SIGTERM, stop);
        std::printf("COAP_SERVER_READY %.*s:%u\n", static_cast<int>(options.bindHost.size()), options.bindHost.data(), options.bindPort);
        std::fflush(stdout);
        while (!stopping) {
            const auto result = server.poll(handler, nullptr, 100);
            if (result.status == coap::Status::Timeout || result.status == coap::Status::Malformed ||
                result.status == coap::Status::MessageTooLarge || result.status == coap::Status::ResourceLimit) continue;
            if (!check(result, "server poll")) return 1;
        }
        return 0;
    }
    if (argc < 6 || argc > 8 || std::string_view(argv[1]) != "client") {
        std::fprintf(stderr, "Usage:\n  coap_example server [PORT [BIND_IP]]\n"
                             "  coap_example client HOST PORT GET|POST|PUT|DELETE /PATH[?QUERY] [PAYLOAD [non]]\n");
        return 2;
    }
    std::uint16_t port = 0;
    if (!portNumber(argv[3], port)) return 2;
    const std::string_view method = argv[4];
    coap::Request request;
    if (method == "GET") request.method = coap::Code::Get;
    else if (method == "POST") request.method = coap::Code::Post;
    else if (method == "PUT") request.method = coap::Code::Put;
    else if (method == "DELETE") request.method = coap::Code::Delete;
    else return 2;
    if (argc == 8) {
        if (std::string_view(argv[7]) != "non") return 2;
        request.type = coap::Type::NonConfirmable;
    }
    coap::UdpTransport transport;
    coap::UdpOptions options;
    if (std::strchr(argv[2], ':')) options.family = coap::AddressFamily::IPv6;
    if (!check(transport.open(options), "UDP open")) return 1;
    coap::Endpoint peer;
    if (!check(transport.resolve(argv[2], port, peer), "resolve")) return 1;
    coap::UriOptions uri;
    if (!check(uri.parse(argv[5]), "URI")) return 1;
    request.options = uri.options();
    if (argc > 6) request.payload = coap::bytes(argv[6]);
    coap::Client client;
    coap::ClientConfig config;
    config.responseTimeoutMs = 15000; // Application deadline; initial retry defaults retained.
    if (!check(client.configure(transport, peer, config), "client configure")) return 1;
    coap::Response response;
    if (!check(client.request(request, response), "request")) return 1;
    std::printf("%u.%02u\n", coap::codeClass(response.code()), coap::codeDetail(response.code()));
    if (!response.payload().empty()) (void)std::fwrite(response.payload().data(), 1, response.payload().size(), stdout);
    std::putchar('\n');
    // Acknowledge retransmitted separate CON responses briefly before exiting.
    const auto until = coap::systemRuntime().nowMs() + 100;
    while (coap::systemRuntime().nowMs() < until) {
        const auto result = client.poll(25);
        if (!result && result.status != coap::Status::Timeout) break;
    }
    return coap::isSuccess(response.code()) ? 0 : 3;
}

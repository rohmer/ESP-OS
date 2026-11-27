#pragma once
#include "Codec.h"
#include "Runtime.h"
#include "Transport.h"
#include <Grasp.h>

namespace coap {
struct ClientConfig {
    std::size_t maxDatagramBytes{1152};
    std::size_t maxOptions{32};
    std::uint32_t ackTimeoutMs{2000};
    std::uint16_t ackRandomFactorPermille{1500};
    std::uint8_t maxRetransmit{4};
    std::uint32_t responseTimeoutMs{247000};
    std::uint32_t exchangeLifetimeMs{247000};
    grasp::Placement framePlacement{grasp::Placement::Internal};
    grasp::Placement responsePlacement{grasp::Placement::PreferExternal};
};
struct Request {
    Code method{Code::Get};
    Type type{Type::Confirmable};
    std::span<const OptionView> options{};
    Bytes payload{};
};

// Owns the complete datagram backing all views. Moving transfers that owner;
// moved-from views are cleared. A later request does not invalidate this reply.
class Response {
    friend struct ClientImpl;
    friend class Client;
    grasp::Buffer storage_;
    MessageView message_{};
public:
    Response() noexcept = default;
    Response(const Response&) = delete;
    Response& operator=(const Response&) = delete;
    Response(Response&& other) noexcept;
    Response& operator=(Response&& other) noexcept;
    [[nodiscard]] const MessageView& message() const noexcept { return message_; }
    [[nodiscard]] Bytes payload() const noexcept { return message_.payload; }
    [[nodiscard]] Code code() const noexcept { return message_.code; }
    [[nodiscard]] std::size_t ownedBytes() const noexcept { return storage_.size(); }
};

// Caller-owned convenience for relative URI paths/queries. Percent decoding is
// performed separately for each segment, so %2F never becomes a path separator.
// No host/scheme/fragment parsing: resolve the destination using the transport.
class UriOptions {
    std::array<std::uint8_t, 1024> storage_{};
    std::array<OptionView, 32> options_{};
    std::size_t count_{0}, used_{0};
public:
    UriOptions() noexcept = default;
    UriOptions(const UriOptions&) = delete;
    UriOptions& operator=(const UriOptions&) = delete;
    [[nodiscard]] Result parse(std::string_view relativeUri) noexcept;
    [[nodiscard]] std::span<const OptionView> options() const noexcept { return {options_.data(), count_}; }
};

struct ClientImpl;
// Synchronous unicast client, NSTART=1. One owner serializes every operation.
// Transport/runtime are borrowed and must outlive the client. The client does
// not close a shared datagram transport, reconnect, or create any worker tasks.
class Client {
    grasp::UniquePtr<ClientImpl> impl_;
public:
    Client() noexcept;
    ~Client() noexcept;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    [[nodiscard]] Result configure(DatagramTransport& transport, const Endpoint& peer,
        const ClientConfig& config = {}, Runtime& runtime = systemRuntime()) noexcept;
    [[nodiscard]] Result request(const Request& request, Response& response) noexcept;
    // Nonblocking by default; acknowledges duplicate old CON replies without
    // redelivering them. Call while idle when a separate reply was Confirmable.
    [[nodiscard]] Result poll(std::uint32_t timeoutMs = 0) noexcept;
    [[nodiscard]] bool ready() const noexcept;
    void reset() noexcept;
};
} // namespace coap

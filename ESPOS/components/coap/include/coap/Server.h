#pragma once
#include "Client.h"

namespace coap {
inline constexpr std::size_t MaximumDuplicateEntries = 64;
struct ServerConfig {
    std::size_t maxDatagramBytes{1152};
    std::size_t maxOptions{32};
    std::size_t duplicateEntries{8};
    std::uint32_t exchangeLifetimeMs{247000};
    std::uint32_t sendTimeoutMs{2000};
    grasp::Placement framePlacement{grasp::Placement::Internal};
    grasp::Placement cachePlacement{grasp::Placement::PreferExternal};
};
// Copies option/payload bytes immediately into bounded server-owned scratch
// storage. A handler may safely supply stack-local values. Add options in
// nondecreasing numeric order; errors are sticky and become a 5.00 response.
class ResponseBuilder {
    friend struct ServerImpl;
    MutableBytes storage_;
    std::array<OptionView, 32> options_{};
    std::size_t count_{0}, used_{0};
    Bytes payload_{};
    Code code_{Code::Content};
    Result result_{};
    explicit ResponseBuilder(MutableBytes storage, Code initial) noexcept : storage_(storage), code_(initial) {}
public:
    void setCode(Code code) noexcept { code_ = code; }
    [[nodiscard]] Result addOption(std::uint16_t number, Bytes value) noexcept;
    [[nodiscard]] Result setContentFormat(std::uint16_t format) noexcept;
    [[nodiscard]] Result setPayload(Bytes value) noexcept;
    [[nodiscard]] Result result() const noexcept { return result_; }
};
using RequestHandler = void (*)(const Endpoint& peer, const MessageView& request,
    ResponseBuilder& response, void* context) noexcept;

struct ServerImpl;
// Synchronous origin server. CON requests receive piggybacked ACK responses;
// NON requests receive NON responses. The handler must finish promptly rather
// than defer work: separate server responses/Observe/blockwise/proxying are not
// provided by this profile. poll replays cached replies and never invokes a
// handler twice for a retained peer+MID. Full cache returns 5.03 without effects.
class Server {
    grasp::UniquePtr<ServerImpl> impl_;
public:
    Server() noexcept;
    ~Server() noexcept;
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    [[nodiscard]] Result configure(DatagramTransport& transport, const ServerConfig& config = {},
        Runtime& runtime = systemRuntime()) noexcept;
    [[nodiscard]] Result poll(RequestHandler handler, void* context = nullptr, std::uint32_t timeoutMs = 0) noexcept;
    [[nodiscard]] bool ready() const noexcept;
    // Clears duplicate protection. Do not reset/reconfigure an active endpoint
    // inside its exchange lifetime unless application operations are idempotent.
    void reset() noexcept;
};
} // namespace coap

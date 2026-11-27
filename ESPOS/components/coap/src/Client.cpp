#include "coap/Client.h"
#include "internal/SessionInternal.h"
#include <algorithm>
#include <cstring>
#include <utility>

namespace coap {
Response::Response(Response&& other) noexcept { *this = std::move(other); }
Response& Response::operator=(Response&& other) noexcept {
    if (this == &other) return *this;
    storage_ = std::move(other.storage_);
    message_ = other.message_;
    other.message_ = {};
    return *this;
}

Result UriOptions::parse(std::string_view uri) noexcept {
    count_ = used_ = 0;
    const auto invalid = [&](const char* why) { count_ = used_ = 0; return Result::failure(Status::InvalidArgument, why); };
    if (uri.find('#') != std::string_view::npos || uri.find("://") != std::string_view::npos ||
        (!uri.empty() && uri.front() != '/' && uri.front() != '?'))
        return invalid("expected a relative URI path/query without scheme or fragment");
    const auto question = uri.find('?');
    auto path = uri.substr(0, question);
    if (!path.empty()) path.remove_prefix(1);
    const auto add = [&](std::uint16_t number, std::string_view value) -> bool {
        if (count_ == options_.size()) return false;
        const auto start = used_;
        const auto hex = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (used_ == storage_.size()) return false;
            unsigned byte = static_cast<unsigned char>(value[i]);
            if (value[i] == '%') {
                if (i + 2 >= value.size()) return false;
                const auto high = hex(value[i + 1]), low = hex(value[i + 2]);
                if (high < 0 || low < 0) return false;
                byte = static_cast<unsigned>((high << 4) | low);
                i += 2;
            }
            storage_[used_++] = static_cast<std::uint8_t>(byte);
        }
        if (used_ - start > 255) return false;
        options_[count_++] = {number, Bytes(storage_.data() + start, used_ - start)};
        return true;
    };
    const auto split = [&](std::uint16_t number, std::string_view values, char separator) -> bool {
        for (;;) {
            const auto end = values.find(separator);
            if (!add(number, values.substr(0, end))) return false;
            if (end == std::string_view::npos) return true;
            values.remove_prefix(end + 1);
        }
    };
    if (!path.empty() && !split(11, path, '/')) return invalid("invalid or oversized URI path");
    if (question != std::string_view::npos && !split(15, uri.substr(question + 1), '&'))
        return invalid("invalid or oversized URI query");
    return Result::success();
}

struct ClientImpl {
    DatagramTransport* transport{nullptr};
    Runtime* runtime{nullptr};
    Endpoint peer;
    ClientConfig config;
    grasp::Buffer tx, rx;
    std::size_t lastReceiveBytes{0};
    internal::MessageIds ids;
    bool active{false};
    struct OldResponse { std::uint16_t mid{0}; std::uint64_t expires{0}; bool used{false}; };
    std::array<OldResponse, 16> completed;

    bool old(std::uint16_t mid) const noexcept {
        const auto now = runtime->nowMs();
        for (const auto& item : completed) if (item.used && item.mid == mid && now < item.expires) return true;
        return false;
    }
    void remember(std::uint16_t mid) noexcept {
        const auto now = runtime->nowMs();
        for (auto& item : completed) if (!item.used || now >= item.expires) {
            item = {mid, internal::deadline(now, config.exchangeLifetimeMs), true}; return;
        }
        // Never evict live duplicate ACK information. New responses are still
        // returned; a subsequent unknown old CON is reset instead of delivered.
    }
    Result empty(Type type, std::uint16_t mid, std::uint32_t timeout) noexcept {
        return internal::control(*transport, peer, type, mid, timeout);
    }
    Result receive(MessageView& message, Endpoint& source, std::uint32_t timeout, std::uint64_t until) noexcept {
        const auto input = transport->receive({rx.data<std::uint8_t>(), rx.size()}, source, timeout);
        if (input.status != Status::Ok) return Result::failure(input.status, "CoAP datagram receive failed");
        if (input.count > rx.size()) return Result::failure(Status::TransportError, "invalid datagram receive count");
        lastReceiveBytes = input.count;
        const Bytes packet(rx.data<std::uint8_t>(), input.count);
        const auto result = decodeMessage(packet, message, internal::limits(config.maxDatagramBytes, config.maxOptions, false));
        if (!result && source == peer) {
            std::uint16_t mid = 0;
            if (internal::recoverableCon(packet, mid)) {
                const auto reset = empty(Type::Reset, mid, internal::left(runtime->nowMs(), until));
                if (!reset) return reset;
            }
        }
        return result;
    }
};

Client::Client() noexcept : impl_(grasp::makeUnique<ClientImpl>(grasp::Placement::Internal)) {}
Client::~Client() noexcept = default;
bool Client::ready() const noexcept { return impl_ && impl_->transport && impl_->runtime; }
void Client::reset() noexcept {
    if (!impl_ || impl_->active) return;
    impl_->transport = nullptr;
    impl_->tx.reset(); impl_->rx.reset();
    for (auto& item : impl_->completed) item = {};
}
Result Client::configure(DatagramTransport& transport, const Endpoint& peer,
    const ClientConfig& config, Runtime& runtime) noexcept {
    if (!impl_) return Result::failure(Status::NoMemory, "CoAP client allocation failed");
    if (impl_->active) return Result::failure(Status::Busy, "CoAP request already active");
    if (!peer.valid() || peer.multicast() || config.maxDatagramBytes < 12 || config.maxDatagramBytes > MaximumDatagramBytes ||
        !config.maxOptions || config.maxOptions > 32 || !config.ackTimeoutMs || config.ackTimeoutMs > 60000 ||
        config.ackRandomFactorPermille < 1000 || config.ackRandomFactorPermille > 4000 || config.maxRetransmit > 8 ||
        !config.responseTimeoutMs || config.exchangeLifetimeMs < config.responseTimeoutMs)
        return Result::failure(Status::InvalidArgument, "invalid CoAP client endpoint or bounds");
    const auto maxWait = static_cast<std::uint64_t>(config.ackTimeoutMs) * ((1u << (config.maxRetransmit + 1)) - 1u) *
        config.ackRandomFactorPermille / 1000;
    if (config.exchangeLifetimeMs < maxWait)
        return Result::failure(Status::InvalidArgument, "CoAP exchange lifetime is shorter than retransmit wait");
    grasp::Buffer tx(config.maxDatagramBytes, config.framePlacement), rx(config.maxDatagramBytes, config.framePlacement);
    if (!tx.data() || !rx.data()) return Result::failure(Status::NoMemory, "CoAP frame buffer allocation failed");
    // MID leases survive reset/reconfiguration, so reconnecting one endpoint
    // cannot accidentally reuse a live identifier. The injected clock must
    // remain the same monotonic time domain for this client's lifetime.
    if (impl_->runtime && impl_->runtime != &runtime)
        return Result::failure(Status::InvalidArgument, "cannot replace CoAP runtime time domain");
    if (impl_->transport && !(impl_->peer == peer)) for (auto& item : impl_->completed) item = {};
    impl_->tx = std::move(tx); impl_->rx = std::move(rx);
    impl_->transport = &transport; impl_->peer = peer; impl_->runtime = &runtime; impl_->config = config;
    return Result::success();
}

Result Client::request(const Request& request, Response& output) noexcept {
    if (!ready()) return Result::failure(impl_ ? Status::NotReady : Status::NoMemory, "CoAP client is not configured");
    auto& state = *impl_;
    if (state.active) return Result::failure(Status::Busy, "CoAP request already active");
    if (static_cast<unsigned>(request.method) < 1 || static_cast<unsigned>(request.method) > 4 ||
        (request.type != Type::Confirmable && request.type != Type::NonConfirmable))
        return Result::failure(Status::InvalidArgument, "CoAP request requires GET/POST/PUT/DELETE and CON/NON");
    for (const auto& option : request.options) if (internal::unsupportedRequestOption(option.number))
        return Result::failure(Status::Unsupported, "Observe, blockwise and proxy requests are outside this CoAP profile");
    struct ActiveGuard { bool& flag; ~ActiveGuard() { flag = false; } } guard{state.active};
    state.active = true;
    std::uint16_t mid = 0;
    auto result = state.ids.next(*state.runtime, state.config.exchangeLifetimeMs, mid);
    if (!result) return result;
    std::array<std::uint8_t, 8> token{};
    std::array<std::uint8_t, 4> jitter{};
    if (!state.runtime->random(token) || !state.runtime->random(jitter))
        return Result::failure(Status::NotReady, "CoAP token/timer randomness unavailable");
    const auto random = (static_cast<std::uint32_t>(jitter[0]) << 24) | (static_cast<std::uint32_t>(jitter[1]) << 16) |
        (static_cast<std::uint32_t>(jitter[2]) << 8) | jitter[3];
    const auto spread = static_cast<std::uint64_t>(state.config.ackTimeoutMs) * (state.config.ackRandomFactorPermille - 1000) / 1000;
    std::uint64_t interval = state.config.ackTimeoutMs + random % (spread + 1);
    const auto start = state.runtime->nowMs();
    const auto until = internal::deadline(start, state.config.responseTimeoutMs);
    auto retryAt = internal::deadline(start, interval);
    Message message{request.type, request.method, mid, token, request.options, request.payload};
    std::size_t packetSize = 0;
    result = encodeMessage(message, {state.tx.data<std::uint8_t>(), state.tx.size()}, packetSize,
        internal::limits(state.config.maxDatagramBytes, state.config.maxOptions));
    if (!result) return result;
    result = internal::send(*state.transport, {state.tx.data<std::uint8_t>(), packetSize}, state.peer,
        internal::left(start, until));
    if (!result) return result;
    unsigned retransmits = 0;
    bool acknowledged = request.type == Type::NonConfirmable;
    for (;;) {
        const auto now = state.runtime->nowMs();
        if (now >= until) return Result::failure(Status::Timeout, "CoAP response deadline expired");
        if (!acknowledged && now >= retryAt) {
            if (retransmits == state.config.maxRetransmit)
                return Result::failure(Status::Timeout, "CoAP retransmission limit reached");
            result = internal::send(*state.transport, {state.tx.data<std::uint8_t>(), packetSize}, state.peer,
                internal::left(now, until));
            if (!result) return result;
            ++retransmits;
            interval *= 2;
            retryAt = internal::deadline(state.runtime->nowMs(), interval);
            continue;
        }
        const auto next = acknowledged ? until : std::min(until, retryAt);
        Endpoint source;
        MessageView response;
        result = state.receive(response, source, internal::left(now, next), until);
        if (!result) {
            if (result.status == Status::Timeout || result.status == Status::Malformed || result.status == Status::MessageTooLarge ||
                result.status == Status::ResourceLimit) continue;
            return result;
        }
        if (state.runtime->nowMs() >= until) return Result::failure(Status::Timeout, "CoAP response deadline expired");
        if (!(source == state.peer)) continue;
        if (response.type == Type::Reset) {
            if (response.messageId == mid) return Result::failure(Status::Reset, "CoAP peer reset the request");
            continue;
        }
        if (response.type == Type::Acknowledgement) {
            if (response.messageId != mid) continue;
            if (request.type == Type::Confirmable) acknowledged = true;
            if (response.code == Code::Empty) { acknowledged = true; continue; }
            if (request.type != Type::Confirmable || !internal::sameToken(response.token, token)) continue;
        } else {
            if (response.type == Type::Confirmable && state.old(response.messageId)) {
                result = state.empty(Type::Acknowledgement, response.messageId, internal::left(state.runtime->nowMs(), until));
                if (!result) return result;
                continue;
            }
            if (!isResponse(response.code) || !internal::sameToken(response.token, token)) {
                if (response.type == Type::Confirmable) {
                    result = state.empty(Type::Reset, response.messageId, internal::left(state.runtime->nowMs(), until));
                    if (!result) return result;
                }
                continue;
            }
        }
        if (!isResponse(response.code)) continue;
        std::uint16_t unknown = 0;
        bool unsupported = unrecognizedCriticalOption(response, unknown) || codeClass(response.code) == 3;
        for (std::size_t i = 0; i < response.optionCount; ++i)
            unsupported |= internal::blockOption(response.options[i].number) || response.options[i].number == 6;
        if (unsupported) {
            if (response.type == Type::Confirmable) {
                result = state.empty(Type::Reset, response.messageId, internal::left(state.runtime->nowMs(), until));
                if (!result) return result;
            }
            return Result::failure(Status::Unsupported, "unrecognized critical or unsupported response option");
        }
        // Preserve owned response storage even if the caller subsequently polls
        // this client or moves the response elsewhere.
        grasp::Buffer owned(state.lastReceiveBytes, state.config.responsePlacement);
        if (!owned.data()) return Result::failure(Status::NoMemory, "CoAP response ownership allocation failed");
        std::memcpy(owned.data(), state.rx.data(), state.lastReceiveBytes);
        Response completed;
        completed.storage_ = std::move(owned);
        result = decodeMessage({completed.storage_.data<std::uint8_t>(), completed.storage_.size()}, completed.message_,
            internal::limits(state.config.maxDatagramBytes, state.config.maxOptions, false));
        if (!result) return result;
        std::size_t accepted = 0;
        std::uint16_t previous = 0;
        for (std::size_t i = 0; i < completed.message_.optionCount; ++i) {
            const auto option = completed.message_.options[i];
            const bool repeated = i && option.number == previous && !optionRepeatable(option.number);
            previous = option.number;
            if (!repeated && optionValueValid(option)) completed.message_.options[accepted++] = option;
        }
        completed.message_.optionCount = accepted;
        if (response.type == Type::Confirmable) {
            result = state.empty(Type::Acknowledgement, response.messageId, internal::left(state.runtime->nowMs(), until));
            if (!result) return result;
            state.remember(response.messageId);
        }
        output = std::move(completed);
        return Result::success();
    }
}

Result Client::poll(std::uint32_t timeoutMs) noexcept {
    if (!ready()) return Result::failure(impl_ ? Status::NotReady : Status::NoMemory, "CoAP client is not configured");
    auto& state = *impl_;
    if (state.active) return Result::failure(Status::Busy, "CoAP request already active");
    Endpoint source;
    MessageView message;
    const auto until = internal::deadline(state.runtime->nowMs(), timeoutMs);
    auto result = state.receive(message, source, timeoutMs, until);
    if (!result) return result;
    if (!(source == state.peer)) return Result::success();
    if (message.type == Type::Confirmable)
        return state.empty(state.old(message.messageId) ? Type::Acknowledgement : Type::Reset,
            message.messageId, internal::left(state.runtime->nowMs(), until));
    return Result::success();
}
} // namespace coap

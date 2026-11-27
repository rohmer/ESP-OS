#include "coap/Server.h"
#include "internal/SessionInternal.h"
#include <algorithm>
#include <cstring>
#include <utility>

namespace coap {
Result ResponseBuilder::addOption(std::uint16_t number, Bytes value) noexcept {
    if (!result_) return result_;
    if (count_ == options_.size() || value.size() > storage_.size() - used_ ||
        (count_ && number < options_[count_ - 1].number))
        return result_ = Result::failure(Status::ResourceLimit, "CoAP response option capacity/order exceeded");
    const auto start = used_;
    if (!value.empty()) std::memmove(storage_.data() + used_, value.data(), value.size());
    used_ += value.size();
    options_[count_++] = {number, Bytes(storage_.data() + start, value.size())};
    return result_;
}
Result ResponseBuilder::setContentFormat(std::uint16_t format) noexcept {
    std::array<std::uint8_t, 2> value{};
    std::size_t size = 0;
    const auto result = encodeUInt(format, value, size);
    if (!result) return result_ = result;
    return addOption(12, Bytes(value.data(), size));
}
Result ResponseBuilder::setPayload(Bytes value) noexcept {
    if (!result_) return result_;
    if (value.size() > storage_.size() - used_)
        return result_ = Result::failure(Status::ResourceLimit, "CoAP response payload capacity exceeded");
    const auto start = used_;
    if (!value.empty()) std::memmove(storage_.data() + used_, value.data(), value.size());
    used_ += value.size();
    payload_ = Bytes(storage_.data() + start, value.size());
    return result_;
}

struct ServerImpl {
    DatagramTransport* transport{nullptr};
    Runtime* runtime{nullptr};
    ServerConfig config;
    grasp::Buffer rx, tx, scratch;
    internal::MessageIds ids;
    bool active{false};
    struct Entry {
        Endpoint peer;
        std::uint16_t mid{0};
        Type requestType{Type::Confirmable};
        std::uint64_t expires{0};
        grasp::Buffer reply;
        std::size_t size{0};
        bool used{false};
    };
    std::array<Entry, MaximumDuplicateEntries> entries;

    Entry* cached(const Endpoint& peer, std::uint16_t mid) noexcept {
        const auto now = runtime->nowMs();
        for (auto& entry : entries) {
            if (entry.used && now >= entry.expires) entry = {};
            if (entry.used && entry.peer == peer && entry.mid == mid) return &entry;
        }
        return nullptr;
    }
    Entry* available() noexcept {
        const auto now = runtime->nowMs();
        for (std::size_t i = 0; i < config.duplicateEntries; ++i) {
            if (entries[i].used && now >= entries[i].expires) entries[i] = {};
            if (!entries[i].used) return &entries[i];
        }
        return nullptr;
    }
    Result reply(const Endpoint& peer, const MessageView& request, Code code, std::uint16_t responseMid) noexcept {
        const Message response{request.type == Type::Confirmable ? Type::Acknowledgement : Type::NonConfirmable,
            code, responseMid, request.token, {}, {}};
        std::size_t size = 0;
        const auto encoded = encodeMessage(response, {tx.data<std::uint8_t>(), tx.size()}, size,
            internal::limits(config.maxDatagramBytes, config.maxOptions));
        if (!encoded) return encoded;
        return internal::send(*transport, {tx.data<std::uint8_t>(), size}, peer, config.sendTimeoutMs);
    }
    Result poll(RequestHandler handler, void* context, std::uint32_t timeout) noexcept {
        Endpoint peer;
        const auto input = transport->receive({rx.data<std::uint8_t>(), rx.size()}, peer, timeout);
        if (input.status != Status::Ok) return Result::failure(input.status, "CoAP server datagram receive failed");
        if (input.count > rx.size()) return Result::failure(Status::TransportError, "invalid CoAP receive count");
        if (!peer.valid() || peer.multicast()) return Result::failure(Status::Unsupported, "CoAP profile requires a unicast peer");
        const Bytes packet(rx.data<std::uint8_t>(), input.count);
        MessageView request;
        auto result = decodeMessage(packet, request, internal::limits(config.maxDatagramBytes, config.maxOptions, false));
        if (!result) {
            std::uint16_t mid = 0;
            if (internal::recoverableCon(packet, mid)) {
                const auto reset = internal::control(*transport, peer, Type::Reset, mid, config.sendTimeoutMs);
                if (!reset) return reset;
            }
            return result;
        }
        // We originate no server CON replies, so an incoming ACK or Reset is
        // not associated with an outstanding server exchange.
        if (request.type == Type::Acknowledgement || request.type == Type::Reset) return Result::success();
        if (!isRequest(request.code)) {
            if (request.type == Type::Confirmable)
                return internal::control(*transport, peer, Type::Reset, request.messageId, config.sendTimeoutMs);
            return Result::success();
        }
        if (auto* previous = cached(peer, request.messageId)) {
            if (request.type == Type::Confirmable && previous->requestType == Type::Confirmable)
                return internal::send(*transport, {previous->reply.data<std::uint8_t>(), previous->size}, peer, config.sendTimeoutMs);
            return Result::success(); // A repeated NON never repeats its side effects.
        }
        std::uint16_t responseMid = request.messageId;
        if (request.type == Type::NonConfirmable) {
            result = ids.next(*runtime, config.exchangeLifetimeMs, responseMid);
            if (!result) return result;
        }
        auto* entry = available();
        if (!entry) return reply(peer, request, Code::ServiceUnavailable, responseMid);
        // Reserve all fallible owned response storage before calling user code.
        // If allocation fails, the handler has not performed any side effects.
        grasp::Buffer replyStorage(config.maxDatagramBytes, config.cachePlacement);
        if (!replyStorage.data()) return reply(peer, request, Code::ServiceUnavailable, responseMid);
        entry->peer = peer;
        entry->mid = request.messageId;
        entry->requestType = request.type;
        entry->expires = internal::deadline(runtime->nowMs(), config.exchangeLifetimeMs);
        entry->reply = std::move(replyStorage);
        entry->used = true;

        Code code = request.code == Code::Get ? Code::Content :
            (request.code == Code::Delete ? Code::Deleted : Code::Changed);
        std::uint16_t unknown = 0;
        bool rejectOption = unrecognizedCriticalOption(request, unknown), proxy = false;
        for (std::size_t i = 0; i < request.optionCount; ++i) {
            rejectOption |= internal::blockOption(request.options[i].number);
            proxy |= request.options[i].number == 35 || request.options[i].number == 39;
        }
        ResponseBuilder response({scratch.data<std::uint8_t>(), scratch.size()}, code);
        if (static_cast<unsigned>(request.code) > 4) response.setCode(Code::MethodNotAllowed);
        else if (rejectOption) response.setCode(Code::BadOption);
        else if (proxy) response.setCode(Code::ProxyingNotSupported);
        else {
            // Invalid known elective options and duplicate non-repeatable
            // elective options are ignored, as required by RFC 7252 5.4.5.
            // Observe is elective: return an ordinary non-observing response.
            MessageView accepted = request;
            accepted.optionCount = 0;
            for (std::size_t i = 0; i < request.optionCount; ++i) {
                const auto& option = request.options[i];
                if (option.number == 6 || !optionValueValid(option)) continue;
                bool repeated = false;
                if (!optionRepeatable(option.number))
                    for (std::size_t j = 0; j < i; ++j) repeated |= request.options[j].number == option.number;
                if (!repeated) accepted.options[accepted.optionCount++] = option;
            }
            handler(peer, accepted, response, context);
        }
        Message outgoing{request.type == Type::Confirmable ? Type::Acknowledgement : Type::NonConfirmable,
            response.code_, responseMid, request.token,
            {response.options_.data(), response.count_}, response.payload_};
        if (!response.result_ || !isResponse(response.code_) || codeClass(response.code_) == 3) {
            outgoing.code = Code::InternalServerError; outgoing.options = {}; outgoing.payload = {};
        }
        result = encodeMessage(outgoing, {entry->reply.data<std::uint8_t>(), entry->reply.size()}, entry->size,
            internal::limits(config.maxDatagramBytes, config.maxOptions));
        if (!result) {
            outgoing.code = Code::InternalServerError; outgoing.options = {}; outgoing.payload = {};
            result = encodeMessage(outgoing, {entry->reply.data<std::uint8_t>(), entry->reply.size()}, entry->size,
                internal::limits(config.maxDatagramBytes, config.maxOptions));
            // The minimum packet capacity guarantees the fallback can hold the
            // 4-byte header and echoed token, without another allocation.
            if (!result) return result;
        }
        entry->expires = std::max(entry->expires, internal::deadline(runtime->nowMs(), config.exchangeLifetimeMs));
        // Keep the cached result on send failure. Repeated CON requests will
        // replay it, and application side effects are never performed again.
        return internal::send(*transport, {entry->reply.data<std::uint8_t>(), entry->size}, peer, config.sendTimeoutMs);
    }
};

Server::Server() noexcept : impl_(grasp::makeUnique<ServerImpl>(grasp::Placement::Internal)) {}
Server::~Server() noexcept = default;
bool Server::ready() const noexcept { return impl_ && impl_->transport && impl_->runtime; }
void Server::reset() noexcept {
    if (!impl_ || impl_->active) return;
    impl_->transport = nullptr;
    impl_->rx.reset(); impl_->tx.reset(); impl_->scratch.reset();
    for (auto& entry : impl_->entries) entry = {};
}
Result Server::configure(DatagramTransport& transport, const ServerConfig& config, Runtime& runtime) noexcept {
    if (!impl_) return Result::failure(Status::NoMemory, "CoAP server allocation failed");
    if (impl_->active) return Result::failure(Status::Busy, "CoAP server handler already active");
    if (config.maxDatagramBytes < 12 || config.maxDatagramBytes > MaximumDatagramBytes || !config.maxOptions ||
        config.maxOptions > 32 || !config.duplicateEntries || config.duplicateEntries > MaximumDuplicateEntries ||
        !config.exchangeLifetimeMs || !config.sendTimeoutMs)
        return Result::failure(Status::InvalidArgument, "invalid CoAP server bounds");
    grasp::Buffer rx(config.maxDatagramBytes, config.framePlacement), tx(config.maxDatagramBytes, config.framePlacement),
        scratch(config.maxDatagramBytes, config.framePlacement);
    if (!rx.data() || !tx.data() || !scratch.data()) return Result::failure(Status::NoMemory, "CoAP server frame allocation failed");
    if (impl_->runtime && impl_->runtime != &runtime)
        return Result::failure(Status::InvalidArgument, "cannot replace CoAP runtime time domain");
    impl_->rx = std::move(rx); impl_->tx = std::move(tx); impl_->scratch = std::move(scratch);
    impl_->transport = &transport; impl_->runtime = &runtime; impl_->config = config;
    for (auto& entry : impl_->entries) entry = {};
    return Result::success();
}
Result Server::poll(RequestHandler handler, void* context, std::uint32_t timeoutMs) noexcept {
    if (!ready()) return Result::failure(impl_ ? Status::NotReady : Status::NoMemory, "CoAP server is not configured");
    if (!handler) return Result::failure(Status::InvalidArgument, "CoAP request handler is null");
    if (impl_->active) return Result::failure(Status::Busy, "CoAP server handler already active");
    struct ActiveGuard { bool& flag; ~ActiveGuard() { flag = false; } } guard{impl_->active};
    impl_->active = true;
    return impl_->poll(handler, context, timeoutMs);
}
} // namespace coap

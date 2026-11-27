#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace coap {
using Bytes = std::span<const std::uint8_t>;
using MutableBytes = std::span<std::uint8_t>;
inline constexpr std::size_t MaximumOptions = 32;
inline constexpr std::size_t MaximumTokenBytes = 8;
inline constexpr std::size_t MaximumDatagramBytes = 65507;

enum class Status : std::uint8_t {
    Ok, Timeout, InvalidArgument, Malformed, Unsupported, MessageTooLarge,
    NoMemory, TransportError, Reset, ResourceLimit, Busy, NotReady
};
struct Result {
    Status status{Status::Ok};
    const char* message{"ok"};
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return status == Status::Ok; }
    [[nodiscard]] constexpr bool ok() const noexcept { return status == Status::Ok; }
    [[nodiscard]] static constexpr Result success(const char* text = "ok") noexcept { return {Status::Ok, text}; }
    [[nodiscard]] static constexpr Result failure(Status status, const char* text) noexcept { return {status, text}; }
};
enum class Type : std::uint8_t {
    Confirmable = 0, NonConfirmable = 1, Acknowledgement = 2, Reset = 3,
    CON = Confirmable, NON = NonConfirmable, ACK = Acknowledgement, RST = Reset
};
enum class Code : std::uint8_t {
    Empty = 0, Get = 1, Post = 2, Put = 3, Delete = 4,
    Created = 65, Deleted = 66, Valid = 67, Changed = 68, Content = 69, Continue = 95,
    BadRequest = 128, Unauthorized = 129, BadOption = 130, Forbidden = 131,
    NotFound = 132, MethodNotAllowed = 133, NotAcceptable = 134,
    RequestEntityIncomplete = 136, PreconditionFailed = 140,
    RequestEntityTooLarge = 141, UnsupportedContentFormat = 143,
    InternalServerError = 160, NotImplemented = 161, BadGateway = 162,
    ServiceUnavailable = 163, GatewayTimeout = 164, ProxyingNotSupported = 165
};
[[nodiscard]] constexpr std::uint8_t codeClass(Code code) noexcept { return static_cast<std::uint8_t>(code) >> 5; }
[[nodiscard]] constexpr std::uint8_t codeDetail(Code code) noexcept { return static_cast<std::uint8_t>(code) & 31; }
[[nodiscard]] constexpr bool isRequest(Code code) noexcept { return codeClass(code) == 0 && code != Code::Empty; }
[[nodiscard]] constexpr bool isResponse(Code code) noexcept { return codeClass(code) >= 2 && codeClass(code) <= 5; }
// RFC7252 12.1 reserves the whole 2.00–5.31 range for responses; this profile
// implements the defined response classes 2, 4 and 5, not future 3.xx semantics.
[[nodiscard]] constexpr bool isSupportedResponse(Code code) noexcept {
    return codeClass(code) == 2 || codeClass(code) == 4 || codeClass(code) == 5;
}
[[nodiscard]] constexpr bool isSuccess(Code code) noexcept { return codeClass(code) == 2; }

enum class OptionNumber : std::uint16_t {
    IfMatch = 1, UriHost = 3, ETag = 4, IfNoneMatch = 5, Observe = 6,
    UriPort = 7, LocationPath = 8, UriPath = 11, ContentFormat = 12,
    MaxAge = 14, UriQuery = 15, Accept = 17, LocationQuery = 20,
    Block2 = 23, Block1 = 27, Size2 = 28, ProxyUri = 35,
    ProxyScheme = 39, Size1 = 60
};
[[nodiscard]] constexpr std::uint16_t optionNumber(OptionNumber number) noexcept { return static_cast<std::uint16_t>(number); }
enum class ContentFormat : std::uint16_t {
    TextPlain = 0, LinkFormat = 40, Xml = 41, OctetStream = 42, Exi = 47, Json = 50, Cbor = 60
};
struct OptionView {
    std::uint16_t number{0};
    Bytes value{};
};
struct Message {
    Type type{Type::Confirmable};
    Code code{Code::Get};
    std::uint16_t messageId{0};
    Bytes token{};
    std::span<const OptionView> options{};
    Bytes payload{};
};
// All byte spans borrow the encoded datagram. Copying a view does not own it.
struct MessageView {
    std::uint8_t version{1};
    Type type{Type::Confirmable};
    Code code{Code::Empty};
    std::uint16_t messageId{0};
    Bytes token{};
    std::array<OptionView, MaximumOptions> options{};
    std::size_t optionCount{0};
    Bytes payload{};
    [[nodiscard]] Message asMessage() const noexcept {
        const auto count = optionCount < options.size() ? optionCount : options.size();
        return {type, code, messageId, token, std::span<const OptionView>(options).first(count), payload};
    }
};
struct Limits {
    std::size_t maxMessageBytes{MaximumDatagramBytes};
    std::size_t maxOptions{MaximumOptions};
    std::size_t maxOptionBytes{65535};
    // Session readers disable semantic validation here, then use
    // unrecognizedCriticalOption to send BadOption for bad critical options.
    bool validateKnownOptions{true};
};
struct BlockOption {
    std::uint32_t number{0};
    bool more{false};
    std::uint8_t sizeExponent{0};
    [[nodiscard]] constexpr std::size_t blockSize() const noexcept {
        return sizeExponent <= 6 ? (std::size_t{1} << (sizeExponent + 4)) : 0;
    }
};
[[nodiscard]] inline Bytes bytes(std::string_view value) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}
[[nodiscard]] inline std::string_view text(Bytes value) noexcept {
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}
} // namespace coap

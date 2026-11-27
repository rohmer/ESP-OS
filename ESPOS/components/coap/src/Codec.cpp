#include "coap/Codec.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace coap {
namespace {
Result bad(const char* text) noexcept { return Result::failure(Status::Malformed, text); }
Result invalid(const char* text) noexcept { return Result::failure(Status::InvalidArgument, text); }
bool overlaps(Bytes input, MutableBytes output) noexcept {
    if (input.empty() || output.empty()) return false;
    const auto a = reinterpret_cast<std::uintptr_t>(input.data());
    const auto b = reinterpret_cast<std::uintptr_t>(output.data());
    return a >= b ? a - b < output.size() : b - a < input.size();
}
Result headerValid(const Message& message) noexcept {
    if (static_cast<unsigned>(message.type) > 3) return bad("invalid CoAP message type");
    const auto cls = codeClass(message.code);
    if (cls == 1 || cls == 6 || cls == 7) return bad("reserved CoAP code class");
    if (message.token.size() > MaximumTokenBytes) return bad("CoAP token exceeds eight bytes");
    if (message.code == Code::Empty) {
        if (!message.token.empty() || !message.options.empty() || !message.payload.empty()) return bad("empty message has trailing content");
        if (message.type == Type::NonConfirmable) return bad("NON message must not be empty");
    } else {
        if (message.type == Type::Reset) return bad("RST message must be empty");
        if (message.type == Type::Acknowledgement && !isResponse(message.code)) return bad("ACK must be empty or carry a response");
    }
    return Result::success();
}
bool validLimits(const Limits& limits) noexcept {
    return limits.maxMessageBytes >= 4 && limits.maxMessageBytes <= MaximumDatagramBytes &&
           limits.maxOptions <= MaximumOptions && limits.maxOptionBytes <= 65535;
}
std::size_t extensionBytes(std::size_t value) noexcept { return value < 13 ? 0 : value < 269 ? 1 : 2; }
std::uint8_t nibble(std::size_t value) noexcept { return value < 13 ? static_cast<std::uint8_t>(value) : value < 269 ? 13 : 14; }
void writeExtended(std::size_t value, std::uint8_t* output, std::size_t& position) noexcept {
    if (value >= 269) {
        value -= 269;
        output[position++] = static_cast<std::uint8_t>(value >> 8);
        output[position++] = static_cast<std::uint8_t>(value);
    } else if (value >= 13) output[position++] = static_cast<std::uint8_t>(value - 13);
}
bool readExtended(std::uint8_t number, Bytes input, std::size_t& position, std::size_t& value) noexcept {
    if (number < 13) { value = number; return true; }
    if (number == 15) return false;
    const std::size_t count = number == 13 ? 1 : 2;
    if (input.size() - position < count) return false;
    value = input[position++];
    if (count == 2) value = (value << 8) | input[position++];
    value += count == 1 ? 13 : 269;
    return true;
}
} // namespace

bool validUtf8(Bytes input) noexcept {
    for (std::size_t i = 0; i < input.size();) {
        const auto first = input[i++];
        if (first <= 0x7f) continue;
        unsigned count = 0;
        std::uint32_t value = 0, minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) { count = 1; value = first & 31; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { count = 2; value = first & 15; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { count = 3; value = first & 7; minimum = 0x10000; }
        else return false;
        if (input.size() - i < count) return false;
        while (count--) {
            const auto next = input[i++];
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 63);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}
bool isKnownOption(std::uint16_t number) noexcept {
    switch (static_cast<OptionNumber>(number)) {
    case OptionNumber::IfMatch: case OptionNumber::UriHost: case OptionNumber::ETag:
    case OptionNumber::IfNoneMatch: case OptionNumber::Observe: case OptionNumber::UriPort:
    case OptionNumber::LocationPath: case OptionNumber::UriPath: case OptionNumber::ContentFormat:
    case OptionNumber::MaxAge: case OptionNumber::UriQuery: case OptionNumber::Accept:
    case OptionNumber::LocationQuery: case OptionNumber::Block2: case OptionNumber::Block1:
    case OptionNumber::Size2: case OptionNumber::ProxyUri: case OptionNumber::ProxyScheme:
    case OptionNumber::Size1: return true;
    default: return false;
    }
}
bool optionRepeatable(std::uint16_t number) noexcept {
    switch (static_cast<OptionNumber>(number)) {
    case OptionNumber::IfMatch: case OptionNumber::ETag: case OptionNumber::LocationPath:
    case OptionNumber::UriPath: case OptionNumber::UriQuery: case OptionNumber::LocationQuery: return true;
    default: return !isKnownOption(number);
    }
}
bool optionValueValid(const OptionView& option) noexcept {
    const auto size = option.value.size();
    switch (static_cast<OptionNumber>(option.number)) {
    case OptionNumber::IfMatch: return size <= 8;
    case OptionNumber::ETag: return size >= 1 && size <= 8;
    case OptionNumber::IfNoneMatch: return size == 0;
    case OptionNumber::UriHost: case OptionNumber::ProxyScheme: return size >= 1 && size <= 255 && validUtf8(option.value);
    case OptionNumber::ProxyUri: return size >= 1 && size <= 1034 && validUtf8(option.value);
    case OptionNumber::LocationPath: case OptionNumber::UriPath: case OptionNumber::UriQuery:
    case OptionNumber::LocationQuery: return size <= 255 && validUtf8(option.value);
    case OptionNumber::UriPort: case OptionNumber::ContentFormat: case OptionNumber::Accept: return size <= 2;
    case OptionNumber::MaxAge: case OptionNumber::Size1: case OptionNumber::Size2: return size <= 4;
    case OptionNumber::Observe: return size <= 3;
    case OptionNumber::Block1: case OptionNumber::Block2: return size <= 3 && (size == 0 || (option.value.back() & 7) != 7);
    default: return true;
    }
}
const OptionView* findOption(const MessageView& message, std::uint16_t number) noexcept {
    const auto count = std::min(message.optionCount, message.options.size());
    for (std::size_t i = 0; i < count; ++i) if (message.options[i].number == number) return &message.options[i];
    return nullptr;
}
bool unrecognizedCriticalOption(const MessageView& message, std::uint16_t& number) noexcept {
    const auto count = std::min(message.optionCount, message.options.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto& option = message.options[i];
        if (!optionCritical(option.number)) continue;
        if (!isKnownOption(option.number) || !optionValueValid(option) ||
            (i && message.options[i - 1].number == option.number && !optionRepeatable(option.number))) {
            number = option.number;
            return true;
        }
    }
    return false;
}
Result encodeMessage(const Message& message, MutableBytes output, std::size_t& written, const Limits& limits) noexcept {
    written = 0;
    if (!validLimits(limits)) return invalid("invalid CoAP codec limits");
    const auto header = headerValid(message);
    if (!header) return invalid(header.message);
    if (message.options.size() > limits.maxOptions) return Result::failure(Status::ResourceLimit, "too many CoAP options");
    std::size_t size = 4 + message.token.size();
    std::uint16_t previous = 0;
    for (std::size_t i = 0; i < message.options.size(); ++i) {
        const auto& option = message.options[i];
        if (option.number < previous) return invalid("CoAP options must be sorted");
        if (option.value.size() > limits.maxOptionBytes) return Result::failure(Status::ResourceLimit, "CoAP option exceeds configured limit");
        if (limits.validateKnownOptions && (!optionValueValid(option) ||
            (i && option.number == previous && !optionRepeatable(option.number)))) return invalid("invalid or repeated CoAP option");
        const auto delta = static_cast<std::size_t>(option.number - previous);
        const auto overhead = 1 + extensionBytes(delta) + extensionBytes(option.value.size());
        if (size > limits.maxMessageBytes || overhead > limits.maxMessageBytes - size ||
            option.value.size() > limits.maxMessageBytes - size - overhead) return Result::failure(Status::MessageTooLarge, "CoAP datagram exceeds configured limit");
        size += overhead + option.value.size();
        previous = option.number;
    }
    if (size > limits.maxMessageBytes || (!message.payload.empty() &&
        (size == limits.maxMessageBytes || message.payload.size() > limits.maxMessageBytes - size - 1))) return Result::failure(Status::MessageTooLarge, "CoAP datagram exceeds configured limit");
    if (!message.payload.empty()) size += 1 + message.payload.size();
    if (output.size() < size) return Result::failure(Status::MessageTooLarge, "CoAP output buffer too small");
    const auto target = output.first(size);
    if (overlaps(Bytes(reinterpret_cast<const std::uint8_t*>(&message), sizeof(message)), target) ||
        overlaps(Bytes(reinterpret_cast<const std::uint8_t*>(message.options.data()), message.options.size_bytes()), target))
        return invalid("CoAP encode metadata overlaps output");
    if (overlaps(message.token, target) || overlaps(message.payload, target)) return invalid("CoAP encode input overlaps output");
    for (const auto& option : message.options) if (overlaps(option.value, target)) return invalid("CoAP option overlaps output");

    auto* data = output.data();
    data[0] = static_cast<std::uint8_t>(0x40 | (static_cast<unsigned>(message.type) << 4) | message.token.size());
    data[1] = static_cast<std::uint8_t>(message.code);
    data[2] = static_cast<std::uint8_t>(message.messageId >> 8);
    data[3] = static_cast<std::uint8_t>(message.messageId);
    std::size_t position = 4;
    if (!message.token.empty()) { std::memcpy(data + position, message.token.data(), message.token.size()); position += message.token.size(); }
    previous = 0;
    for (const auto& option : message.options) {
        const auto delta = static_cast<std::size_t>(option.number - previous);
        data[position++] = static_cast<std::uint8_t>((nibble(delta) << 4) | nibble(option.value.size()));
        writeExtended(delta, data, position);
        writeExtended(option.value.size(), data, position);
        if (!option.value.empty()) { std::memcpy(data + position, option.value.data(), option.value.size()); position += option.value.size(); }
        previous = option.number;
    }
    if (!message.payload.empty()) { data[position++] = 0xff; std::memcpy(data + position, message.payload.data(), message.payload.size()); }
    written = size;
    return Result::success();
}
Result decodeMessage(Bytes input, MessageView& output, const Limits& limits) noexcept {
    if (!validLimits(limits)) return invalid("invalid CoAP codec limits");
    if (input.size() > limits.maxMessageBytes) return Result::failure(Status::MessageTooLarge, "CoAP datagram exceeds configured limit");
    if (input.size() < 4) return bad("truncated CoAP header");
    if ((input[0] >> 6) != 1) return bad("unsupported CoAP version");
    const auto tokenSize = static_cast<std::size_t>(input[0] & 15);
    if (tokenSize > MaximumTokenBytes || input.size() - 4 < tokenSize) return bad("invalid or truncated CoAP token");
    MessageView candidate;
    candidate.type = static_cast<Type>((input[0] >> 4) & 3);
    candidate.code = static_cast<Code>(input[1]);
    candidate.messageId = static_cast<std::uint16_t>((input[2] << 8) | input[3]);
    candidate.token = input.subspan(4, tokenSize);
    std::size_t position = 4 + tokenSize;
    std::size_t number = 0;
    while (position < input.size()) {
        const auto initial = input[position++];
        if (initial == 0xff) {
            if (position == input.size()) return bad("empty CoAP payload marker");
            candidate.payload = input.subspan(position);
            break;
        }
        std::size_t delta = 0, length = 0;
        if (!readExtended(initial >> 4, input, position, delta) || !readExtended(initial & 15, input, position, length)) return bad("invalid or truncated CoAP option extension");
        if (delta > std::numeric_limits<std::uint16_t>::max() - number) return bad("CoAP option number overflow");
        number += delta;
        if (length > input.size() - position) return bad("truncated CoAP option value");
        if (length > limits.maxOptionBytes) return Result::failure(Status::ResourceLimit, "CoAP option exceeds configured limit");
        if (candidate.optionCount == limits.maxOptions) return Result::failure(Status::ResourceLimit, "too many CoAP options");
        OptionView option{static_cast<std::uint16_t>(number), input.subspan(position, length)};
        if (limits.validateKnownOptions && (!optionValueValid(option) ||
            (candidate.optionCount && candidate.options[candidate.optionCount - 1].number == number && !optionRepeatable(option.number)))) return bad("invalid or repeated CoAP option");
        candidate.options[candidate.optionCount++] = option;
        position += length;
    }
    const auto header = headerValid(candidate.asMessage());
    if (!header) return header;
    output = candidate;
    return Result::success();
}
Result encodeUInt(std::uint64_t value, MutableBytes output, std::size_t& written) noexcept {
    written = 0;
    std::size_t count = 0;
    for (auto remaining = value; remaining; remaining >>= 8) ++count;
    if (output.size() < count) return Result::failure(Status::MessageTooLarge, "CoAP integer output too small");
    for (std::size_t i = count; i; --i) { output[i - 1] = static_cast<std::uint8_t>(value); value >>= 8; }
    written = count;
    return Result::success();
}
Result decodeUInt(Bytes input, std::uint64_t& value, std::size_t maxBytes, bool requireMinimal) noexcept {
    if (maxBytes > 8) return invalid("CoAP integer limit exceeds uint64");
    if (input.size() > maxBytes) return bad("CoAP integer exceeds allowed length");
    if (requireMinimal && !input.empty() && input.front() == 0) return bad("nonminimal CoAP integer");
    std::uint64_t candidate = 0;
    for (const auto byte : input) candidate = (candidate << 8) | byte;
    value = candidate;
    return Result::success();
}
Result encodeBlock(const BlockOption& value, MutableBytes output, std::size_t& written) noexcept {
    written = 0;
    if (value.number > 0xfffff || value.sizeExponent > 6) return invalid("invalid UDP CoAP block option");
    return encodeUInt((std::uint64_t(value.number) << 4) | (value.more ? 8u : 0u) | value.sizeExponent, output, written);
}
Result decodeBlock(Bytes input, BlockOption& value) noexcept {
    std::uint64_t encoded = 0;
    const auto result = decodeUInt(input, encoded, 3);
    if (!result) return result;
    if ((encoded & 7) == 7) return bad("BERT block size is not valid for UDP");
    value = {static_cast<std::uint32_t>(encoded >> 4), (encoded & 8) != 0, static_cast<std::uint8_t>(encoded & 7)};
    return Result::success();
}
} // namespace coap

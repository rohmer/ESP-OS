#pragma once
#include "Types.h"

namespace coap {
// Encodes an entire datagram. Inputs must not overlap the output range. On
// failure written=0 and the output is unchanged. Options must be sorted.
[[nodiscard]] Result encodeMessage(const Message& message, MutableBytes output,
    std::size_t& written, const Limits& limits = {}) noexcept;
// Decode commits output only after all wire/limit checks succeed. Its byte
// views borrow input; it performs no allocation. Unknown options are retained.
[[nodiscard]] Result decodeMessage(Bytes input, MessageView& output,
    const Limits& limits = {}) noexcept;
[[nodiscard]] Result encodeUInt(std::uint64_t value, MutableBytes output, std::size_t& written) noexcept;
// CoAP receivers must accept leading zeroes, so requireMinimal defaults false.
[[nodiscard]] Result decodeUInt(Bytes input, std::uint64_t& value,
    std::size_t maxBytes = 8, bool requireMinimal = false) noexcept;
[[nodiscard]] Result encodeBlock(const BlockOption& value, MutableBytes output, std::size_t& written) noexcept;
[[nodiscard]] Result decodeBlock(Bytes input, BlockOption& value) noexcept;
[[nodiscard]] bool validUtf8(Bytes input) noexcept;
[[nodiscard]] constexpr bool optionCritical(std::uint16_t number) noexcept { return (number & 1) != 0; }
[[nodiscard]] constexpr bool optionUnsafe(std::uint16_t number) noexcept { return (number & 2) != 0; }
[[nodiscard]] constexpr bool optionNoCacheKey(std::uint16_t number) noexcept { return !optionUnsafe(number) && (number & 0x1c) == 0x1c; }
[[nodiscard]] bool isKnownOption(std::uint16_t number) noexcept;
[[nodiscard]] bool optionRepeatable(std::uint16_t number) noexcept;
[[nodiscard]] bool optionValueValid(const OptionView& option) noexcept;
[[nodiscard]] const OptionView* findOption(const MessageView& message, std::uint16_t number) noexcept;
[[nodiscard]] inline const OptionView* findOption(const MessageView& message, OptionNumber number) noexcept {
    return findOption(message, optionNumber(number));
}
// Includes unrecognized odd options, invalid known critical values, and extra
// nonrepeatable critical occurrences, per RFC7252 sections 5.4.1/5.4.3/5.4.5.
[[nodiscard]] bool unrecognizedCriticalOption(const MessageView& message, std::uint16_t& number) noexcept;
} // namespace coap

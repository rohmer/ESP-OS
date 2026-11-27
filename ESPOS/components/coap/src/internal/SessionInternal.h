#pragma once
#include "coap/Client.h"
#include <algorithm>
#include <array>
#include <limits>

namespace coap::internal {
inline std::uint64_t deadline(std::uint64_t now, std::uint64_t delay) noexcept {
    return delay > std::numeric_limits<std::uint64_t>::max() - now ?
        std::numeric_limits<std::uint64_t>::max() : now + delay;
}
inline std::uint32_t left(std::uint64_t now, std::uint64_t until) noexcept {
    return now >= until ? 0 : static_cast<std::uint32_t>(std::min<std::uint64_t>(until - now, 0xffffffffu));
}
inline Limits limits(std::size_t bytes, std::size_t options, bool validate = true) noexcept {
    Limits result;
    result.maxMessageBytes = bytes;
    result.maxOptionBytes = bytes;
    result.maxOptions = options;
    result.validateKnownOptions = validate;
    return result;
}
inline Result send(DatagramTransport& transport, Bytes packet, const Endpoint& peer, std::uint32_t timeout) noexcept {
    const auto result = transport.sendTo(packet, peer, timeout);
    if (result.status != Status::Ok) return Result::failure(result.status, "CoAP datagram send failed");
    if (result.count != packet.size()) return Result::failure(Status::TransportError, "datagram transport performed a partial send");
    return Result::success();
}
inline Result control(DatagramTransport& transport, const Endpoint& peer, Type type,
    std::uint16_t mid, std::uint32_t timeout) noexcept {
    std::array<std::uint8_t, 4> packet{
        static_cast<std::uint8_t>(0x40 | (static_cast<unsigned>(type) << 4)), 0,
        static_cast<std::uint8_t>(mid >> 8), static_cast<std::uint8_t>(mid)};
    return send(transport, packet, peer, timeout);
}
inline bool sameToken(Bytes a, Bytes b) noexcept {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}
inline bool recoverableCon(Bytes packet, std::uint16_t& mid) noexcept {
    if (packet.size() < 4 || (packet[0] >> 6) != 1 || ((packet[0] >> 4) & 3) != 0) return false;
    mid = static_cast<std::uint16_t>((static_cast<unsigned>(packet[2]) << 8) | packet[3]);
    return true;
}
inline bool unsupportedRequestOption(std::uint16_t number) noexcept {
    return number == 6 || number == 23 || number == 27 || number == 35 || number == 39;
}
inline bool blockOption(std::uint16_t number) noexcept { return number == 23 || number == 27; }

// A conservative 256-bucket MID lease table. IDs increment across the entire
// 16-bit space; on re-entering a bucket, its last ID must have expired. It never
// forgets a live MID to make room and uses bounded internal control storage.
class MessageIds {
    std::array<std::uint64_t, 256> expires_{};
    std::array<bool, 256> used_{};
    std::uint16_t next_{0};
    unsigned activeBucket_{256};
    bool seeded_{false};
public:
    Result next(Runtime& runtime, std::uint32_t lifetime, std::uint16_t& output) noexcept {
        if (!seeded_) {
            std::array<std::uint8_t, 2> random{};
            if (!runtime.random(random)) return Result::failure(Status::NotReady, "CoAP MID randomness unavailable");
            next_ = static_cast<std::uint16_t>((static_cast<unsigned>(random[0]) << 8) | random[1]);
            seeded_ = true;
        }
        const auto now = runtime.nowMs();
        const unsigned bucket = next_ >> 8;
        if (bucket != activeBucket_ && used_[bucket] && now < expires_[bucket])
            return Result::failure(Status::ResourceLimit, "CoAP MID range still leased by previous exchanges");
        activeBucket_ = bucket;
        used_[bucket] = true;
        expires_[bucket] = std::max(expires_[bucket], deadline(now, lifetime));
        output = next_++;
        return Result::success();
    }
};
} // namespace coap::internal

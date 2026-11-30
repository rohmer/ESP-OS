#include "espos_keyboard/detail/CrowPanelAdvance7.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace board = espos::keyboard::detail::advance7;

void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

std::array<std::uint8_t, 8> packet(std::uint16_t x, std::uint16_t y)
{
    return {3, static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(x >> 8),
        static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(y >> 8), 12, 0, 0};
}

void released(const board::TouchPoint& point)
{
    check(!point.pressed && point.x == 0 && point.y == 0, "Rejected packet retained an old touch");
}

int main()
{
    try {
        // Warm starts must probe both legal addresses without resetting an
        // already running touch controller. This catches 0x14-only hardware.
        for (const auto found : board::touch_addresses) {
            std::vector<unsigned> events;
            const auto address = board::discover_touch_address([&](std::uint8_t candidate) {
                events.push_back(candidate);
                return candidate == found;
            }, [&] { events.push_back(0x100); return true; });
            check(address == found, "An alternate GT911 address was not discovered");
            check(events.size() == (found == 0x5d ? 1u : 2u), "Warm touch startup performed an unnecessary recovery");
        }
        {
            std::vector<unsigned> events;
            bool recovered = false;
            const auto address = board::discover_touch_address([&](std::uint8_t candidate) {
                events.push_back(candidate);
                return recovered && candidate == 0x14;
            }, [&] { events.push_back(0x100); recovered = true; return true; });
            check(address == 0x14, "GT911 did not become discoverable after recovery");
            check(events == std::vector<unsigned>({0x5d, 0x14, 0x100, 0x5d, 0x14}),
                  "Recovery must settle before rescanning, without another activate command");
        }
        {
            unsigned probes = 0, recoveries = 0;
            const auto address = board::discover_touch_address([&](std::uint8_t) { ++probes; return false; },
                [&] { ++recoveries; return true; });
            check(address == 0 && probes == 8 && recoveries == 3, "Missing touch retries must remain bounded");
        }
        {
            unsigned probes = 0, recoveries = 0;
            const auto address = board::discover_touch_address([&](std::uint8_t) { ++probes; return false; },
                [&] { ++recoveries; return false; });
            check(address == 0 && probes == 2 && recoveries == 1, "Controller/GPIO recovery failure must stop discovery");
        }
        check(board::touch_status_register == 0x814e && board::touch_point_register == 0x814f,
              "GT911 contact record must begin at tracking-ID register 0x814f");
        check(board::touch_point_register + 1 == 0x8150 && board::touch_point_register + 3 == 0x8152,
              "GT911 record no longer maps X-low/Y-low to their physical registers");
        check(!board::pclk_idle_high && board::pclk_active_neg,
              "Native RGB clock flags must preserve the vendor's idle-low/falling-edge register state");
        board::TouchPoint output{400, 200, true};
        auto bytes = packet(0x123, 0x1a5);
        check(board::decode_touch_point(0x81, bytes.data(), bytes.size(), output), "Valid GT911 report rejected");
        check(output.pressed && output.x == 0x123 && output.y == 0x1a5, "GT911 little-endian coordinate order changed");

        // Exhaust every status byte: no fresh report, release, and malformed
        // contact counts must all clear a preceding press.
        for (unsigned status = 0; status < 256; ++status) {
            output = {400, 200, true};
            const bool accepted = board::decode_touch_point(static_cast<std::uint8_t>(status), bytes.data(), bytes.size(), output);
            const auto count = status & 15;
            const bool expected = (status & 0x80) && count >= 1 && count <= 5;
            check(accepted == expected, "GT911 status/count validation failed");
            if (!accepted) released(output);
        }

        for (std::size_t size = 0; size < 8; ++size) {
            output = {400, 200, true};
            check(!board::decode_touch_point(0x81, bytes.data(), size, output), "Truncated report accepted");
            released(output);
        }
        output = {400, 200, true};
        check(!board::decode_touch_point(0x81, nullptr, 8, output), "Null report accepted");
        released(output);

        for (const auto coordinate : {std::array<std::uint16_t, 2>{800, 0}, {0, 480}, {65535, 0}, {0, 65535}}) {
            bytes = packet(coordinate[0], coordinate[1]);
            output = {400, 200, true};
            check(!board::decode_touch_point(0x81, bytes.data(), bytes.size(), output), "Off-panel touch accepted");
            released(output);
        }
        for (const auto coordinate : {std::array<std::uint16_t, 2>{0, 0}, {799, 479}, {0, 479}, {799, 0}}) {
            bytes = packet(coordinate[0], coordinate[1]);
            check(board::decode_touch_point(0x85, bytes.data(), bytes.size(), output), "An edge pixel or five-contact report was rejected");
            check(output.x == coordinate[0] && output.y == coordinate[1], "An edge pixel moved");
        }
        std::cout << "CrowPanel Advance7 GT911 packet contracts passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace espos::keyboard::detail::advance7 {

// Hardware facts from Elecrow's V1.3/V1.4/V1.5 lesson-03, pinned in the
// LovyanGFX component's UPSTREAM.json. These pins do not describe the P4 board.
inline constexpr std::uint16_t width = 800, height = 480;
inline constexpr std::array<int, 16> rgb_pins = {
    21, 47, 48, 45, 38, 9, 10, 11, 12, 13, 14, 7, 17, 18, 3, 46};
inline constexpr int de_pin = 42, vsync_pin = 41, hsync_pin = 40, pclk_pin = 39;
inline constexpr int sda_pin = 15, scl_pin = 16, touch_wake_pin = 1;
inline constexpr std::uint32_t pixel_clock_hz = 16'000'000;
// The vendor bus hardcodes lcd_ck_idle_edge=0. Its misleadingly named
// pclk_idle_high setting selects lcd_ck_out_edge=1, rather than idle level.
inline constexpr bool pclk_idle_high = false, pclk_active_neg = true;
inline constexpr std::uint8_t controller_address = 0x30, touch_address = 0x5d;
// The GT911 samples INT during reset. The vendor's LovyanGFX driver probes
// both legal addresses because GPIO1/board-controller startup can select either.
inline constexpr std::array<std::uint8_t, 2> touch_addresses = {touch_address, 0x14};
inline constexpr std::uint8_t activate_touch = 250, full_brightness = 0, backlight_off = 245;
// GT911's contact record starts with its tracking ID at 0x814f; 0x8150
// is already X-low, and would shift the packet decoder by one byte.
inline constexpr std::uint16_t touch_status_register = 0x814e, touch_point_register = 0x814f;
inline constexpr std::size_t framebuffer_bytes = std::size_t(width) * height * 2;

// Match the board example: scan first, recover only if absent, then scan after
// the reset/wake settling delay. Sending activate_touch before every scan can
// reset the controller again just before its address is tested. No allocation
// or SDK types are needed; callbacks provide bounded I2C and GPIO operations.
template<class Probe, class Recover>
std::uint8_t discover_touch_address(Probe probe, Recover recover)
{
    constexpr unsigned recovery_limit = 3;
    for (unsigned recovery = 0; ; ++recovery) {
        for (const auto address : touch_addresses)
            if (probe(address)) return address;
        if (recovery == recovery_limit || !recover()) return 0;
    }
}

struct TouchPoint {
    std::uint16_t x = 0, y = 0;
    bool pressed = false;
};

// A malformed/short report always clears the old press. GT911 coordinates are
// little endian; each eight-byte point begins with its contact identifier.
inline bool decode_touch_point(std::uint8_t status, const std::uint8_t* point,
                               std::size_t bytes, TouchPoint& output) noexcept
{
    output = {};
    const auto count = status & 0x0f;
    if (!(status & 0x80) || count == 0 || count > 5 || !point || bytes < 8) return false;
    const auto x = static_cast<std::uint16_t>(point[1] | (std::uint16_t(point[2]) << 8));
    const auto y = static_cast<std::uint16_t>(point[3] | (std::uint16_t(point[4]) << 8));
    if (x >= width || y >= height) return false;
    output = {x, y, true};
    return true;
}

}  // namespace espos::keyboard::detail::advance7

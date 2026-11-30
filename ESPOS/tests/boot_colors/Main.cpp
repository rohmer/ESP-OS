#ifdef _MSC_VER
#pragma warning(push)
// Exercise the maintained firmware header with LVGL 9.6's supported legacy
// object-flag aliases; changing that header is outside this color regression.
#pragma warning(disable: 4996)
#endif
#include "espos_keyboard/detail/BootScreen.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "espos_keyboard/detail/Rgb565WireFormat.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <type_traits>
#include <vector>

namespace {
constexpr int width = 1024, height = 600;
std::vector<std::uint16_t> captured(std::size_t(width) * height);
std::uint32_t ticks = 0;
unsigned flushes = 0;
using espos::keyboard::detail::ScopedRgb565ByteSwap;
static_assert(!std::is_copy_constructible_v<ScopedRgb565ByteSwap> && !std::is_move_constructible_v<ScopedRgb565ByteSwap>);
std::uint32_t tick() { return ticks; }
void flush(lv_display_t* display, const lv_area_t* area, std::uint8_t* bytes)
{
    const auto row_bytes = std::size_t(lv_area_get_width(area)) * sizeof(std::uint16_t);
    for (int y = area->y1; y <= area->y2; ++y)
        std::memcpy(captured.data() + std::size_t(y) * width + area->x1,
            bytes + std::size_t(y - area->y1) * row_bytes, row_bytes);
    ++flushes;
    lv_display_flush_ready(display);
}
void render(lv_display_t* display)
{
    ticks += 25;
    lv_obj_update_layout(lv_display_get_layer_top(display));
    lv_timer_handler();
    lv_refr_now(display);
}
void bmp(const char* path)
{
    std::ofstream file(path, std::ios::binary);
    assert(file);
    const auto write = [&](const auto& value) { file.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
    const std::uint16_t signature = 0x4d42, planes = 1, bits = 24;
    const std::uint32_t bytes = 54 + width * height * 3, zero = 0, offset = 54, header = 40;
    const std::int32_t w = width, h = -height;
    write(signature); write(bytes); write(zero); write(offset); write(header); write(w); write(h); write(planes); write(bits);
    for (unsigned index = 0; index < 6; ++index) write(zero);
    for (const auto pixel : captured) {
        const unsigned char color[]{static_cast<unsigned char>((pixel & 31) * 255 / 31),
            static_cast<unsigned char>(((pixel >> 5) & 63) * 255 / 63),
            static_cast<unsigned char>(((pixel >> 11) & 31) * 255 / 31)};
        file.write(reinterpret_cast<const char*>(color), sizeof(color));
    }
    assert(file);
}

void check_wire_pixels(std::uint8_t high, std::uint8_t low)
{
    const auto original = captured;
    {
        ScopedRgb565ByteSwap wire(reinterpret_cast<std::uint8_t*>(captured.data()), width, height, width * 2);
        assert(wire.valid());
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(captured.data());
        for (std::size_t pixel = 0; pixel < captured.size(); ++pixel)
            assert(bytes[pixel * 2] == high && bytes[pixel * 2 + 1] == low);
    }
    assert(captured == original);
}

void check_padding_and_invalid_inputs()
{
    // An odd address and odd pixel width must not cause word-alignment faults
    // or swap the four padding bytes following each row.
    std::array<std::uint8_t, 54> storage;
    storage.fill(0xcc);
    auto* pixels = storage.data() + 17;
    constexpr std::array<std::uint8_t, 6> native{0x00, 0xf8, 0xe0, 0x07, 0x1f, 0x00};
    constexpr std::array<std::uint8_t, 6> wire{0xf8, 0x00, 0x07, 0xe0, 0x00, 0x1f};
    for (unsigned row = 0; row < 2; ++row) std::copy(native.begin(), native.end(), pixels + row * 10);
    const auto original = storage;
    {
        ScopedRgb565ByteSwap swapped(pixels, 3, 2, 10);
        assert(swapped.valid());
        for (std::size_t index = 0; index < storage.size(); ++index) {
            const bool pixel = index >= 17 && index < 37 && (index - 17) % 10 < 6;
            assert(storage[index] == (pixel ? wire[(index - 17) % 10] : original[index]));
        }
    }
    assert(storage == original);
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    struct Invalid { std::uint8_t* pixels; std::size_t width, height, stride; };
    const std::array<Invalid, 7> invalid{{{nullptr, 3, 2, 10}, {pixels, 0, 2, 10},
        {pixels, 3, 0, 10}, {pixels, 3, 2, 5}, {pixels, maximum / 2 + 1, 1, maximum},
        {pixels, 3, maximum, 6}, {pixels, 3, 2, maximum}}};
    for (const auto& input : invalid) {
        ScopedRgb565ByteSwap swapped(input.pixels, input.width, input.height, input.stride);
        assert(!swapped.valid() && storage == original);
    }
    // A one-row buffer need not fit an unused second-row stride.
    {
        ScopedRgb565ByteSwap swapped(pixels, 1, 1, maximum);
        assert(swapped.valid() && pixels[0] == 0xf8 && pixels[1] == 0x00);
    }
    assert(storage == original);
}

void check_rotation_and_early_return()
{
    constexpr std::array<std::array<std::uint16_t, 6>, 4> expected{{
        {0xf800, 0x07e0, 0x001f, 0xffff, 0x0000, 0x08a4},
        {0x001f, 0x08a4, 0x07e0, 0x0000, 0xf800, 0xffff},
        {0x08a4, 0x0000, 0xffff, 0x001f, 0x07e0, 0xf800},
        {0xffff, 0xf800, 0x0000, 0x07e0, 0x08a4, 0x001f}}};
    std::array<std::uint16_t, 10> source;
    source.fill(0xccdd);
    std::copy_n(expected[0].data(), 3, source.data());
    std::copy_n(expected[0].data() + 3, 3, source.data() + 5);
    const auto original_source = source;
    for (unsigned angle = 0; angle < 4; ++angle) {
        const int out_width = angle % 2 ? 2 : 3, out_height = angle % 2 ? 3 : 2;
        const int stride = out_width + 2;
        std::vector<std::uint16_t> rotated(16 + std::size_t(stride) * out_height, 0xccdd);
        auto* pixels = rotated.data() + 8;
        if (!angle) {
            for (unsigned row = 0; row < 2; ++row) std::copy_n(source.data() + row * 5, 3, pixels + row * stride);
        } else {
            lv_draw_rotate(source.data(), pixels, 3, 2, 10, stride * 2,
                static_cast<lv_display_rotation_t>(angle), LV_COLOR_FORMAT_RGB565);
        }
        const auto original = rotated;
        for (int row = 0; row < out_height; ++row)
            for (int column = 0; column < out_width; ++column)
                assert(pixels[row * stride + column] == expected[angle][row * out_width + column]);
        std::array<std::uint8_t, 12> device_copy{};
        const auto failing_copy = [&] {
            ScopedRgb565ByteSwap wire(reinterpret_cast<std::uint8_t*>(pixels), out_width, out_height, stride * 2);
            assert(wire.valid());
            for (int row = 0; row < out_height; ++row)
                std::memcpy(device_copy.data() + row * out_width * 2, pixels + row * stride, std::size_t(out_width) * 2);
            // Model the synchronous driver reporting an error after copying.
            return false;
        };
        assert(!failing_copy());
        assert(rotated == original && source == original_source);
        for (unsigned pixel = 0; pixel < 6; ++pixel) {
            assert(device_copy[pixel * 2] == expected[angle][pixel] >> 8);
            assert(device_copy[pixel * 2 + 1] == (expected[angle][pixel] & 0xff));
        }
    }
}
}

int main()
{
    static_assert(ESPOS_BOOT_BACKGROUND_COLOR == 0x091722u);
    struct Color { std::uint32_t rgb; std::uint16_t expected; std::uint8_t high, low; };
    constexpr std::array<Color, 4> colors{{{0x091722, 0x08a4, 0x08, 0xa4}, {0xff0000, 0xf800, 0xf8, 0x00},
        {0x00ff00, 0x07e0, 0x07, 0xe0}, {0x0000ff, 0x001f, 0x00, 0x1f}}};
    lv_init(); lv_tick_set_cb(tick);
    auto* display = lv_display_create(width, height);
    assert(display);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    std::vector<std::uint16_t> buffer(captured.size());
    lv_display_set_buffers(display, buffer.data(), nullptr, static_cast<std::uint32_t>(buffer.size() * 2), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, flush);

    espos::keyboard::detail::BootScreen boot;
    assert(boot.create(display));
    boot.apply({});
    render(display);
    assert(flushes && captured.front() == 0x08a4 && captured.back() == 0x08a4);
    assert(captured[12 * width + 12] == 0x08a4);
    if constexpr (std::endian::native == std::endian::little) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(captured.data());
        assert(bytes[0] == 0xa4 && bytes[1] == 0x08);
    }
    bmp("boot-rgb565.bmp");
    boot.hide();
    auto* screen = lv_display_get_screen_active(display);
    lv_obj_remove_style_all(screen);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    for (const auto& color : colors) {
        assert(lv_color_to_u16(lv_color_hex(color.rgb)) == color.expected);
        lv_obj_set_style_bg_color(screen, lv_color_hex(color.rgb), 0);
        lv_obj_invalidate(screen);
        render(display);
        assert(std::all_of(captured.begin(), captured.end(), [&](auto pixel) { return pixel == color.expected; }));
        check_wire_pixels(color.high, color.low);
        std::cout << "#" << std::hex << std::setfill('0') << std::setw(6) << color.rgb
                  << " -> native RGB565 " << std::setw(4) << color.expected << '\n';
    }
    check_padding_and_invalid_inputs();
    check_rotation_and_early_return();
    lv_display_delete(display);
    lv_deinit();
    std::cout << "Production YAML header, boot overlay, RGB565 wire bytes, rotation and source restoration passed.\n";
}

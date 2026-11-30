#include "lgfx/v1/LGFXBase.hpp"
#include "lgfx/v1/panel/Panel_FrameBufferBase.hpp"
#include <array>
#include <bit>
#include <cassert>
#include <cstdint>
#include <cstdio>

namespace {
// This supplies storage and the panel depth only. pushImage, create_pc,
// pixelcopy conversion, clipping and framebuffer writes are upstream code.
class Framebuffer final : public lgfx::Panel_FrameBufferBase {
public:
    static constexpr unsigned width = 16, height = 8, stride = width + 4;
    explicit Framebuffer(lgfx::color_depth_t depth) {
        _write_depth = _read_depth = depth;
        _cfg.panel_width = _cfg.memory_width = width;
        _cfg.panel_height = _cfg.memory_height = height;
        pixels.fill(0xccdd);
        for (unsigned y = 0; y < height; ++y)
            lines[y] = reinterpret_cast<std::uint8_t*>(pixels.data() + y * stride + 2);
        _lines_buffer = lines.data();
    }
    lgfx::color_depth_t setColorDepth(lgfx::color_depth_t) override { return _write_depth; }
    std::uint16_t at(unsigned x, unsigned y) const { return pixels[y * stride + x + 2]; }
    void guards() const {
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x : {0u, 1u, stride - 2, stride - 1}) assert(pixels[y * stride + x] == 0xccdd);
    }
    std::array<std::uint16_t, stride * height> pixels;
private:
    std::array<std::uint8_t*, height> lines{};
};

constexpr std::array<std::uint16_t, 12> colors{
    0xf800, 0x07e0, 0x001f, 0x08a4, 0x8410, 0x0000,
    0xffff, 0xffe0, 0xf81f, 0x07ff, 0x132b, 0x45cd};
constexpr std::uint16_t swapped(std::uint16_t value) {
    return static_cast<std::uint16_t>((value << 8) | (value >> 8));
}

void colors_and_stride(lgfx::color_depth_t depth, bool native) {
    Framebuffer fb(depth);
    lgfx::LGFX_Device gfx;
    gfx.setPanel(&fb);
    assert(gfx.init_without_reset(false));
    for (bool swap_setting : {false, true}) {
        gfx.setSwapBytes(swap_setting);
        const auto original = colors;
        gfx.pushImage(1, 1, static_cast<int>(colors.size()), 1,
                      reinterpret_cast<const lgfx::rgb565_t*>(colors.data()));
        for (unsigned x = 0; x < colors.size(); ++x) {
            const auto expected = native ? colors[x] : swapped(colors[x]);
            assert(fb.at(x + 1, 1) == expected);
            if constexpr (std::endian::native == std::endian::little) {
                const auto* bytes = reinterpret_cast<const unsigned char*>(&fb.pixels[Framebuffer::stride + x + 3]);
                assert(bytes[0] == (expected & 0xff) && bytes[1] == (expected >> 8));
            }
        }
        assert(colors == original); // Typed overload never mutates draw data.
    }
    // Match the production flush's padded-row branch. Source padding and all
    // framebuffer guards must stay intact; each row uses its own typed image.
    const std::array<std::uint16_t, 10> padded{0xf800, 0x07e0, 0x001f, 0xbeef, 0xbeef,
                                            0x08a4, 0x8410, 0xffff, 0xbeef, 0xbeef};
    const auto original = padded;
    for (unsigned y = 0; y < 2; ++y)
        gfx.pushImage(2, static_cast<int>(y + 3), 3, 1,
                      reinterpret_cast<const lgfx::rgb565_t*>(padded.data() + y * 5));
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 3; ++x)
            assert(fb.at(x + 2, y + 3) == (native ? padded[y * 5 + x] : swapped(padded[y * 5 + x])));
    assert(padded == original);
    gfx.fillRect(0, 6, 5, 1, 0xff0000u);
    gfx.fillRect(0, 7, 5, 1, 0x091722u);
    for (unsigned x = 0; x < 5; ++x) {
        assert(fb.at(x, 6) == (native ? 0xf800 : 0x00f8));
        assert(fb.at(x, 7) == (native ? 0x08a4 : 0xa408));
    }
    fb.guards();
    std::printf("%s destination: red F800 -> framebuffer %04X; boot 08A4 -> %04X\n",
                native ? "Native" : "Vendor swapped", unsigned(fb.at(1, 1)), unsigned(fb.at(4, 1)));
}
}

int main() {
    colors_and_stride(lgfx::rgb565_2Byte, false);
    colors_and_stride(lgfx::rgb565_nonswapped, true);
    std::puts("Actual LovyanGFX typed pushImage/pixelcopy/framebuffer color and stride regression passed.");
}

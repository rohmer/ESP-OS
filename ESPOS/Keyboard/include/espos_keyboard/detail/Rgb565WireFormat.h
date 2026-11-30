#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace espos::keyboard::detail {

// Temporarily convert native LVGL RGB565 pixels to the CrowPanel P4 panel's
// byte order. The LCD transport must finish copying the pixels before this
// scope ends. Restoring the source keeps partial redraws and reused LVGL draw
// buffers in their original format. Row padding is never part of a pixel.
class ScopedRgb565ByteSwap final {
public:
    ScopedRgb565ByteSwap(std::uint8_t* pixels, std::size_t width,
                        std::size_t height, std::size_t stride_bytes) noexcept
    {
        constexpr auto maximum = std::numeric_limits<std::size_t>::max();
        if (!pixels || !width || !height || width > maximum / 2) return;
        const auto row_bytes = width * 2;
        if (stride_bytes < row_bytes || (height - 1) > (maximum - row_bytes) / stride_bytes) return;
        pixels_ = pixels;
        width_ = width;
        height_ = height;
        stride_ = stride_bytes;
        swap_rows();
    }

    ScopedRgb565ByteSwap(const ScopedRgb565ByteSwap&) = delete;
    ScopedRgb565ByteSwap& operator=(const ScopedRgb565ByteSwap&) = delete;
    ScopedRgb565ByteSwap(ScopedRgb565ByteSwap&&) = delete;
    ScopedRgb565ByteSwap& operator=(ScopedRgb565ByteSwap&&) = delete;
    ~ScopedRgb565ByteSwap() { if (pixels_) swap_rows(); }

    [[nodiscard]] bool valid() const noexcept { return pixels_ != nullptr; }

private:
    void swap_rows() noexcept
    {
        for (std::size_t y = 0; y < height_; ++y) {
            auto* row = pixels_ + y * stride_;
            for (std::size_t x = 0; x < width_; ++x) {
                const auto first = row[x * 2];
                row[x * 2] = row[x * 2 + 1];
                row[x * 2 + 1] = first;
            }
        }
    }

    std::uint8_t* pixels_ = nullptr;
    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::size_t stride_ = 0;
};

} // namespace espos::keyboard::detail

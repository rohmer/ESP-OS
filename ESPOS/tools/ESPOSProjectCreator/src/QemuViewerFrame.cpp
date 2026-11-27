#include "QemuViewerFrame.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <string>

namespace espos::creator {
namespace {
constexpr std::size_t maximum_frame_bytes = 800 * 600 * 3 + 4096;
bool token(const std::vector<std::uint8_t>& bytes, std::size_t& offset, std::string& value) {
    for (;;) {
        while (offset < bytes.size() && std::isspace(bytes[offset])) ++offset;
        if (offset >= bytes.size() || offset > 4096) return false;
        if (bytes[offset] != '#') break;
        while (offset < bytes.size() && bytes[offset] != '\n') ++offset;
    }
    const auto begin = offset;
    while (offset < bytes.size() && !std::isspace(bytes[offset])) {
        if (offset - begin >= 16 || offset > 4096) return false;
        ++offset;
    }
    if (offset == begin) return false;
    value.assign(reinterpret_cast<const char*>(bytes.data() + begin), offset - begin);
    return true;
}
bool number(const std::string& value, unsigned& result) {
    if (value.empty()) return false;
    result = 0;
    for (unsigned char c : value) {
        if (c < '0' || c > '9' || result > 100000) return false;
        result = result * 10 + (c - '0');
    }
    return true;
}
}

bool QemuFrame::visible() const {
    return std::any_of(pixels.begin(), pixels.end(), [](std::uint32_t pixel) { return (pixel & 0x00ffffffu) != 0; });
}

bool decode_qemu_frame(const std::vector<std::uint8_t>& bytes, QemuFrame& output) {
    if (bytes.size() > maximum_frame_bytes) return false;
    std::size_t offset = 0;
    std::string value;
    unsigned width = 0, height = 0, maximum = 0;
    if (!token(bytes, offset, value) || value != "P6" ||
        !token(bytes, offset, value) || !number(value, width) ||
        !token(bytes, offset, value) || !number(value, height) ||
        !token(bytes, offset, value) || !number(value, maximum) ||
        width == 0 || height == 0 || width > 800 || height > 600 || maximum != 255 ||
        offset >= bytes.size() || !std::isspace(bytes[offset])) return false;
    // The single header separator must not swallow pixel channels which happen
    // to have ASCII whitespace values. Windows PPM headers may use CRLF.
    const auto separator = bytes[offset++];
    if (separator == '\r' && offset < bytes.size() && bytes[offset] == '\n') ++offset;
    const auto pixel_count = static_cast<std::size_t>(width) * height;
    if (bytes.size() - offset != pixel_count * 3) return false;
    QemuFrame next;
    next.width = width;
    next.height = height;
    next.pixels.resize(pixel_count);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        const auto* rgb = bytes.data() + offset + i * 3;
        next.pixels[i] = 0xff000000u | (std::uint32_t(rgb[0]) << 16) | (std::uint32_t(rgb[1]) << 8) | rgb[2];
    }
    output = std::move(next);
    return true;
}

bool load_qemu_frame(const std::filesystem::path& file, QemuFrame& output) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto count = input.tellg();
    if (count < 0 || static_cast<std::uintmax_t>(count) > maximum_frame_bytes) return false;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(count));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return false;
    return decode_qemu_frame(bytes, output);
}

QemuViewport qemu_viewport(int window_width, int window_height, unsigned frame_width, unsigned frame_height) {
    if (window_width <= 0 || window_height <= 0 || !frame_width || !frame_height) return {};
    // Match LVGL's contain alignment, whose scale is quantized in 1/256 units.
    const auto scale = std::min(std::int64_t(window_width) * 256 / frame_width,
                                std::int64_t(window_height) * 256 / frame_height);
    const auto width = static_cast<int>(std::int64_t(frame_width) * scale / 256);
    const auto height = static_cast<int>(std::int64_t(frame_height) * scale / 256);
    return {(window_width - width) / 2, (window_height - height) / 2, width, height};
}

std::optional<QemuPoint> qemu_touch_point(const QemuViewport& viewport, unsigned width,
    unsigned height, int x, int y, bool clamp) {
    if (viewport.width <= 0 || viewport.height <= 0 || !width || !height) return {};
    if (!clamp && (x < viewport.x || y < viewport.y || x >= viewport.x + viewport.width || y >= viewport.y + viewport.height)) return {};
    x = std::clamp(x - viewport.x, 0, viewport.width - 1);
    y = std::clamp(y - viewport.y, 0, viewport.height - 1);
    return QemuPoint{static_cast<int>(std::int64_t(x) * width / viewport.width),
                     static_cast<int>(std::int64_t(y) * height / viewport.height)};
}
} // namespace espos::creator

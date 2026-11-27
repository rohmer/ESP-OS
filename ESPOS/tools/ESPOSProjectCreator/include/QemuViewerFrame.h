#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace espos::creator {
struct QemuFrame {
    unsigned width = 0, height = 0;
    std::vector<std::uint32_t> pixels;
    bool visible() const;
};

// QEMU screendump emits binary P6. Invalid/truncated/oversized frames leave the
// previous output intact so an in-flight replacement cannot blank the viewer.
bool decode_qemu_frame(const std::vector<std::uint8_t>& encoded, QemuFrame& output);
bool load_qemu_frame(const std::filesystem::path& file, QemuFrame& output);

struct QemuViewport { int x = 0, y = 0, width = 0, height = 0; };
struct QemuPoint { int x = 0, y = 0; };
QemuViewport qemu_viewport(int window_width, int window_height, unsigned frame_width, unsigned frame_height);
std::optional<QemuPoint> qemu_touch_point(const QemuViewport& viewport, unsigned frame_width,
    unsigned frame_height, int x, int y, bool clamp = false);
} // namespace espos::creator

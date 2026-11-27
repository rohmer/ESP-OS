#pragma once

#include <filesystem>

namespace espos::creator {
// Displays only pixels rendered by the QEMU guest. Pointer events are emitted
// as T x y down lines for the runner's UART touch bridge.
int run_qemu_viewer(const std::filesystem::path& frame_file, bool headless = false,
    const std::filesystem::path& screenshot = {}, const std::filesystem::path& input_script = {});
} // namespace espos::creator

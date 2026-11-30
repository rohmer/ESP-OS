#pragma once
#include "ProjectGenerator.h"

namespace espos::creator::detail {
bool valid_lvgl_board(const std::string& board);
// Automatic preserves the existing P4 port and selects callbacks on other CPUs.
std::string effective_lvgl_board(const Options& options);
bool advance7_display(const Options& options);
// ESP-IDF 6.1 targets with SOC_SPIRAM_SUPPORTED. This does not imply a
// particular module has physical PSRAM or select its board-specific wiring.
bool lvgl_psram_supported(Board board);
bool valid_lvgl_psram_mode(const std::string& mode);
// Only custom ESP32-S3 ports expose the physical Quad/Octal selection.
bool lvgl_psram_mode_selectable(const Options& options);
std::string lvgl_yaml(const Options& options);
std::string lvgl_metadata(const Options& options);
}

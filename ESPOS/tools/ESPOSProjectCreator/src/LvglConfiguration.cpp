#include "LvglConfiguration.h"

namespace espos::creator {
namespace detail {
bool valid_lvgl_board(const std::string& board)
{
    return board == "automatic" || board == "custom" || board == "crowpanel_p4" || board == "crowpanel_advance_7_s3";
}

std::string effective_lvgl_board(const Options& options)
{
    return options.lvgl_board == "automatic"
        ? (options.board == Board::CrowPanelP4 ? "crowpanel_p4" : "custom") : options.lvgl_board;
}

bool advance7_display(const Options& options)
{
    return options.lvgl && effective_lvgl_board(options) == "crowpanel_advance_7_s3";
}

bool lvgl_psram_supported(Board board)
{
    switch (board) {
    case Board::GenericEsp32: case Board::GenericS2: case Board::GenericS3:
    case Board::CrowPanelP4: case Board::GenericC5: case Board::GenericC61:
    case Board::GenericS31: case Board::GenericH4: return true;
    default: return false;
    }
}

bool valid_lvgl_psram_mode(const std::string& mode)
{
    return mode == "automatic" || mode == "quad" || mode == "octal";
}

bool lvgl_psram_mode_selectable(const Options& options)
{
    return options.board == Board::GenericS3 && effective_lvgl_board(options) == "custom";
}

std::string lvgl_yaml(const Options& options)
{
    return std::string("\nlvgl:\n  enabled: ") + (options.lvgl ? "true" : "false") +
        "\n  board: " + options.lvgl_board + "\n  width: " + std::to_string(options.lvgl_width) +
        "\n  height: " + std::to_string(options.lvgl_height) + "\n  rotation: " + std::to_string(options.lvgl_rotation) +
        "\n  buffer_lines: " + std::to_string(options.lvgl_buffer_lines) +
        "\n  double_buffer: " + (options.lvgl_double_buffer ? "true" : "false") +
        "\n  draw_buffers_in_psram: " + (options.lvgl_draw_buffers_in_psram ? "true" : "false") +
        "\n  psram_mode: " + options.lvgl_psram_mode + "\n";
}

std::string lvgl_metadata(const Options& options)
{
    return ",\n  \"lvgl_settings_version\": 1,\n  \"lvgl_board\": \"" + options.lvgl_board +
        "\",\n  \"lvgl_width\": " + std::to_string(options.lvgl_width) +
        ",\n  \"lvgl_height\": " + std::to_string(options.lvgl_height) +
        ",\n  \"lvgl_rotation\": " + std::to_string(options.lvgl_rotation) +
        ",\n  \"lvgl_buffer_lines\": " + std::to_string(options.lvgl_buffer_lines) +
        ",\n  \"lvgl_double_buffer\": " + (options.lvgl_double_buffer ? "true" : "false") +
        ",\n  \"lvgl_draw_buffers_in_psram\": " + (options.lvgl_draw_buffers_in_psram ? "true" : "false") +
        ",\n  \"lvgl_psram_mode\": \"" + options.lvgl_psram_mode + "\"";
}
}

std::string validate_lvgl_configuration(const Options& options)
{
    if (!detail::valid_lvgl_board(options.lvgl_board)) return "Select a supported LVGL display board or Custom callbacks.";
    if (!detail::valid_lvgl_psram_mode(options.lvgl_psram_mode)) return "Select Hardware default, Quad or Octal PSRAM mode.";
    if (options.lvgl_width < 64 || options.lvgl_width > 4096 || options.lvgl_height < 64 || options.lvgl_height > 4096)
        return "LVGL display width and height must be from 64 to 4096 pixels.";
    if (options.lvgl_rotation != 0 && options.lvgl_rotation != 90 && options.lvgl_rotation != 180 && options.lvgl_rotation != 270)
        return "LVGL rotation must be 0, 90, 180 or 270 degrees.";
    if (options.lvgl_buffer_lines < 1 || options.lvgl_buffer_lines > 128 || options.lvgl_buffer_lines > options.lvgl_height)
        return "LVGL draw buffers must contain 1 to 128 lines and fit the physical display height.";
    if (!options.lvgl) return {};
    if (options.lvgl_draw_buffers_in_psram && !detail::lvgl_psram_supported(options.board))
        return "The selected ESP32 processor does not support PSRAM. Clear LVGL draw buffers in PSRAM or select a supported processor.";
    if (options.lvgl_draw_buffers_in_psram && options.lvgl_psram_mode != "automatic" &&
        !detail::lvgl_psram_mode_selectable(options))
        return "An explicit PSRAM mode requires an ESP32-S3 custom display. Known board presets select their own memory mode.";
    const auto board = detail::effective_lvgl_board(options);
    if (board == "crowpanel_p4" && (options.board != Board::CrowPanelP4 || options.lvgl_width != 1024 || options.lvgl_height != 600))
        return "The CrowPanel P4 display requires the ESP32-P4 target and its 1024 x 600 physical resolution.";
    if (board == "crowpanel_advance_7_s3" && (options.board != Board::GenericS3 || options.lvgl_width != 800 || options.lvgl_height != 480))
        return "The CrowPanel Advance 7 display requires the ESP32-S3 target and its 800 x 480 physical resolution.";
    return {};
}
}

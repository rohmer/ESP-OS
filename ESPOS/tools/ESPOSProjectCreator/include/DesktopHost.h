#pragma once

#include <filesystem>

namespace espos::creator {

// Call create/close outside lv_lock: the Windows port has its own window thread.
// Protect application LVGL object access with lv_lock/lv_unlock on that backend.
bool create_desktop(int width, int height, const char* title);
void desktop_tick();
// A native close request stops the loop while preserving the display, allowing
// application state and UI workers to be torn down before close_desktop().
bool desktop_running();
void close_desktop();

// Writes a 32-bit BMP snapshot of the active LVGL screen, including headless
// displays. The file extension should be .bmp. No native capture API is used.
bool save_screenshot(const std::filesystem::path& destination);

} // namespace espos::creator

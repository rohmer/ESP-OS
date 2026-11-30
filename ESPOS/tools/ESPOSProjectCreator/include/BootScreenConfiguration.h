#pragma once
#include "ProjectGenerator.h"
#include <array>

namespace espos::creator::detail {
struct BootColorField { const char* yaml; const char* key; std::string Options::*member; };
inline constexpr std::array<BootColorField, 7> boot_colors{{
    {"background", "boot_background_color", &Options::boot_background_color},
    {"title", "boot_title_color", &Options::boot_title_color},
    {"text", "boot_text_color", &Options::boot_text_color},
    {"muted", "boot_muted_color", &Options::boot_muted_color},
    {"bar_background", "boot_bar_background_color", &Options::boot_bar_background_color},
    {"bar", "boot_bar_color", &Options::boot_bar_color},
    {"error", "boot_error_color", &Options::boot_error_color}
}};
inline constexpr const char* boot_logo_asset = "assets/boot/logo.png";
bool valid_boot_color(const std::string& value);
bool valid_boot_title(const std::string& value);
std::string boot_yaml(const Options& options);
std::string boot_metadata(const Options& options);
}

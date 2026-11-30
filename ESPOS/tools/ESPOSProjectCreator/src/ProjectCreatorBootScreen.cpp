#include "ProjectCreatorUI.h"
// LVGL 9.6 keeps cache invalidation outside its aggregate public header.
#include <src/misc/cache/instance/lv_image_cache.h>
#define LODEPNG_NO_COMPILE_CPP
#include <src/libs/lodepng/lodepng.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <stdexcept>

namespace espos::creator {
namespace {
struct ColorField { const char* label; std::string Options::*member; };
constexpr std::array<ColorField, 7> fields{{
    {"Background", &Options::boot_background_color},
    {"Title", &Options::boot_title_color},
    {"Status text", &Options::boot_text_color},
    {"Caption", &Options::boot_muted_color},
    {"Progress track", &Options::boot_bar_background_color},
    {"Progress fill", &Options::boot_bar_color},
    {"Failure", &Options::boot_error_color}
}};
std::uint32_t rgb(const std::string& input, std::uint32_t fallback) {
    if (input.size() != 7 || input[0] != '#') return fallback;
    std::uint32_t result = 0;
    const auto parsed = std::from_chars(input.data() + 1, input.data() + input.size(), result, 16);
    return parsed.ec == std::errc{} && parsed.ptr == input.data() + input.size() ? result : fallback;
}
lv_obj_t* label(lv_obj_t* parent, const char* caption, const lv_font_t* font = &lv_font_montserrat_14) {
    auto* object = lv_label_create(parent);
    lv_label_set_text(object, caption);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(0x17283e), 0);
    return object;
}
lv_obj_t* row(lv_obj_t* parent) {
    auto* object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_size(object, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(object, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(object, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(object, 8, 0);
    lv_obj_set_scrollable(object, false);
    return object;
}
lv_obj_t* column(lv_obj_t* parent) {
    auto* object = row(parent);
    lv_obj_set_flex_flow(object, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(object, 8, 0);
    lv_obj_set_flex_align(object, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return object;
}
lv_obj_t* action(lv_obj_t* parent, const char* caption, lv_event_cb_t callback, void* data) {
    auto* object = lv_button_create(parent);
    lv_obj_set_size(object, LV_SIZE_CONTENT, 38);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xf1f7f8), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0xd0dce5), 0);
    lv_obj_set_style_radius(object, 7, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, data);
    auto* title = label(object, caption);
    lv_obj_center(title);
    return object;
}
// Check dimensions before allowing the desktop PNG decoder to allocate pixels.
// The build generator performs full PNG validation and conversion separately.
bool preview_dimensions(const std::filesystem::path& path, unsigned& width, unsigned& height) {
    std::error_code error;
    if (path.empty() || !std::filesystem::is_regular_file(path, error) || error ||
        std::filesystem::file_size(path, error) > 2u * 1024u * 1024u || error) return false;
    std::ifstream stream(path, std::ios::binary);
    std::array<unsigned char, 29> bytes{};
    stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    constexpr unsigned char signature[] = {137,80,78,71,13,10,26,10};
    if (!stream || !std::equal(std::begin(signature), std::end(signature), bytes.begin()) ||
        bytes[8] || bytes[9] || bytes[10] || bytes[11] != 13 ||
        bytes[12] != 'I' || bytes[13] != 'H' || bytes[14] != 'D' || bytes[15] != 'R') return false;
    const auto number = [&](unsigned at) {
        return (unsigned(bytes[at]) << 24) | (unsigned(bytes[at+1]) << 16) |
               (unsigned(bytes[at+2]) << 8) | unsigned(bytes[at+3]);
    };
    width = number(16); height = number(20);
    return width && height && width <= 512 && height <= 512 && width * height <= 65536 &&
        bytes[24] == 8 && bytes[26] == 0 && bytes[27] == 0 && bytes[28] == 0 &&
        (bytes[25] == 0 || bytes[25] == 2 || bytes[25] == 3 || bytes[25] == 4 || bytes[25] == 6);
}
lv_draw_buf_t* decode_preview(const std::vector<std::uint8_t>& data, unsigned width, unsigned height) {
    LodePNGState state;
    lodepng_state_init(&state);
    state.info_raw.colortype = LCT_RGBA; state.info_raw.bitdepth = 8;
    // Bound actual decompression, rather than only trusting the PNG dimensions.
    state.decoder.zlibsettings.max_output_size = (std::size_t(width) * 4 + 1) * height;
#ifdef LODEPNG_COMPILE_ANCILLARY_CHUNKS
    state.decoder.read_text_chunks = 0;
    state.decoder.remember_unknown_chunks = 0;
    state.decoder.max_icc_size = 2 * 1024 * 1024;
#endif
    unsigned char* decoded = nullptr;
    unsigned actual_width = 0, actual_height = 0;
    const auto error = lodepng_decode(&decoded, &actual_width, &actual_height, &state, data.data(), data.size());
    lodepng_state_cleanup(&state);
    // The pinned LVGL LodePNG port returns an owned lv_draw_buf_t, not malloced
    // raw RGBA. Keep its allocator/release pairing and convert channels in place.
    auto* buffer = reinterpret_cast<lv_draw_buf_t*>(decoded);
    if (error || !buffer || actual_width != width || actual_height != height) {
        if (buffer) lv_draw_buf_destroy(buffer);
        return nullptr;
    }
    for (unsigned y = 0; y < height; ++y) {
        auto* pixels = buffer->data + std::size_t(y) * buffer->header.stride;
        for (unsigned x = 0; x < width; ++x) std::swap(pixels[x * 4], pixels[x * 4 + 2]);
    }
    return buffer;
}
}

void ProjectCreatorUI::build_boot_screen() {
    auto* tab = lv_tabview_add_tab(tabs_, "Boot");
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(tab, 16, 0);
    lv_obj_set_style_pad_row(tab, 12, 0);
    lv_obj_set_style_bg_color(tab, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
    label(tab, "Boot screen", &lv_font_montserrat_20);
    auto* description = label(tab, "Customize the startup screen. Service status and progress remain live.");
    lv_obj_set_width(description, LV_PCT(100));
    lv_obj_set_style_text_color(description, lv_color_hex(0x60748a), 0);

    auto* identity = row(tab);
    lv_obj_set_style_pad_column(identity, 16, 0);
    lv_obj_set_flex_align(identity, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    auto* title_column = column(identity);
    lv_obj_set_width(title_column, 0); lv_obj_set_flex_grow(title_column, 2);
    auto* logo_column = column(identity);
    lv_obj_set_width(logo_column, 0); lv_obj_set_flex_grow(logo_column, 3);
    auto* appearance = row(tab);
    lv_obj_set_style_pad_column(appearance, 20, 0);
    lv_obj_set_flex_align(appearance, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    auto* preview_column = column(appearance);
    lv_obj_set_width(preview_column, 0); lv_obj_set_flex_grow(preview_column, 4);
    auto* colors_column = column(appearance);
    lv_obj_set_width(colors_column, 0); lv_obj_set_flex_grow(colors_column, 6);

    boot_preview_ = lv_obj_create(preview_column);
    lv_obj_remove_style_all(boot_preview_);
    lv_obj_set_size(boot_preview_, LV_PCT(100), 212);
    lv_obj_set_flex_grow(boot_preview_, 0);
    lv_obj_set_style_bg_opa(boot_preview_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(boot_preview_, 8, 0);
    lv_obj_set_scrollable(boot_preview_, false);
    boot_preview_logo_ = lv_image_create(boot_preview_);
    lv_obj_set_size(boot_preview_logo_, 160, 48);
    lv_image_set_inner_align(boot_preview_logo_, LV_IMAGE_ALIGN_CONTAIN);
    lv_obj_set_hidden(boot_preview_logo_, true);
    boot_preview_title_ = label(boot_preview_, "", &lv_font_montserrat_20);
    lv_obj_set_width(boot_preview_title_, LV_PCT(90));
    lv_obj_set_height(boot_preview_title_, 26);
    lv_obj_set_style_text_align(boot_preview_title_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(boot_preview_title_, LV_LABEL_LONG_MODE_DOTS);
    boot_preview_caption_ = label(boot_preview_, "SYSTEM STARTUP");
    boot_preview_status_ = label(boot_preview_, "Starting application services...");
    lv_obj_set_width(boot_preview_status_, LV_PCT(94));
    lv_obj_set_style_text_align(boot_preview_status_, LV_TEXT_ALIGN_CENTER, 0);
    boot_preview_bar_ = lv_bar_create(boot_preview_);
    lv_obj_set_size(boot_preview_bar_, LV_PCT(84), 10);
    lv_bar_set_value(boot_preview_bar_, 62, LV_ANIM_OFF);
    boot_preview_percent_ = label(boot_preview_, "62%");
    for (auto* object : {boot_preview_title_, boot_preview_caption_, boot_preview_status_, boot_preview_bar_, boot_preview_percent_})
        lv_obj_set_clickable(object, false);
    auto* preview_note = label(preview_column, "Sample preview. The device reports actual startup progress.");
    lv_obj_set_width(preview_note, LV_PCT(100));
    lv_obj_set_style_text_color(preview_note, lv_color_hex(0x60748a), 0);

    const auto field = [&](lv_obj_t* parent, const std::string& value, unsigned length) {
        auto* object = lv_textarea_create(parent);
        lv_textarea_set_one_line(object, true);
        lv_textarea_set_max_length(object, length);
        lv_textarea_set_text(object, value.c_str());
        lv_obj_set_size(object, LV_PCT(100), 40);
        lv_obj_set_style_pad_all(object, 8, 0);
        lv_obj_set_scrollbar_mode(object, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_text_font(object, &lv_font_montserrat_14, 0);
        lv_obj_set_style_radius(object, 7, 0);
        lv_obj_set_style_border_color(object, lv_color_hex(0xd5dfeb), 0);
        lv_obj_set_style_border_color(object, lv_color_hex(0x087f8c), LV_STATE_FOCUSED);
        lv_obj_add_event_cb(object, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(object, textarea_focus, LV_EVENT_FOCUSED, this);
        lv_group_add_obj(input_group_, object);
        controls_.push_back(object);
        return object;
    };
    label(title_column, "Title");
    boot_title_ = field(title_column, initial_.boot_title, 96);
    label(logo_column, "Logo (optional PNG)");
    auto* logo_row = row(logo_column);
    boot_logo_ = field(logo_row, initial_.boot_logo.u8string(), 1024);
    lv_obj_set_width(boot_logo_, 0); lv_obj_set_flex_grow(boot_logo_, 1);
    lv_textarea_set_placeholder_text(boot_logo_, "No logo");
    boot_logo_browse_ = action(logo_row, "Browse", browse_boot_logo, this);
    controls_.push_back(boot_logo_browse_); lv_group_add_obj(input_group_, boot_logo_browse_);
    auto* logo_help = label(logo_column, "8-bit PNG, non-interlaced; up to 512 x 512 and 65,536 pixels.");
    lv_obj_set_width(logo_help, LV_PCT(100));
    lv_obj_set_style_text_color(logo_help, lv_color_hex(0x60748a), 0);
    label(colors_column, "Colors", &lv_font_montserrat_16);
    auto* palette = row(colors_column);
    lv_obj_set_flex_flow(palette, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(palette, 12, 0);
    lv_obj_set_style_pad_row(palette, 8, 0);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        auto* line = row(palette);
        lv_obj_set_width(line, LV_PCT(48));
        lv_obj_set_style_pad_column(line, 6, 0);
        auto* caption = label(line, fields[i].label);
        lv_obj_set_width(caption, 0); lv_obj_set_flex_grow(caption, 1);
        boot_swatches_[i] = lv_obj_create(line);
        lv_obj_remove_style_all(boot_swatches_[i]);
        lv_obj_set_size(boot_swatches_[i], 18, 22);
        lv_obj_set_style_bg_opa(boot_swatches_[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(boot_swatches_[i], 4, 0);
        boot_colors_[i] = field(line, initial_.*fields[i].member, 7);
        lv_textarea_set_accepted_chars(boot_colors_[i], "#0123456789abcdefABCDEF");
        lv_obj_set_width(boot_colors_[i], 96);
    }
    boot_failure_ = lv_checkbox_create(colors_column);
    lv_obj_set_style_text_font(boot_failure_, &lv_font_montserrat_14, 0);
    lv_checkbox_set_text(boot_failure_, "Preview failure colors");
    lv_obj_add_event_cb(boot_failure_, changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, boot_failure_); controls_.push_back(boot_failure_);
    auto* buttons = row(tab);
    for (auto* object : {action(buttons, "Restore defaults", boot_defaults_clicked, this),
                         action(buttons, "Load project settings", boot_load_clicked, this)}) {
        lv_group_add_obj(input_group_, object); controls_.push_back(object);
    }
    boot_status_ = label(tab, ""); lv_obj_set_width(boot_status_, LV_PCT(100));
}

void ProjectCreatorUI::set_boot_values(const Options& value) {
    updating_boot_ = true;
    lv_textarea_set_text(boot_title_, value.boot_title.c_str());
    lv_textarea_set_text(boot_logo_, value.boot_logo.u8string().c_str());
    for (std::size_t i = 0; i < fields.size(); ++i)
        lv_textarea_set_text(boot_colors_[i], (value.*fields[i].member).c_str());
    updating_boot_ = false;
}

void ProjectCreatorUI::clear_boot_logo_preview() {
    if (boot_preview_logo_) {
        lv_image_set_src(boot_preview_logo_, nullptr);
        lv_image_cache_drop(&boot_logo_image_);
    }
    boot_logo_bytes_.clear(); boot_logo_image_ = {};
    if (boot_logo_buffer_) lv_draw_buf_destroy(boot_logo_buffer_);
    boot_logo_buffer_ = nullptr; boot_logo_failed_ = false;
}

void ProjectCreatorUI::update_boot_screen() {
    if (!boot_status_ || updating_boot_) return;
    const auto value = options();
    if (!busy_ && value.lvgl) lv_obj_remove_state(boot_open_, LV_STATE_DISABLED);
    else lv_obj_add_state(boot_open_, LV_STATE_DISABLED);
    const Options defaults;
    std::array<std::uint32_t, 7> colors{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        colors[i] = rgb(value.*fields[i].member, rgb(defaults.*fields[i].member, 0));
        lv_obj_set_style_bg_color(boot_swatches_[i], lv_color_hex(colors[i]), 0);
    }
    const bool failed = lv_obj_has_state(boot_failure_, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(boot_preview_, lv_color_hex(colors[0]), 0);
    lv_label_set_text(boot_preview_title_, value.boot_title.c_str());
    lv_obj_set_style_text_color(boot_preview_title_, lv_color_hex(colors[1]), 0);
    lv_obj_set_style_text_color(boot_preview_status_, lv_color_hex(colors[2]), 0);
    lv_obj_set_style_text_color(boot_preview_caption_, lv_color_hex(colors[3]), 0);
    lv_obj_set_style_bg_color(boot_preview_bar_, lv_color_hex(colors[4]), LV_PART_MAIN);
    lv_obj_set_style_bg_color(boot_preview_bar_, lv_color_hex(colors[failed ? 6 : 5]), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(boot_preview_percent_, lv_color_hex(colors[failed ? 6 : 5]), 0);
    lv_label_set_text(boot_preview_caption_, failed ? "STARTUP FAILED" : "SYSTEM STARTUP");
    lv_label_set_text(boot_preview_status_, failed ? "A startup service failed" : "Starting application services...");
    unsigned width = 0, height = 0;
    bool has_logo = preview_dimensions(value.boot_logo, width, height);
    const auto source = has_logo ? std::filesystem::absolute(value.boot_logo).generic_u8string() : std::string{};
    std::error_code file_error;
    const auto stamp = has_logo ? std::filesystem::last_write_time(value.boot_logo, file_error) : std::filesystem::file_time_type{};
    if (source != boot_logo_source_ || stamp != boot_logo_stamp_) {
        clear_boot_logo_preview();
        boot_logo_source_ = source;
        boot_logo_stamp_ = stamp;
        if (has_logo) {
            std::ifstream input(value.boot_logo, std::ios::binary | std::ios::ate);
            const auto length = input.tellg();
            if (input && length > 0 && length <= 2 * 1024 * 1024) {
                boot_logo_bytes_.resize(static_cast<std::size_t>(length));
                input.seekg(0); input.read(reinterpret_cast<char*>(boot_logo_bytes_.data()), length);
                const auto snapshot_u32 = [&](unsigned at) {
                    return (unsigned(boot_logo_bytes_[at]) << 24) | (unsigned(boot_logo_bytes_[at+1]) << 16) |
                        (unsigned(boot_logo_bytes_[at+2]) << 8) | unsigned(boot_logo_bytes_[at+3]);
                };
                // Validate the captured bytes too, in case the file changed
                // between the header probe and the bounded full read.
                if (input && boot_logo_bytes_.size() >= 29 && snapshot_u32(16) == width && snapshot_u32(20) == height &&
                    boot_logo_bytes_[24] == 8 && boot_logo_bytes_[28] == 0) {
                    boot_logo_buffer_ = decode_preview(boot_logo_bytes_, width, height);
                    if (boot_logo_buffer_) {
                        boot_logo_image_.header.magic = LV_IMAGE_HEADER_MAGIC;
                        boot_logo_image_.header.cf = LV_COLOR_FORMAT_ARGB8888;
                        boot_logo_image_.header.w = width; boot_logo_image_.header.h = height;
                        boot_logo_image_.header.stride = boot_logo_buffer_->header.stride;
                        boot_logo_image_.data = boot_logo_buffer_->data;
                        boot_logo_image_.data_size = boot_logo_buffer_->data_size;
                        lv_image_set_src(boot_preview_logo_, &boot_logo_image_);
                    }
                } else boot_logo_bytes_.clear();
            }
            boot_logo_failed_ = !boot_logo_buffer_;
            boot_logo_bytes_.clear();
        }
    }
    has_logo = has_logo && boot_logo_buffer_;
    if (has_logo) {
        lv_obj_set_hidden(boot_preview_logo_, false);
        lv_obj_align(boot_preview_logo_, LV_ALIGN_TOP_MID, 0, 10);
    } else lv_obj_set_hidden(boot_preview_logo_, true);
    lv_obj_align(boot_preview_title_, LV_ALIGN_TOP_MID, 0, has_logo ? 68 : 30);
    lv_obj_align(boot_preview_caption_, LV_ALIGN_TOP_MID, 0, has_logo ? 100 : 70);
    lv_obj_align(boot_preview_status_, LV_ALIGN_TOP_MID, 0, 132);
    lv_obj_align(boot_preview_bar_, LV_ALIGN_TOP_MID, 0, 165);
    lv_obj_align(boot_preview_percent_, LV_ALIGN_TOP_MID, 0, 187);
    auto problem = validate_boot_configuration(value);
    if (problem.empty() && boot_logo_failed_)
        problem = "The logo could not be decoded. Select a valid non-interlaced, 8-bit PNG.";
    lv_label_set_text(boot_status_, !problem.empty() ? problem.c_str() : value.lvgl ?
        "Generate or regenerate to apply these settings. Live progress stays enabled." :
        "Choose the Full profile and enable LVGL to display this boot screen.");
    lv_obj_set_style_text_color(boot_status_, lv_color_hex(problem.empty() ? 0x60748a : 0xae482c), 0);
}

void ProjectCreatorUI::show_boot_screen() { lv_tabview_set_active(tabs_, 7, LV_ANIM_OFF); }
void ProjectCreatorUI::boot_open_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->show_boot_screen();
}
void ProjectCreatorUI::browse_boot_logo(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->choose_folder(self->boot_logo_, true);
}
void ProjectCreatorUI::boot_defaults_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->set_boot_values(Options{}); self->update_preview();
}
void ProjectCreatorUI::boot_load_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto value = self->options();
    if (load_boot_configuration(value.output_parent / value.project_name, value)) {
        self->set_boot_values(value); self->update_preview();
    } else {
        lv_label_set_text(self->boot_status_, "No valid boot-screen settings were found in the selected project.");
        lv_obj_set_style_text_color(self->boot_status_, lv_color_hex(0xae482c), 0);
    }
}

void ProjectCreatorUI::verify_boot_screen_interactions() {
    const auto original = options();
    const auto tab = lv_tabview_get_tab_active(tabs_);
    show_boot_screen();
    if (lv_tabview_get_tab_active(tabs_) != 7) throw std::runtime_error("Boot controls did not open");
    auto changed = original;
    changed.boot_title = "My Device";
    changed.boot_background_color = "#112233";
    changed.boot_bar_color = "#abcdef";
    changed.boot_logo.clear();
    set_boot_values(changed); update_preview();
    if (options().boot_title != changed.boot_title || options().boot_background_color != "#112233" ||
        std::string(lv_label_get_text(boot_preview_title_)) != changed.boot_title)
        throw std::runtime_error("Boot title/color controls did not update their preview");
    lv_obj_add_state(boot_failure_, LV_STATE_CHECKED); update_preview();
    if (std::string(lv_label_get_text(boot_preview_caption_)) != "STARTUP FAILED")
        throw std::runtime_error("Boot failure preview did not update");
    lv_obj_remove_state(boot_failure_, LV_STATE_CHECKED);
    lv_textarea_set_text(boot_colors_[0], "#12"); update_preview();
    if (validate_boot_configuration(options()).empty()) throw std::runtime_error("Invalid boot color was accepted");
    lv_obj_send_event(boot_logo_browse_, LV_EVENT_CLICKED, nullptr);
    if (!picker_files_ || picker_target_ != boot_logo_ || lv_group_get_default() != picker_group_)
        throw std::runtime_error("Logo browser did not acquire its field and focus");
    close_folder_picker();
    set_boot_values(original); update_preview();
    lv_tabview_set_active(tabs_, tab, LV_ANIM_OFF);
    const auto restored = options();
    if (restored.boot_title != original.boot_title || restored.boot_logo != original.boot_logo ||
        restored.boot_background_color != original.boot_background_color || restored.boot_bar_color != original.boot_bar_color)
        throw std::runtime_error("Boot interaction checks did not restore settings");
}
} // namespace espos::creator

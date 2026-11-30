#include "ProjectCreatorUI.h"
#include "LvglConfiguration.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <stdexcept>
#include <string_view>

namespace espos::creator {
namespace {
constexpr std::array<const char*, 4> board_ids{
    "automatic", "custom", "crowpanel_p4", "crowpanel_advance_7_s3"};
constexpr std::array<unsigned, 4> rotations{0, 90, 180, 270};
constexpr std::array<const char*, 3> psram_modes{"automatic", "quad", "octal"};

void check(lv_obj_t* object, bool enabled) {
    if (enabled) lv_obj_add_state(object, LV_STATE_CHECKED);
    else lv_obj_remove_state(object, LV_STATE_CHECKED);
}
void enable(lv_obj_t* object, bool enabled) {
    if (enabled) lv_obj_remove_state(object, LV_STATE_DISABLED);
    else lv_obj_add_state(object, LV_STATE_DISABLED);
}
lv_obj_t* group(lv_obj_t* parent, lv_flex_flow_t flow, int padding = 0) {
    auto* object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_size(object, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(object, flow);
    lv_obj_set_style_pad_all(object, padding, 0);
    lv_obj_set_style_pad_row(object, 6, 0);
    lv_obj_set_style_pad_column(object, 16, 0);
    lv_obj_set_scrollable(object, false);
    return object;
}
lv_obj_t* label(lv_obj_t* parent, const char* text, const lv_font_t* font = &lv_font_montserrat_14) {
    auto* object = lv_label_create(parent);
    lv_label_set_text(object, text);
    lv_obj_set_width(object, LV_PCT(100));
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(0x17283e), 0);
    lv_obj_set_style_text_line_space(object, 3, 0);
    return object;
}
lv_obj_t* note(lv_obj_t* parent, const char* text) {
    auto* object = label(parent, text);
    lv_obj_set_style_text_color(object, lv_color_hex(0x60748a), 0);
    return object;
}
unsigned number(lv_obj_t* field) {
    const std::string_view text = lv_textarea_get_text(field);
    unsigned value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() ? value : 0;
}
void select_target(lv_obj_t* dropdown, Board target) {
    const auto& targets = supported_targets();
    const auto found = std::find_if(targets.begin(), targets.end(), [&](const auto& item) { return item.board == target; });
    if (found != targets.end()) lv_dropdown_set_selected(dropdown, static_cast<uint32_t>(found - targets.begin()));
}
}

void ProjectCreatorUI::build_lvgl() {
    auto* tab = lv_tabview_add_tab(tabs_, "LVGL");
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(tab, 14, 0);
    lv_obj_set_style_pad_row(tab, 8, 0);
    lv_obj_set_style_bg_color(tab, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
    auto* heading = group(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(heading, 6, 0);
    label(heading, "LVGL display setup", &lv_font_montserrat_20);
    note(heading, "Choose the display hardware and rendering buffers for your application.");

    const auto checkbox = [&](lv_obj_t* parent, const char* title, lv_event_cb_t callback) {
        auto* object = lv_checkbox_create(parent);
        lv_checkbox_set_text(object, title);
        lv_obj_set_style_text_font(object, &lv_font_montserrat_14, 0);
        lv_obj_add_event_cb(object, callback, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object);
        return object;
    };
    auto* enabled = group(tab, LV_FLEX_FLOW_COLUMN, 10);
    lv_obj_set_style_bg_color(enabled, lv_color_hex(0xf4f8fb), 0);
    lv_obj_set_style_bg_opa(enabled, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(enabled, 1, 0);
    lv_obj_set_style_border_color(enabled, lv_color_hex(0xdce5ee), 0);
    lv_obj_set_style_radius(enabled, 10, 0);
    lvgl_enabled_ = checkbox(enabled, "Enable LVGL graphics", lvgl_enabled_changed);
    note(enabled, "Graphics use the Full services profile. The boot screen and your selected UI share this display.");

    auto* hardware = group(tab, LV_FLEX_FLOW_COLUMN);
    label(hardware, "Board preset");
    lvgl_board_ = lv_dropdown_create(hardware);
    lv_dropdown_set_options(lvgl_board_,
        "Automatic for target processor\nCustom display and touch port\n"
        "Elecrow CrowPanel Advanced 9-inch ESP32-P4\n"
        "Elecrow CrowPanel Advance 7-inch ESP32-S3 (V1.3-V1.5)");
    lv_obj_set_width(lvgl_board_, LV_PCT(100));
    lv_obj_add_event_cb(lvgl_board_, lvgl_board_changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, lvgl_board_); controls_.push_back(lvgl_board_);
    lvgl_port_info_ = note(hardware, "");

    const auto field = [&](lv_obj_t* parent, const char* title, unsigned digits) {
        auto* cell = group(parent, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_width(cell, 0); lv_obj_set_flex_grow(cell, 1);
        label(cell, title);
        auto* object = lv_textarea_create(cell);
        lv_textarea_set_one_line(object, true);
        lv_textarea_set_max_length(object, digits);
        lv_textarea_set_accepted_chars(object, "0123456789");
        lv_obj_set_size(object, LV_PCT(100), 42);
        lv_obj_set_style_pad_all(object, 8, 0);
        lv_obj_set_scrollbar_mode(object, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_text_font(object, &lv_font_montserrat_14, 0);
        lv_obj_set_style_radius(object, 7, 0);
        lv_obj_set_style_border_color(object, lv_color_hex(0xd5dfeb), 0);
        lv_obj_set_style_border_color(object, lv_color_hex(0x087f8c), LV_STATE_FOCUSED);
        lv_obj_add_event_cb(object, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(object, textarea_focus, LV_EVENT_FOCUSED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object);
        return object;
    };
    auto* geometry = group(tab, LV_FLEX_FLOW_ROW);
    lvgl_width_ = field(geometry, "Panel width (px)", 4);
    lvgl_height_ = field(geometry, "Panel height (px)", 4);
    auto* orientation = group(geometry, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(orientation, 0); lv_obj_set_flex_grow(orientation, 1);
    label(orientation, "Rotation");
    lvgl_rotation_ = lv_dropdown_create(orientation);
    lv_dropdown_set_options(lvgl_rotation_, "0 degrees\n90 degrees\n180 degrees\n270 degrees");
    lv_obj_set_size(lvgl_rotation_, LV_PCT(100), 42);
    lv_obj_add_event_cb(lvgl_rotation_, changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, lvgl_rotation_); controls_.push_back(lvgl_rotation_);

    auto* rendering = group(tab, LV_FLEX_FLOW_ROW);
    lvgl_buffer_lines_ = field(rendering, "Draw buffer lines", 3);
    auto* psram_hardware = group(rendering, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(psram_hardware, 0); lv_obj_set_flex_grow(psram_hardware, 1);
    label(psram_hardware, "PSRAM bus mode");
    lvgl_psram_mode_ = lv_dropdown_create(psram_hardware);
    lv_dropdown_set_options(lvgl_psram_mode_, "Hardware default\nQuad\nOctal (OPI)");
    lv_obj_set_size(lvgl_psram_mode_, LV_PCT(100), 42);
    lv_obj_add_event_cb(lvgl_psram_mode_, changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, lvgl_psram_mode_); controls_.push_back(lvgl_psram_mode_);
    auto* buffering = group(rendering, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(buffering, 0); lv_obj_set_flex_grow(buffering, 2);
    label(buffering, "Rendering");
    lvgl_double_buffer_ = checkbox(buffering, "Use two draw buffers", changed);
    lvgl_draw_buffers_in_psram_ = checkbox(buffering, "Put draw buffers in PSRAM", changed);
    note(buffering, "Unchecked uses internal RAM. PSRAM must be available on the target.");
    note(tab, "Custom ESP32-S3: match the module's PSRAM bus. This does not change panel resolution. Known presets select their own mode.");
    lvgl_memory_info_ = note(tab, "");

    auto* actions = group(tab, LV_FLEX_FLOW_ROW_WRAP);
    const auto action = [&](const char* text, lv_event_cb_t callback) {
        auto* object = lv_button_create(actions);
        lv_obj_set_size(object, LV_SIZE_CONTENT, 38);
        lv_obj_set_style_bg_color(object, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_border_width(object, 1, 0);
        lv_obj_set_style_border_color(object, lv_color_hex(0xd0dce5), 0);
        lv_obj_set_style_shadow_width(object, 0, 0);
        lv_obj_set_style_radius(object, 7, 0);
        auto* caption = lv_label_create(object); lv_label_set_text(caption, text); lv_obj_center(caption);
        lv_obj_set_style_text_font(caption, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(caption, lv_color_hex(0x17283e), 0);
        lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object);
        return object;
    };
    lvgl_defaults_ = action("Restore defaults", lvgl_defaults_clicked);
    action("Load project settings", lvgl_load_clicked);
    lvgl_status_ = note(tab, "");
    set_lvgl_values(initial_);
}

void ProjectCreatorUI::read_lvgl_values(Options& value) const {
    if (!lvgl_board_) return;
    const auto board = lv_dropdown_get_selected(lvgl_board_);
    value.lvgl_board = board_ids[std::min<size_t>(board, board_ids.size() - 1)];
    value.lvgl_width = number(lvgl_width_); value.lvgl_height = number(lvgl_height_);
    value.lvgl_rotation = rotations[std::min<size_t>(lv_dropdown_get_selected(lvgl_rotation_), rotations.size() - 1)];
    value.lvgl_buffer_lines = number(lvgl_buffer_lines_);
    value.lvgl_double_buffer = lv_obj_has_state(lvgl_double_buffer_, LV_STATE_CHECKED);
    value.lvgl_draw_buffers_in_psram = lv_obj_has_state(lvgl_draw_buffers_in_psram_, LV_STATE_CHECKED);
    value.lvgl_psram_mode = psram_modes[std::min<size_t>(lv_dropdown_get_selected(lvgl_psram_mode_), psram_modes.size() - 1)];
}

void ProjectCreatorUI::set_lvgl_values(const Options& value) {
    updating_lvgl_ = true;
    check(lvgl_, value.lvgl); check(lvgl_enabled_, value.lvgl);
    const auto found = std::find_if(board_ids.begin(), board_ids.end(), [&](const char* item) { return value.lvgl_board == item; });
    lv_dropdown_set_selected(lvgl_board_, found == board_ids.end() ? 0 : static_cast<uint32_t>(found - board_ids.begin()));
    lv_textarea_set_text(lvgl_width_, std::to_string(value.lvgl_width).c_str());
    lv_textarea_set_text(lvgl_height_, std::to_string(value.lvgl_height).c_str());
    const auto angle = std::find(rotations.begin(), rotations.end(), value.lvgl_rotation);
    lv_dropdown_set_selected(lvgl_rotation_, angle == rotations.end() ? 0 : static_cast<uint32_t>(angle - rotations.begin()));
    lv_textarea_set_text(lvgl_buffer_lines_, std::to_string(value.lvgl_buffer_lines).c_str());
    check(lvgl_double_buffer_, value.lvgl_double_buffer);
    check(lvgl_draw_buffers_in_psram_, value.lvgl_draw_buffers_in_psram);
    const auto mode = std::find_if(psram_modes.begin(), psram_modes.end(), [&](const char* item) { return value.lvgl_psram_mode == item; });
    lv_dropdown_set_selected(lvgl_psram_mode_, mode == psram_modes.end() ? 0 : static_cast<uint32_t>(mode - psram_modes.begin()));
    updating_lvgl_ = false;
}

void ProjectCreatorUI::update_lvgl() {
    if (!lvgl_status_ || updating_lvgl_) return;
    const auto value = options();
    check(lvgl_enabled_, value.lvgl);
    const bool editable = !busy_ && value.lvgl && value.profile == Profile::Full;
    enable(lvgl_enabled_, !busy_);
    for (auto* field : {lvgl_board_, lvgl_rotation_, lvgl_buffer_lines_, lvgl_double_buffer_, lvgl_draw_buffers_in_psram_}) enable(field, editable);
    enable(lvgl_psram_mode_, editable && value.lvgl_draw_buffers_in_psram && detail::lvgl_psram_mode_selectable(value));
    const auto effective = detail::effective_lvgl_board(value);
    const bool fixed = effective == "crowpanel_p4" || effective == "crowpanel_advance_7_s3";
    enable(lvgl_width_, editable && !fixed); enable(lvgl_height_, editable && !fixed);
    const char* info = effective == "crowpanel_advance_7_s3" ?
        "800 x 480 RGB, GT911 touch and LovyanGFX. Includes 16 MiB flash and octal PSRAM setup." :
        effective == "crowpanel_p4" ?
        "1024 x 600 MIPI DSI panel with the existing native ESP-IDF display and touch drivers." :
        "Custom hardware uses your display/touch port. Automatic selects the existing P4 port on ESP32-P4; other processors use a custom port.";
    lv_label_set_text(lvgl_port_info_, info);
    const auto bytes = 2ULL * std::min(value.lvgl_width, 4096u) * std::min(value.lvgl_buffer_lines, 128u) * (value.lvgl_double_buffer ? 2u : 1u);
    const bool portrait = value.lvgl_rotation == 90 || value.lvgl_rotation == 270;
    const auto memory = "RGB565 draw buffers: " + std::to_string(bytes / 1024) +
        (value.lvgl_draw_buffers_in_psram ? " KiB in PSRAM. Logical display: " : " KiB in internal RAM. Logical display: ") +
        std::to_string(portrait ? value.lvgl_height : value.lvgl_width) + " x " +
        std::to_string(portrait ? value.lvgl_width : value.lvgl_height) + ". Panel framebuffers use additional memory.";
    lv_label_set_text(lvgl_memory_info_, memory.c_str());
    const auto problem = validate_lvgl_configuration(value);
    lv_obj_set_hidden(lvgl_status_, problem.empty() && value.lvgl);
    lv_label_set_text(lvgl_status_, !problem.empty() ? problem.c_str() : !value.lvgl ?
        "LVGL is disabled. Your display preferences are remembered." :
        "");
    lv_obj_set_style_text_color(lvgl_status_, lv_color_hex(problem.empty() ? 0x60748a : 0xae482c), 0);
}

void ProjectCreatorUI::show_lvgl() { lv_tabview_set_active(tabs_, 9, LV_ANIM_OFF); }
void ProjectCreatorUI::lvgl_open_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->show_lvgl();
}
void ProjectCreatorUI::lvgl_enabled_changed(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    if (self->updating_lvgl_) return;
    const bool enabled = lv_obj_has_state(self->lvgl_enabled_, LV_STATE_CHECKED);
    if (enabled) lv_dropdown_set_selected(self->profile_, 1);
    check(self->lvgl_, enabled); changed(event);
}
void ProjectCreatorUI::lvgl_board_changed(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    if (self->updating_lvgl_) return;
    auto value = self->options();
    if (value.lvgl_board == "crowpanel_advance_7_s3") {
        select_target(self->board_, Board::GenericS3);
        value.lvgl_width = 800; value.lvgl_height = 480;
        value.lvgl_buffer_lines = 40; value.lvgl_double_buffer = true;
        value.lvgl_draw_buffers_in_psram = false;
        value.lvgl_psram_mode = "automatic";
    } else if (value.lvgl_board == "crowpanel_p4") {
        select_target(self->board_, Board::CrowPanelP4);
        value.lvgl_width = 1024; value.lvgl_height = 600;
        value.lvgl_buffer_lines = 16; value.lvgl_double_buffer = false;
        value.lvgl_draw_buffers_in_psram = false;
        value.lvgl_psram_mode = "automatic";
    }
    self->set_lvgl_values(value); changed(event);
}
void ProjectCreatorUI::lvgl_defaults_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto value = self->options(); const Options defaults;
    value.lvgl_board = defaults.lvgl_board;
    value.lvgl_width = defaults.lvgl_width; value.lvgl_height = defaults.lvgl_height;
    value.lvgl_rotation = defaults.lvgl_rotation; value.lvgl_buffer_lines = defaults.lvgl_buffer_lines;
    value.lvgl_double_buffer = defaults.lvgl_double_buffer;
    value.lvgl_draw_buffers_in_psram = defaults.lvgl_draw_buffers_in_psram;
    value.lvgl_psram_mode = defaults.lvgl_psram_mode;
    self->set_lvgl_values(value); changed(event);
}
void ProjectCreatorUI::lvgl_load_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto value = self->options();
    if (load_lvgl_configuration(value.output_parent / value.project_name, value)) {
        if (value.lvgl_board == "crowpanel_advance_7_s3") select_target(self->board_, Board::GenericS3);
        if (value.lvgl_board == "crowpanel_p4") select_target(self->board_, Board::CrowPanelP4);
        if (value.lvgl) lv_dropdown_set_selected(self->profile_, 1);
        self->set_lvgl_values(value); changed(event);
    } else {
        lv_obj_set_hidden(self->lvgl_status_, false);
        lv_label_set_text(self->lvgl_status_, "No valid LVGL setup was found in the selected project.");
        lv_obj_set_style_text_color(self->lvgl_status_, lv_color_hex(0xae482c), 0);
    }
}

void ProjectCreatorUI::verify_lvgl_interactions() {
    const auto original = options();
    const auto tab = lv_tabview_get_tab_active(tabs_);
    const auto target = lv_dropdown_get_selected(board_), profile = lv_dropdown_get_selected(profile_);
    const bool done = finished_, success = succeeded_;
    const auto active = original.lvgl;
    lv_obj_send_event(lvgl_open_, LV_EVENT_CLICKED, nullptr);
    if (lv_tabview_get_tab_active(tabs_) != 9) throw std::runtime_error("LVGL setup shortcut did not open its tab");
    check(lvgl_enabled_, true); lv_obj_send_event(lvgl_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_dropdown_set_selected(lvgl_board_, 3); lv_obj_send_event(lvgl_board_, LV_EVENT_VALUE_CHANGED, nullptr);
    auto value = options();
    if (!value.lvgl || value.profile != Profile::Full || value.board != Board::GenericS3 ||
        value.lvgl_board != "crowpanel_advance_7_s3" || value.lvgl_width != 800 || value.lvgl_height != 480 ||
        value.lvgl_buffer_lines != 40 || !value.lvgl_double_buffer || value.lvgl_draw_buffers_in_psram ||
        !validate_lvgl_configuration(value).empty() ||
        !lv_obj_has_state(lvgl_width_, LV_STATE_DISABLED) ||
        !lv_obj_has_state(lvgl_psram_mode_, LV_STATE_DISABLED))
        throw std::runtime_error("The Advance 7 LVGL preset did not select its processor, geometry and buffers");
    if (std::string(lv_label_get_text(lvgl_memory_info_)).find("in internal RAM") == std::string::npos)
        throw std::runtime_error("The default draw-buffer memory summary did not show internal RAM");
    check(lvgl_draw_buffers_in_psram_, true);
    lv_obj_send_event(lvgl_draw_buffers_in_psram_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!options().lvgl_draw_buffers_in_psram ||
        std::string(lv_label_get_text(lvgl_memory_info_)).find("in PSRAM") == std::string::npos)
        throw std::runtime_error("The draw-buffer PSRAM selection or memory summary was not applied");
    check(lvgl_enabled_, false); lv_obj_send_event(lvgl_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!options().lvgl_draw_buffers_in_psram || !lv_obj_has_state(lvgl_draw_buffers_in_psram_, LV_STATE_DISABLED))
        throw std::runtime_error("Disabling LVGL discarded its draw-buffer memory preference");
    check(lvgl_enabled_, true); lv_obj_send_event(lvgl_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (lv_obj_has_state(lvgl_draw_buffers_in_psram_, LV_STATE_DISABLED))
        throw std::runtime_error("Enabling LVGL did not enable the draw-buffer PSRAM control");
    lv_dropdown_set_selected(lvgl_rotation_, 1); lv_obj_send_event(lvgl_rotation_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().lvgl_rotation != 90) throw std::runtime_error("LVGL rotation was not applied");
    lv_textarea_set_text(lvgl_buffer_lines_, "0");
    if (validate_lvgl_configuration(options()).empty()) throw std::runtime_error("An invalid LVGL buffer size was accepted");
    lv_dropdown_set_selected(lvgl_board_, 2); lv_obj_send_event(lvgl_board_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().board != Board::CrowPanelP4 || options().lvgl_width != 1024 || options().lvgl_double_buffer ||
        options().lvgl_draw_buffers_in_psram)
        throw std::runtime_error("The existing P4 LVGL preset was not preserved");
    lv_dropdown_set_selected(lvgl_board_, 1); lv_obj_send_event(lvgl_board_, LV_EVENT_VALUE_CHANGED, nullptr);
    select_target(board_, Board::GenericS3); lv_obj_send_event(board_, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_textarea_set_text(lvgl_width_, "800"); lv_textarea_set_text(lvgl_height_, "480");
    lv_dropdown_set_selected(lvgl_board_, 0); lv_obj_send_event(lvgl_board_, LV_EVENT_VALUE_CHANGED, nullptr);
    select_target(board_, Board::CrowPanelP4); lv_obj_send_event(board_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().lvgl_width != 1024 || options().lvgl_height != 600 ||
        options().lvgl_buffer_lines != 16 || options().lvgl_double_buffer || options().lvgl_draw_buffers_in_psram ||
        !validate_lvgl_configuration(options()).empty())
        throw std::runtime_error("Automatic P4 selection retained a custom board's incompatible geometry");
    check(lvgl_draw_buffers_in_psram_, true);
    lv_obj_send_event(lvgl_draw_buffers_in_psram_, LV_EVENT_VALUE_CHANGED, nullptr);
    select_target(board_, Board::GenericS3); lv_obj_send_event(board_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (lv_obj_has_state(lvgl_psram_mode_, LV_STATE_DISABLED))
        throw std::runtime_error("Custom S3 PSRAM mode selection was not enabled");
    lv_dropdown_set_selected(lvgl_psram_mode_, 2); lv_obj_send_event(lvgl_psram_mode_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().lvgl_psram_mode != "octal" || options().lvgl_width != 1024 || options().lvgl_height != 600)
        throw std::runtime_error("Octal PSRAM selection changed panel geometry or was not applied");
    check(lvgl_draw_buffers_in_psram_, false); lv_obj_send_event(lvgl_draw_buffers_in_psram_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().lvgl_psram_mode != "octal" || !lv_obj_has_state(lvgl_psram_mode_, LV_STATE_DISABLED))
        throw std::runtime_error("Internal draw buffers discarded the dormant PSRAM mode or left it editable");
    lv_obj_send_event(lvgl_defaults_, LV_EVENT_CLICKED, nullptr);
    if (options().lvgl_draw_buffers_in_psram || options().lvgl_psram_mode != "automatic" ||
        lv_obj_has_state(lvgl_draw_buffers_in_psram_, LV_STATE_CHECKED))
        throw std::runtime_error("Restoring default draw-buffer settings did not select internal RAM");
    lv_dropdown_set_selected(board_, target); lv_dropdown_set_selected(profile_, profile);
    auto restore = original; restore.lvgl = active; set_lvgl_values(restore);
    check(wifi_, original.wifi); check(task_scheduler_, original.task_scheduler); check(grasp_, original.grasp);
    update_preview(); lv_tabview_set_active(tabs_, tab, LV_ANIM_OFF);
    const auto restored = options();
    if (restored.lvgl != original.lvgl || restored.board != original.board || restored.profile != original.profile ||
        restored.lvgl_board != original.lvgl_board || restored.lvgl_width != original.lvgl_width ||
        restored.lvgl_height != original.lvgl_height || restored.lvgl_rotation != original.lvgl_rotation ||
        restored.lvgl_buffer_lines != original.lvgl_buffer_lines || restored.lvgl_double_buffer != original.lvgl_double_buffer ||
        restored.lvgl_draw_buffers_in_psram != original.lvgl_draw_buffers_in_psram || restored.lvgl_psram_mode != original.lvgl_psram_mode)
        throw std::runtime_error("LVGL interaction checks did not restore the requested setup");
    finished_ = done; succeeded_ = success;
}
} // namespace espos::creator

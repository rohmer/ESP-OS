#include "ProjectCreatorUI.h"
#include "Settings.h"
#include "SerialMonitorReconnect.h"
#include "QemuRunner.h"
#include "UiDesigner.h"
#include "LvglConfiguration.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"

#include <algorithm>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <fstream>
#include <regex>
#include <charconv>
#include <string_view>
#include <utility>
#include <cctype>

namespace espos::creator {
namespace {
constexpr uint32_t ink = 0x17283e, muted = 0x60748a, accent = 0x087f8c;
bool destination_exists(const Options& options) {
    std::error_code error;
    return !options.project_name.empty() &&
        std::filesystem::exists(std::filesystem::symlink_status(options.output_parent / options.project_name, error));
}
void color(lv_obj_t* object, uint32_t rgb) {
    lv_obj_set_style_text_color(object, lv_color_hex(rgb), 0);
}
lv_obj_t* text(lv_obj_t* parent, const char* value, const lv_font_t* font = &lv_font_montserrat_16) {
    auto label = lv_label_create(parent);
    lv_label_set_text(label, value);
    lv_obj_set_style_text_font(label, font, 0);
    color(label, ink);
    return label;
}
lv_obj_t* box(lv_obj_t* parent, lv_flex_flow_t flow, int padding = 0) {
    auto object = lv_obj_create(parent);
    lv_obj_set_size(object, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(object, flow);
    lv_obj_set_style_pad_all(object, padding, 0);
    lv_obj_set_style_pad_row(object, 10, 0);
    lv_obj_set_style_pad_column(object, 12, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    return object;
}
lv_obj_t* card(lv_obj_t* parent) {
    auto object = box(parent, LV_FLEX_FLOW_COLUMN, 18);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, 10, 0);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0xdce5ee), 0);
    lv_obj_add_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(object, LV_DIR_VER);
    return object;
}
lv_obj_t* button(lv_obj_t* parent, const char* caption, lv_event_cb_t callback, void* data) {
    auto object = lv_button_create(parent);
    lv_obj_set_size(object, LV_SIZE_CONTENT, 42);
    lv_obj_set_style_radius(object, 6, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xf7f9fc), 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xeaf2f5), LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xdcecef), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(0xdce5ee), 0);
    lv_obj_set_style_border_color(object, lv_color_hex(accent), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_opa(object, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, data);
    auto label = text(object, caption, &lv_font_montserrat_14);
    lv_obj_center(label);
    return object;
}
void primary(lv_obj_t* object) {
    lv_obj_set_style_bg_color(object, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x076b76), LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(object, lv_color_hex(0x055661), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(object, lv_color_hex(accent), 0);
    color(lv_obj_get_child(object, 0), 0xffffff);
}
void separator(lv_obj_t* parent) {
    auto* line = lv_obj_create(parent);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(line, lv_color_hex(0xe8eef4), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(line, false);
}
std::string compact_bytes(uintmax_t bytes) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << bytes / (1024.0 * 1024.0) << " MiB";
    return out.str();
}
int integer_field(lv_obj_t* field, int invalid = -999) {
    const std::string_view value = lv_textarea_get_text(field);
    int number = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size() ? number : invalid;
}
}

ProjectCreatorUI::ProjectCreatorUI(Options options, std::filesystem::path settings_file,
                                 BuildTools tools, std::string serial_port, unsigned monitor_baud, std::string ui_format, bool qemu_trace, unsigned qemu_trace_port)
    : initial_(std::move(options)), settings_file_(std::move(settings_file)),
      tools_(discover_build_tools(initial_.source_root, tools)), preferred_port_(std::move(serial_port)),
      preferred_baud_(monitor_baud) {
    preferred_ui_format_ = ui_format == "protobuf" ? "protobuf" : "c";
    preferred_qemu_trace_ = qemu_trace;
    if (qemu_trace_port && qemu_trace_port <= 65535) preferred_qemu_trace_port_ = qemu_trace_port;
    build();
    refresh_ports();
    update_preview();
}

ProjectCreatorUI::~ProjectCreatorUI() {
    cancel_ = true;
    monitor_stop_ = true;
    if (worker_.joinable()) worker_.join();
    if (monitor_thread_.joinable()) monitor_thread_.join();
    clear_boot_logo_preview();
    close_folder_picker();
    if (input_group_) {
        auto input = lv_indev_get_next(nullptr);
        while (input) {
            if (lv_indev_get_group(input) == input_group_) lv_indev_set_group(input, nullptr);
            input = lv_indev_get_next(input);
        }
        if (lv_group_get_default() == input_group_) lv_group_set_default(nullptr);
        lv_group_delete(input_group_);
    }
}

void ProjectCreatorUI::build() {
    auto display = lv_display_get_default();
    lv_display_set_theme(display, lv_theme_default_init(display, lv_color_hex(accent),
        lv_color_hex(ink), false, &lv_font_montserrat_14));
    auto screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0xf1f5f9), 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_16, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_pad_column(screen, 0, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_ROW);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    input_group_ = lv_group_create();
    lv_group_set_default(input_group_);
    for (auto input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_KEYPAD || lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER)
            lv_indev_set_group(input, input_group_);

    auto main = box(screen, LV_FLEX_FLOW_COLUMN, 24);
    lv_obj_set_size(main, 0, LV_PCT(100));
    lv_obj_set_flex_grow(main, 1);
    lv_obj_set_style_pad_row(main, 16, 0);
    auto header = box(main, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    auto heading = box(header, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(heading, 0);
    lv_obj_set_flex_grow(heading, 1);
    lv_obj_set_style_pad_row(heading, 6, 0);
    text(heading, "ESP-OS Project Creator", &lv_font_montserrat_28);
    auto intro = text(heading, "Configure your firmware. Build, deploy and inspect your application.", &lv_font_montserrat_14);
    color(intro, muted);
    lv_obj_set_width(intro, LV_PCT(100));
    auto sdk = text(header, "ESP-IDF 6.1", &lv_font_montserrat_14);
    color(sdk, muted);
    auto tools_button = button(header, "Build tools", tools_clicked, this);
    controls_.push_back(tools_button);

    auto body = box(main, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(body, 16, 0);
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    auto form = card(body);
    lv_obj_set_size(form, LV_PCT(29), LV_PCT(100));
    lv_obj_set_style_min_width(form, 280, 0);
    lv_obj_set_style_max_width(form, 360, 0);
    lv_obj_set_style_pad_row(form, 8, 0);
    lv_obj_set_style_text_font(form, &lv_font_montserrat_14, 0);
    text(form, "Project setup", &lv_font_montserrat_20);
    const auto field = [&](const char* label, const std::string& value, const char* placeholder) {
        auto caption = text(form, label, &lv_font_montserrat_14);
        color(caption, muted);
        auto input = lv_textarea_create(form);
        lv_obj_set_size(input, LV_PCT(100), 42);
        lv_textarea_set_one_line(input, true);
        lv_obj_set_scrollbar_mode(input, LV_SCROLLBAR_MODE_OFF);
        lv_textarea_set_placeholder_text(input, placeholder);
        lv_textarea_set_text(input, value.c_str());
        lv_obj_set_style_pad_all(input, 10, 0);
        lv_obj_set_style_radius(input, 7, 0);
        lv_obj_set_style_border_color(input, lv_color_hex(0xd5dfeb), 0);
        lv_obj_add_event_cb(input, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(input, textarea_focus, LV_EVENT_FOCUSED, this);
        lv_group_add_obj(input_group_, input);
        controls_.push_back(input);
        return input;
    };
    name_ = field("Project name", initial_.project_name, "my_espos");
    lv_textarea_set_max_length(name_, 63);
    lv_textarea_set_accepted_chars(name_, "abcdefghijklmnopqrstuvwxyz0123456789_-");
    source_ = field("Source directory", initial_.source_root.u8string(), "Select the ESPOS firmware source");
    auto source_row = box(form, LV_FLEX_FLOW_ROW);
    lv_obj_set_parent(source_, source_row);
    lv_obj_set_width(source_, 0);
    lv_obj_set_flex_grow(source_, 1);
    auto source_button = button(source_row, "Browse", browse_source, this);
    controls_.push_back(source_button);
    output_ = field("Output directory", initial_.output_parent.u8string(), "Select a parent directory");
    auto output_row = box(form, LV_FLEX_FLOW_ROW);
    lv_obj_set_parent(output_, output_row);
    lv_obj_set_width(output_, 0);
    lv_obj_set_flex_grow(output_, 1);
    auto output_button = button(output_row, "Browse", browse_output, this);
    controls_.push_back(output_button);

    separator(form);
    auto feature_header = box(form,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(feature_header,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_START);
    auto feature_caption = text(feature_header,"Target and features",&lv_font_montserrat_16);
    lv_obj_set_width(feature_caption,0); lv_obj_set_flex_grow(feature_caption,1);
    services_open_ = button(feature_header,"Services",services_open_clicked,this);
    lv_obj_set_size(services_open_,88,28); lv_obj_set_style_pad_all(services_open_,4,0);
    controls_.push_back(services_open_); lv_group_add_obj(input_group_,services_open_);
    text(form, "Target processor", &lv_font_montserrat_14);
    board_ = lv_dropdown_create(form);
    std::string target_choices;
    uint32_t initial_target = 0;
    const auto& targets = supported_targets();
    for (size_t i = 0; i < targets.size(); ++i) {
        if (i) target_choices += '\n';
        target_choices += targets[i].label;
        if (targets[i].board == initial_.board) initial_target = static_cast<uint32_t>(i);
    }
    lv_dropdown_set_options(board_, target_choices.c_str());
    lv_dropdown_set_selected(board_, initial_target);
    text(form, "Firmware profile", &lv_font_montserrat_14);
    profile_ = lv_dropdown_create(form);
    lv_dropdown_set_options(profile_, "Minimal application\nFull services");
    lv_dropdown_set_selected(profile_, initial_.profile == Profile::Minimal ? 0 : 1);
    for (auto dropdown : {board_, profile_}) {
        lv_obj_set_width(dropdown, LV_PCT(100));
        lv_obj_add_event_cb(dropdown, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, dropdown);
        controls_.push_back(dropdown);
    }
    wifi_ = lv_checkbox_create(form);
    lv_checkbox_set_text(wifi_, "Wi-Fi and network setup");
    auto lvgl_row = box(form, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lvgl_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lvgl_ = lv_checkbox_create(lvgl_row);
    lv_checkbox_set_text(lvgl_, "LVGL display");
    lv_obj_set_width(lvgl_, 0);
    lv_obj_set_flex_grow(lvgl_, 1);
    lvgl_open_ = button(lvgl_row, "Setup", lvgl_open_clicked, this);
    lv_obj_set_height(lvgl_open_, 34);
    controls_.push_back(lvgl_open_);
    if (initial_.wifi) lv_obj_add_state(wifi_, LV_STATE_CHECKED);
    if (initial_.lvgl) lv_obj_add_state(lvgl_, LV_STATE_CHECKED);
    for (auto checkbox : {wifi_, lvgl_}) {
        lv_obj_add_event_cb(checkbox, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, checkbox);
        controls_.push_back(checkbox);
    }
    auto feature_actions = box(form, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(feature_actions, 6, 0);
    libraries_button_ = button(feature_actions, "Libraries", libraries_clicked, this);
    controls_.push_back(libraries_button_);
    boot_open_ = button(feature_actions, "Boot screen", boot_open_clicked, this);
    controls_.push_back(boot_open_);
    sntp_open_ = button(feature_actions, "Time sync", sntp_open_clicked, this);
    controls_.push_back(sntp_open_);
    for (auto* action : {libraries_button_, boot_open_, sntp_open_}) {
        lv_obj_set_width(action, 0);
        lv_obj_set_flex_grow(action, 1);
        lv_obj_set_style_pad_hor(action, 4, 0);
        lv_group_add_obj(input_group_, action);
    }
    hint_ = text(form, "", &lv_font_montserrat_14);
    color(hint_, muted);
    lv_obj_set_width(hint_, LV_PCT(100));
    lv_obj_set_style_text_line_space(hint_, 4, 0);

    auto review = card(body);
    lv_obj_set_size(review, 0, LV_PCT(100));
    lv_obj_set_flex_grow(review, 1);
    lv_obj_set_style_pad_all(review, 16, 0);
    lv_obj_set_style_pad_row(review, 12, 0);
    lv_obj_set_scrollable(review, false);
    auto workspace_header = box(review, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(workspace_header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    text(workspace_header, "Workspace", &lv_font_montserrat_20);
    auto workspace_help = text(workspace_header, "Settings, tools and live output", &lv_font_montserrat_14);
    color(workspace_help, muted);
    auto port_row = box(review, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(port_row, 8, 0);
    port_dropdown_ = lv_dropdown_create(port_row);
    lv_dropdown_set_options(port_dropdown_, "Select a serial port");
    lv_obj_set_size(port_dropdown_, 0, 42);
    lv_obj_set_flex_grow(port_dropdown_, 1);
    lv_obj_add_event_cb(port_dropdown_, port_changed, LV_EVENT_VALUE_CHANGED, this);
    controls_.push_back(port_dropdown_);
    port_refresh_button_ = button(port_row, LV_SYMBOL_REFRESH, ports_refresh_clicked, this);
    lv_obj_set_width(port_refresh_button_, 40);
    controls_.push_back(port_refresh_button_);
    build_button_ = button(port_row, "Build", build_clicked, this);
    upload_button_ = button(port_row, "Upload", upload_clicked, this);
    qemu_button_ = button(port_row, "Run in QEMU", qemu_clicked, this);
    cancel_button_ = button(port_row, "Cancel", cancel_clicked, this);
    for (auto action : {build_button_, upload_button_, cancel_button_, qemu_button_}) {
        lv_obj_set_style_pad_hor(action, 12, 0);
    }
    color(lv_obj_get_child(cancel_button_, 0), 0xa84444);
    qemu_hint_ = text(review, "", &lv_font_montserrat_14);
    lv_obj_set_width(qemu_hint_, LV_PCT(100));
    color(qemu_hint_, muted);
    lv_obj_set_style_text_font(qemu_hint_, &lv_font_montserrat_14, 0);
    tabs_ = lv_tabview_create(review);
    lv_obj_set_size(tabs_, LV_PCT(100), 0);
    lv_obj_set_flex_grow(tabs_, 1);
    lv_tabview_set_tab_bar_size(tabs_, 44);
    lv_obj_set_style_text_font(lv_tabview_get_tab_bar(tabs_), &lv_font_montserrat_14, 0);
    auto configuration = lv_tabview_add_tab(tabs_, "Overview");
    lv_obj_set_flex_flow(configuration, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(configuration, 16, 0);
    lv_obj_set_style_pad_row(configuration, 12, 0);
    text(configuration, "Project overview", &lv_font_montserrat_20);
    auto overview_help = text(configuration, "Review your setup, generate the project, then build and deploy from the toolbar.", &lv_font_montserrat_14);
    lv_obj_set_width(overview_help, LV_PCT(100));
    color(overview_help, muted);
    auto overview = box(configuration, LV_FLEX_FLOW_ROW);
    for (auto** value : {&overview_target_, &overview_features_}) {
        auto item = card(overview);
        lv_obj_set_width(item, 0); lv_obj_set_flex_grow(item, 1);
        lv_obj_set_style_pad_all(item, 14, 0);
        lv_obj_set_style_bg_color(item, lv_color_hex(0xf7f9fc), 0);
        lv_obj_set_scrollable(item, false);
        auto caption = text(item, value == &overview_target_ ? "TARGET" : "INCLUDED FEATURES", &lv_font_montserrat_14);
        color(caption, muted);
        *value = text(item, "", &lv_font_montserrat_16);
        lv_obj_set_width(*value, LV_PCT(100));
        lv_obj_set_style_text_line_space(*value, 5, 0);
    }
    text(configuration, "Project destination", &lv_font_montserrat_14);
    destination_ = text(configuration, "", &lv_font_montserrat_14);
    lv_obj_set_width(destination_, LV_PCT(100));
    color(destination_, muted);
    build_files_ = text(configuration, "", &lv_font_montserrat_14);
    lv_obj_set_width(build_files_, LV_PCT(100));
    color(build_files_, muted);
    separator(configuration);
    text(configuration, "Build workflow", &lv_font_montserrat_16);
    commands_ = text(configuration, "", &lv_font_montserrat_14);
    lv_obj_set_width(commands_, LV_PCT(100));
    lv_obj_set_style_text_line_space(commands_, 5, 0);
    color(commands_, muted);
    separator(configuration);
    text(configuration, "Generated configuration", &lv_font_montserrat_16);
    auto preview_box = box(configuration, LV_FLEX_FLOW_COLUMN, 14);
    lv_obj_set_style_bg_color(preview_box, lv_color_hex(0xf1f6fa), 0);
    lv_obj_set_style_bg_opa(preview_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(preview_box, 6, 0);
    lv_obj_set_height(preview_box, 260);
    lv_obj_set_scrollable(preview_box, true);
    lv_obj_set_scroll_dir(preview_box, LV_DIR_VER);
    preview_ = text(preview_box, "", &lv_font_montserrat_14);
    lv_obj_set_width(preview_, LV_PCT(100));
    lv_obj_set_style_text_line_space(preview_, 5, 0);
    auto output_tab = lv_tabview_add_tab(tabs_, "Build log");
    lv_obj_set_flex_flow(output_tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(output_tab, 4, 0);
    log_panel_ = box(output_tab, LV_FLEX_FLOW_COLUMN, 10);
    lv_obj_set_size(log_panel_, LV_PCT(100), 0);
    lv_obj_set_flex_grow(log_panel_, 1);
    lv_obj_set_style_bg_color(log_panel_, lv_color_hex(0x12283e), 0);
    lv_obj_set_style_bg_opa(log_panel_, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(log_panel_, true);
    lv_obj_set_scroll_dir(log_panel_, LV_DIR_VER);
    log_label_ = text(log_panel_, "Generate a project, then choose Build. Select a serial port before Upload.", &lv_font_montserrat_14);
    lv_obj_set_width(log_label_, LV_PCT(100));
    color(log_label_, 0xd8e6f1);

    auto monitor_tab = lv_tabview_add_tab(tabs_, "Monitor");
    lv_obj_set_flex_flow(monitor_tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(monitor_tab, 4, 0);
    lv_obj_set_style_pad_row(monitor_tab, 8, 0);
    lv_obj_set_scrollable(monitor_tab, false);
    auto baud_row = box(monitor_tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(baud_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    text(baud_row, "Baud rate", &lv_font_montserrat_14);
    monitor_baud_ = lv_dropdown_create(baud_row);
    lv_obj_set_width(monitor_baud_, 0);
    lv_obj_set_flex_grow(monitor_baud_, 1);
    std::string rate_options;
    uint32_t rate_index = 0;
    const auto& rates = serial_baud_rates();
    if (std::find(rates.begin(), rates.end(), preferred_baud_) == rates.end()) preferred_baud_ = 115200;
    for (size_t i = 0; i < rates.size(); ++i) {
        if (i) rate_options += '\n';
        rate_options += std::to_string(rates[i]);
        if (rates[i] == preferred_baud_) rate_index = static_cast<uint32_t>(i);
    }
    lv_dropdown_set_options(monitor_baud_, rate_options.c_str());
    lv_dropdown_set_selected(monitor_baud_, rate_index);
    lv_obj_add_event_cb(monitor_baud_, monitor_baud_changed, LV_EVENT_VALUE_CHANGED, this);
    auto monitor_actions = box(monitor_tab, LV_FLEX_FLOW_ROW);
    monitor_connect_ = button(monitor_actions, "Connect", monitor_connect_clicked, this);
    monitor_disconnect_ = button(monitor_actions, "Disconnect", monitor_disconnect_clicked, this);
    monitor_clear_ = button(monitor_actions, "Clear", monitor_clear_clicked, this);
    for (auto action : {monitor_connect_, monitor_disconnect_, monitor_clear_}) {
        lv_obj_set_width(action, 0);
        lv_obj_set_flex_grow(action, 1);
        lv_obj_set_style_pad_left(action, 4, 0);
        lv_obj_set_style_pad_right(action, 4, 0);
    }
    monitor_status_ = text(monitor_tab, "Disconnected. Select a serial port, then Connect.", &lv_font_montserrat_14);
    lv_obj_set_width(monitor_status_, LV_PCT(100));
    color(monitor_status_, muted);
    monitor_autoscroll_ = lv_checkbox_create(monitor_tab);
    lv_checkbox_set_text(monitor_autoscroll_, "Auto-scroll");
    lv_obj_set_style_text_font(monitor_autoscroll_, &lv_font_montserrat_14, 0);
    lv_obj_add_state(monitor_autoscroll_, LV_STATE_CHECKED);
    monitor_panel_ = box(monitor_tab, LV_FLEX_FLOW_COLUMN, 10);
    lv_obj_set_size(monitor_panel_, LV_PCT(100), 0);
    lv_obj_set_flex_grow(monitor_panel_, 1);
    lv_obj_set_style_bg_color(monitor_panel_, lv_color_hex(0x12283e), 0);
    lv_obj_set_style_bg_opa(monitor_panel_, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(monitor_panel_, true);
    lv_obj_set_scroll_dir(monitor_panel_, LV_DIR_VER);
    monitor_label_ = text(monitor_panel_, "ESP-OS serial output will appear here.", &lv_font_montserrat_14);
    lv_obj_set_width(monitor_label_, LV_PCT(100));
    color(monitor_label_, 0xd8e6f1);

    auto designer_tab = lv_tabview_add_tab(tabs_, "Designer");
    lv_obj_set_flex_flow(designer_tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(designer_tab, 8, 0);
    lv_obj_set_style_pad_row(designer_tab, 8, 0);
    text(designer_tab, "UI Designer", &lv_font_montserrat_20);
    auto designer_help = text(designer_tab,
        "Create your screens, then choose File > Send UI to ESP-OS in the designer.", &lv_font_montserrat_14);
    lv_obj_set_width(designer_help, LV_PCT(100));
    text(designer_tab, "Include the UI as", &lv_font_montserrat_14);
    designer_format_ = lv_dropdown_create(designer_tab);
    lv_dropdown_set_options(designer_format_, "Compiled C\nProtobuf with runtime libraries");
    lv_obj_set_width(designer_format_, LV_PCT(65));
    lv_dropdown_set_selected(designer_format_, preferred_ui_format_ == "protobuf" ? 1 : 0);
    lv_obj_add_event_cb(designer_format_, designer_format_changed, LV_EVENT_VALUE_CHANGED, this);
    controls_.push_back(designer_format_);
    auto designer_actions = box(designer_tab, LV_FLEX_FLOW_ROW_WRAP);
    designer_button_ = button(designer_actions, "Open UI Designer", designer_clicked, this);
    designer_apply_ = button(designer_actions, "Apply UI and regenerate", designer_apply_clicked, this);
    designer_status_ = text(designer_tab, "Generate a project, then open its UI Designer.", &lv_font_montserrat_14);
    lv_obj_set_width(designer_status_, LV_PCT(100));
    color(designer_status_, muted);

    auto libraries_tab = lv_tabview_add_tab(tabs_, "Libraries");
    lv_obj_set_flex_flow(libraries_tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(libraries_tab, 8, 0);
    lv_obj_set_style_pad_row(libraries_tab, 8, 0);
    text(libraries_tab, "ESP-OS libraries", &lv_font_montserrat_20);
    const auto library = [&](lv_obj_t* parent, const char* caption, bool selected) {
        auto checkbox = lv_checkbox_create(parent);
        lv_checkbox_set_text(checkbox, caption);
        lv_obj_set_width(checkbox, LV_PCT(48));
        lv_obj_set_style_text_font(checkbox, &lv_font_montserrat_14, 0);
        if (selected) lv_obj_add_state(checkbox, LV_STATE_CHECKED);
        lv_obj_add_event_cb(checkbox, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, checkbox);
        controls_.push_back(checkbox);
        return checkbox;
    };
    auto application_libraries = box(libraries_tab, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(application_libraries, 14, 0);
    task_scheduler_ = library(application_libraries, "Task Scheduler", initial_.task_scheduler);
    grasp_ = library(application_libraries, "Grasp", initial_.grasp);
    vault_ = library(application_libraries, "Vault", initial_.vault);
    amqp_ = library(application_libraries, "AMQP", initial_.amqp);
    coap_ = library(application_libraries, "CoAP", initial_.coap);
    dds_ = library(application_libraries, "DDS-XRCE", initial_.dds);
    lwm2m_ = library(application_libraries, "LwM2M", initial_.lwm2m);
    websocket_ = library(application_libraries, "WebSocket", initial_.websocket);
    esphome_api_ = library(application_libraries, "ESPHome API (Home Assistant)", initial_.esphome_api);
    ddns_ = library(application_libraries, "DDNS", initial_.ddns);
    upnp_ = library(application_libraries, "UPnP", initial_.upnp);
    fat_filesystem_ = library(application_libraries, "FAT filesystem", initial_.fat_filesystem);
    sntp_ = library(application_libraries, "SNTP (system time)", initial_.sntp);
    mqtt_ = library(application_libraries, "MQTT", initial_.mqtt || initial_.core_mqtt);
    mqtt_agent_ = library(application_libraries, "MQTTAgent", initial_.mqtt_agent || initial_.core_mqtt_agent);
    for (std::size_t i = 0; i < detail::service_libraries.size(); ++i)
        service_libraries_[i] = library(application_libraries, detail::service_libraries[i].label, initial_.*detail::service_libraries[i].member);
    auto libraries_help = text(libraries_tab,
        "Required dependencies are included automatically. Device services include Grasp; OTA adds time sync. "
        "Persistent outbox includes MQTTAgent and FAT APIs; configure the connection and storage separately before automatic draining. "
        "Set device startup in Services, network connections in Network, and time sync in Time. "
        "The full profile includes Task Scheduler. The cron service starts at boot.",
        &lv_font_montserrat_14);
    lv_obj_set_width(libraries_help, LV_PCT(100));
    color(libraries_help, muted);

    auto trace_tab = lv_tabview_add_tab(tabs_, "Trace");
    lv_obj_set_flex_flow(trace_tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(trace_tab, 8, 0);
    lv_obj_set_style_pad_row(trace_tab, 8, 0);
    text(trace_tab, "Application tracing", &lv_font_montserrat_20);
    trace_enabled_ = lv_checkbox_create(trace_tab);
    lv_checkbox_set_text(trace_enabled_, "Include application trace recorder");
    trace_stream_ = lv_checkbox_create(trace_tab);
    lv_checkbox_set_text(trace_stream_, "Stream over console at startup");
    trace_qemu_ = lv_checkbox_create(trace_tab);
    lv_checkbox_set_text(trace_qemu_, "Open live trace with QEMU");
    if (preferred_qemu_trace_) lv_obj_add_state(trace_qemu_, LV_STATE_CHECKED);
    if (initial_.trace_enabled) lv_obj_add_state(trace_enabled_, LV_STATE_CHECKED);
    if (initial_.trace_stream) lv_obj_add_state(trace_stream_, LV_STATE_CHECKED);
    for (auto checkbox : {trace_enabled_, trace_stream_, trace_qemu_}) {
        lv_obj_add_event_cb(checkbox, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, checkbox);
        controls_.push_back(checkbox);
    }
    auto trace_details = box(trace_tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(trace_details, LV_PCT(100));
    auto trace_buffer_column = box(trace_details, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(trace_buffer_column, 0);
    lv_obj_set_flex_grow(trace_buffer_column, 1);
    text(trace_buffer_column, "Recorder buffer (internal RAM)", &lv_font_montserrat_14);
    trace_buffer_ = lv_dropdown_create(trace_buffer_column);
    trace_buffer_choices_ = {128, 256, 512, 1024, 2048, 4096};
    if (std::find(trace_buffer_choices_.begin(), trace_buffer_choices_.end(), initial_.trace_buffer_events) == trace_buffer_choices_.end())
        trace_buffer_choices_.push_back(initial_.trace_buffer_events);
    std::string trace_sizes;
    unsigned initial_trace_size = 0;
    for (size_t i = 0; i < trace_buffer_choices_.size(); ++i) {
        if (i) trace_sizes += '\n';
        trace_sizes += std::to_string(trace_buffer_choices_[i]) + " events (" +
                       std::to_string(trace_buffer_choices_[i] / 16) + " KiB + metadata)";
        if (trace_buffer_choices_[i] == initial_.trace_buffer_events) initial_trace_size = static_cast<unsigned>(i);
    }
    lv_dropdown_set_options(trace_buffer_, trace_sizes.c_str());
    lv_dropdown_set_selected(trace_buffer_, initial_trace_size);
    lv_obj_set_width(trace_buffer_, LV_PCT(100));
    lv_obj_add_event_cb(trace_buffer_, changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, trace_buffer_);
    controls_.push_back(trace_buffer_);
    auto trace_port_column = box(trace_details, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(trace_port_column, 135);
    text(trace_port_column, "QEMU trace port", &lv_font_montserrat_14);
    trace_port_ = lv_textarea_create(trace_port_column);
    lv_textarea_set_one_line(trace_port_, true);
    lv_obj_set_scrollbar_mode(trace_port_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(trace_port_, 8, 0);
    lv_textarea_set_accepted_chars(trace_port_, "0123456789");
    lv_textarea_set_max_length(trace_port_, 5);
    lv_textarea_set_text(trace_port_, std::to_string(preferred_qemu_trace_port_).c_str());
    lv_obj_set_size(trace_port_, LV_PCT(100), 42);
    lv_obj_add_event_cb(trace_port_, changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, trace_port_);
    controls_.push_back(trace_port_);
    trace_open_ = button(trace_tab, "Open ESPOS Trace", trace_open_clicked, this);
    trace_status_ = text(trace_tab,
        "Regenerate after changing capture settings. QEMU streams live when the recorder is enabled. Hardware capture uses the selected console baud rate.",
        &lv_font_montserrat_14);
    lv_obj_set_width(trace_status_, LV_PCT(100));
    color(trace_status_, muted);

    build_fat_storage();
    build_boot_screen();
    build_sntp();
    build_lvgl();
    build_network_services();
    build_services();

    // Keep page indices stable for workflow navigation; let the bar scroll on
    // smaller windows instead of compressing labels into each other.
    auto tab_bar = lv_tabview_get_tab_bar(tabs_);
    lv_obj_set_scrollable(tab_bar, true);
    lv_obj_set_scroll_dir(tab_bar, LV_DIR_HOR);
    lv_obj_set_style_bg_color(tab_bar, lv_color_hex(0xf7f9fc), 0);
    lv_obj_set_style_bg_opa(tab_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(tab_bar, 0, 0);
    lv_obj_set_style_pad_column(tab_bar, 2, 0);
    lv_obj_set_style_radius(tab_bar, 6, 0);
    lv_obj_set_style_border_width(tabs_, 0, 0);
    auto pages = lv_tabview_get_content(tabs_);
    lv_obj_set_style_bg_color(pages, lv_color_hex(0xffffff), 0);
    for (std::uint32_t i = 0; i < lv_tabview_get_tab_count(tabs_); ++i) {
        auto tab_button = lv_obj_get_child(tab_bar, i);
        lv_obj_set_width(tab_button, 0);
        lv_obj_set_style_min_width(tab_button, 72, 0);
        lv_obj_set_style_radius(tab_button, 4, 0);
        lv_obj_set_style_pad_hor(tab_button, 4, 0);
        lv_obj_set_style_shadow_width(tab_button, 0, 0);
        lv_obj_set_style_bg_opa(tab_button, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(tab_button, lv_color_hex(0xe9f3f4), LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(tab_button, LV_OPA_COVER, LV_STATE_CHECKED);
        lv_obj_set_style_border_width(tab_button, 0, 0);
        lv_obj_set_style_border_width(tab_button, 3, LV_STATE_CHECKED);
        lv_obj_set_style_border_side(tab_button, LV_BORDER_SIDE_BOTTOM, LV_STATE_CHECKED);
        lv_obj_set_style_border_color(tab_button, lv_color_hex(accent), LV_STATE_CHECKED);
        lv_obj_set_style_text_color(tab_button, lv_color_hex(muted), 0);
        lv_obj_set_style_text_color(tab_button, lv_color_hex(accent), LV_STATE_CHECKED);
        auto page = lv_obj_get_child(pages, i);
        lv_obj_set_style_bg_color(page, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
        lv_obj_set_style_text_font(page, &lv_font_montserrat_14, 0);
        lv_obj_set_style_pad_all(page, 16, 0);
        lv_obj_set_style_pad_row(page, i == 7 ? 8 : 12, 0);
        lv_obj_set_style_border_width(page, 0, 0);
        lv_obj_set_style_width(page, 3, LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_color(page, lv_color_hex(0xcbd5e1), LV_PART_SCROLLBAR);
    }

    auto footer = card(main);
    lv_obj_remove_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(footer, 14, 0);
    lv_obj_set_style_pad_row(footer, 10, 0);
    auto status_row = box(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    auto status_column = box(status_row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(status_column, 0);
    lv_obj_set_flex_grow(status_column, 1);
    lv_obj_set_style_pad_row(status_column, 5, 0);
    status_ = text(status_column, "Ready to generate", &lv_font_montserrat_16);
    lv_obj_set_width(status_, LV_PCT(100));
    detail_ = text(status_column, "A new folder will contain the selected firmware source.", &lv_font_montserrat_14);
    lv_obj_set_width(detail_, LV_PCT(100));
    color(detail_, muted);
    generate_ = button(status_row, "Generate project", generate_clicked, this);
    primary(generate_);
    lv_obj_set_width(generate_, 190);
    lv_group_add_obj(input_group_, generate_);
    generate_label_ = lv_obj_get_child(generate_, 0);
    bar_ = lv_bar_create(footer);
    lv_obj_set_size(bar_, LV_PCT(100), 4);
    lv_obj_set_style_bg_color(bar_, lv_color_hex(0xe2ebf2), 0);
    lv_obj_set_style_bg_color(bar_, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_group_focus_obj(name_);
}

void ProjectCreatorUI::build_fat_storage() {
    auto tab = lv_tabview_add_tab(tabs_, "Storage");
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(tab, 8, 0);
    lv_obj_set_style_pad_row(tab, 10, 0);
    text(tab, "FAT filesystem storage", &lv_font_montserrat_20);
    fat_enabled_ = lv_checkbox_create(tab);
    lv_checkbox_set_text(fat_enabled_, "Enable FAT filesystem");
    if (initial_.fat_filesystem) lv_obj_add_state(fat_enabled_, LV_STATE_CHECKED);
    lv_obj_add_event_cb(fat_enabled_, fat_enabled_changed, LV_EVENT_VALUE_CHANGED, this);
    lv_group_add_obj(input_group_, fat_enabled_);
    controls_.push_back(fat_enabled_);
    const auto dropdown = [&](lv_obj_t* parent, const char* caption, const char* choices, unsigned selected) {
        text(parent, caption, &lv_font_montserrat_14);
        auto widget = lv_dropdown_create(parent);
        lv_dropdown_set_options(widget, choices);
        lv_dropdown_set_selected(widget, selected);
        lv_obj_set_width(widget, LV_PCT(100));
        lv_obj_add_event_cb(widget, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, widget);
        controls_.push_back(widget);
        return widget;
    };
    const auto field = [&](lv_obj_t* parent, const char* caption, const std::string& initial,
                           unsigned length, const char* accepted = nullptr) {
        auto column = box(parent, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_width(column, LV_PCT(47));
        auto label = text(column, caption, &lv_font_montserrat_14);
        lv_obj_set_width(label, LV_PCT(100));
        auto widget = lv_textarea_create(column);
        lv_textarea_set_one_line(widget, true);
        lv_obj_set_scrollbar_mode(widget, LV_SCROLLBAR_MODE_OFF);
        lv_textarea_set_max_length(widget, length);
        if (accepted) lv_textarea_set_accepted_chars(widget, accepted);
        lv_textarea_set_text(widget, initial.c_str());
        lv_obj_set_size(widget, LV_PCT(100), 42);
        lv_obj_set_style_pad_all(widget, 10, 0);
        lv_obj_set_style_radius(widget, 7, 0);
        lv_obj_add_event_cb(widget, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(widget, textarea_focus, LV_EVENT_FOCUSED, this);
        lv_group_add_obj(input_group_, widget);
        controls_.push_back(widget);
        return widget;
    };
    const auto selected = initial_.fat_backend == FatStorage::InternalFlash ? 1U :
        initial_.fat_backend == FatStorage::Sdmmc ? 2U : initial_.fat_backend == FatStorage::Sdspi ? 3U : 0U;
    fat_backend_ = dropdown(tab, "Storage type", "Library only\nInternal flash\nSDMMC\nSDSPI", selected);
    fat_common_ = box(tab, LV_FLEX_FLOW_ROW_WRAP);
    fat_mount_path_ = field(fat_common_, "Mount path", initial_.fat_mount_path, 128);
    fat_flash_ = box(tab, LV_FLEX_FLOW_ROW_WRAP);
    fat_partition_label_ = field(fat_flash_, "Partition label", initial_.fat_partition_label, 64,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
    fat_partition_size_ = field(fat_flash_, "Partition size (KiB)", std::to_string(initial_.fat_partition_size_kib), 10, "0123456789");
    fat_content_ = field(fat_flash_, "Host content directory (optional)", initial_.fat_content_directory.u8string(), 4096);
    auto content_column = lv_obj_get_parent(fat_content_);
    lv_obj_set_width(content_column, LV_PCT(100));
    auto content_row = box(content_column, LV_FLEX_FLOW_ROW);
    lv_obj_set_parent(fat_content_, content_row);
    lv_obj_set_width(fat_content_, 0);
    lv_obj_set_flex_grow(fat_content_, 1);
    lv_textarea_set_placeholder_text(fat_content_, "Empty: keep device files on upload");
    fat_content_browse_ = button(content_row, "Browse", browse_fat_content, this);
    lv_group_add_obj(input_group_, fat_content_browse_);
    controls_.push_back(fat_content_browse_);
    auto content_help = text(fat_flash_,
        "With a directory selected, every build creates a FAT image and every upload replaces this partition's contents. "
        "Clear the directory to upload firmware without replacing device files.", &lv_font_montserrat_14);
    lv_obj_set_width(content_help, LV_PCT(100));
    color(content_help, muted);
    fat_sdmmc_ = box(tab, LV_FLEX_FLOW_COLUMN);
    auto sd_options = box(fat_sdmmc_, LV_FLEX_FLOW_ROW);
    auto width_column = box(sd_options, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(width_column, LV_PCT(47));
    fat_sdmmc_width_ = dropdown(width_column, "Bus width", "1 bit\n4 bit", initial_.fat_sdmmc_width == 4 ? 1 : 0);
    auto slot_column = box(sd_options, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(slot_column, LV_PCT(47));
    fat_sdmmc_slot_ = dropdown(slot_column, "SDMMC slot", "Native default\nSlot 0\nSlot 1",
        initial_.fat_sdmmc_slot >= 0 && initial_.fat_sdmmc_slot <= 1 ? static_cast<unsigned>(initial_.fat_sdmmc_slot + 1) : 0);
    auto sd_pins = box(fat_sdmmc_, LV_FLEX_FLOW_ROW_WRAP);
    fat_sdmmc_clk_ = field(sd_pins, "CLK GPIO", std::to_string(initial_.fat_sdmmc_clk), 4, "-0123456789");
    fat_sdmmc_cmd_ = field(sd_pins, "CMD GPIO", std::to_string(initial_.fat_sdmmc_cmd), 4, "-0123456789");
    fat_sdmmc_d0_ = field(sd_pins, "DAT0 GPIO", std::to_string(initial_.fat_sdmmc_d0), 4, "-0123456789");
    fat_sdmmc_extra_ = box(fat_sdmmc_, LV_FLEX_FLOW_ROW_WRAP);
    fat_sdmmc_d1_ = field(fat_sdmmc_extra_, "DAT1 GPIO", std::to_string(initial_.fat_sdmmc_d1), 4, "-0123456789");
    fat_sdmmc_d2_ = field(fat_sdmmc_extra_, "DAT2 GPIO", std::to_string(initial_.fat_sdmmc_d2), 4, "-0123456789");
    fat_sdmmc_d3_ = field(fat_sdmmc_extra_, "DAT3 GPIO", std::to_string(initial_.fat_sdmmc_d3), 4, "-0123456789");
    fat_sdspi_ = box(tab, LV_FLEX_FLOW_COLUMN);
    fat_sdspi_host_ = dropdown(fat_sdspi_, "SPI controller", "SPI2\nSPI3", initial_.fat_sdspi_host == 3 ? 1 : 0);
    auto spi_pins = box(fat_sdspi_, LV_FLEX_FLOW_ROW_WRAP);
    fat_sdspi_clk_ = field(spi_pins, "SCLK GPIO", std::to_string(initial_.fat_sdspi_clk), 4, "-0123456789");
    fat_sdspi_mosi_ = field(spi_pins, "MOSI GPIO", std::to_string(initial_.fat_sdspi_mosi), 4, "-0123456789");
    fat_sdspi_miso_ = field(spi_pins, "MISO GPIO", std::to_string(initial_.fat_sdspi_miso), 4, "-0123456789");
    fat_sdspi_cs_ = field(spi_pins, "CS GPIO", std::to_string(initial_.fat_sdspi_cs), 4, "-0123456789");
    fat_status_ = text(tab, "", &lv_font_montserrat_14);
    lv_obj_set_width(fat_status_, LV_PCT(100));
    auto help = text(tab,
        "Use GPIO numbers from your board's wiring. Internal-flash size is checked against the project layout. "
        "Configured storage is mounted before application startup with formatting disabled. "
        "Mount failures are logged; the application can inspect the volume and retry.", &lv_font_montserrat_14);
    lv_obj_set_width(help, LV_PCT(100));
    color(help, muted);
    fat_load_ = button(tab, "Load project FAT settings", fat_load_clicked, this);
    lv_obj_set_width(fat_load_, LV_PCT(100));
    controls_.push_back(fat_load_);
}

void ProjectCreatorUI::update_fat_storage() {
    const bool enabled = lv_obj_has_state(fat_filesystem_, LV_STATE_CHECKED);
    if (enabled) lv_obj_add_state(fat_enabled_, LV_STATE_CHECKED);
    else lv_obj_remove_state(fat_enabled_, LV_STATE_CHECKED);
    const auto backend = lv_dropdown_get_selected(fat_backend_);
    const auto visible = [](lv_obj_t* object, bool show) {
        lv_obj_set_hidden(object, !show);
    };
    visible(fat_common_, backend != 0);
    visible(fat_flash_, backend == 1);
    visible(fat_sdmmc_, backend == 2);
    visible(fat_sdmmc_extra_, lv_dropdown_get_selected(fat_sdmmc_width_) == 1);
    visible(fat_sdspi_, backend == 3);
    for (auto object : {fat_backend_, fat_mount_path_, fat_partition_label_, fat_partition_size_,
        fat_content_, fat_content_browse_,
        fat_sdmmc_width_, fat_sdmmc_slot_, fat_sdmmc_clk_, fat_sdmmc_cmd_, fat_sdmmc_d0_,
        fat_sdmmc_d1_, fat_sdmmc_d2_, fat_sdmmc_d3_, fat_sdspi_host_, fat_sdspi_clk_,
        fat_sdspi_mosi_, fat_sdspi_miso_, fat_sdspi_cs_}) {
        if (enabled && !busy_) lv_obj_remove_state(object, LV_STATE_DISABLED);
        else lv_obj_add_state(object, LV_STATE_DISABLED);
    }
    const auto problem = validate_fat_configuration(options());
    const char* summary = !enabled ? "FAT filesystem is disabled." : backend == 0 ?
        "Library only: no storage configuration or partition is generated." : backend == 1 ?
        "Creates the configured FAT partition and mounts it at startup before the application runs." :
        "Generates the SD-card pin configuration and mounts the card at startup before the application runs.";
    lv_label_set_text(fat_status_, problem.empty() ? summary : problem.c_str());
    color(fat_status_, problem.empty() ? muted : 0xae482c);
    if (!busy_ && destination_exists(options())) lv_obj_remove_state(fat_load_, LV_STATE_DISABLED);
    else lv_obj_add_state(fat_load_, LV_STATE_DISABLED);
}

void ProjectCreatorUI::set_fat_values(const Options& value) {
    struct Updating {
        bool& flag;
        bool original;
        explicit Updating(bool& field) : flag(field), original(field) { flag = true; }
        ~Updating() { flag = original; }
    };
    {
        Updating guard(updating_fat_);
        if (value.fat_filesystem) lv_obj_add_state(fat_filesystem_, LV_STATE_CHECKED);
        else lv_obj_remove_state(fat_filesystem_, LV_STATE_CHECKED);
        lv_dropdown_set_selected(fat_backend_, value.fat_backend == FatStorage::InternalFlash ? 1 :
            value.fat_backend == FatStorage::Sdmmc ? 2 : value.fat_backend == FatStorage::Sdspi ? 3 : 0);
        lv_textarea_set_text(fat_mount_path_, value.fat_mount_path.c_str());
        lv_textarea_set_text(fat_partition_label_, value.fat_partition_label.c_str());
        lv_textarea_set_text(fat_partition_size_, std::to_string(value.fat_partition_size_kib).c_str());
        lv_textarea_set_text(fat_content_, value.fat_content_directory.u8string().c_str());
        lv_dropdown_set_selected(fat_sdmmc_width_, value.fat_sdmmc_width == 4 ? 1 : 0);
        lv_dropdown_set_selected(fat_sdmmc_slot_, value.fat_sdmmc_slot >= 0 && value.fat_sdmmc_slot <= 1 ?
            static_cast<unsigned>(value.fat_sdmmc_slot + 1) : 0);
        for (const auto& entry : {std::pair{fat_sdmmc_clk_, value.fat_sdmmc_clk},
            {fat_sdmmc_cmd_, value.fat_sdmmc_cmd}, {fat_sdmmc_d0_, value.fat_sdmmc_d0},
            {fat_sdmmc_d1_, value.fat_sdmmc_d1}, {fat_sdmmc_d2_, value.fat_sdmmc_d2},
            {fat_sdmmc_d3_, value.fat_sdmmc_d3}, {fat_sdspi_clk_, value.fat_sdspi_clk},
            {fat_sdspi_mosi_, value.fat_sdspi_mosi}, {fat_sdspi_miso_, value.fat_sdspi_miso},
            {fat_sdspi_cs_, value.fat_sdspi_cs}})
            lv_textarea_set_text(entry.first, std::to_string(entry.second).c_str());
        lv_dropdown_set_selected(fat_sdspi_host_, value.fat_sdspi_host == 3 ? 1 : 0);
    }
    finished_ = succeeded_ = false;
    update_preview();
}

void ProjectCreatorUI::verify_fat_storage_interactions() {
    const auto original = options();
    Options probe = original;
    probe.fat_filesystem = false;
    set_fat_values(probe);
    if (!lv_obj_has_state(fat_backend_, LV_STATE_DISABLED))
        throw std::runtime_error("Disabled FAT library left its storage selector enabled");
    probe.fat_filesystem = true;
    probe.fat_backend = FatStorage::InternalFlash;
    probe.fat_mount_path = "/fat-test";
    probe.fat_partition_label = "test_storage";
    probe.fat_partition_size_kib = 256;
    probe.fat_content_directory = original.output_parent;
    set_fat_values(probe);
    if (options().fat_backend != FatStorage::InternalFlash || options().fat_mount_path != "/fat-test" ||
        options().fat_partition_size_kib != 256 || options().fat_content_directory != original.output_parent ||
        lv_obj_is_hidden(fat_flash_) || !lv_obj_is_hidden(fat_sdmmc_))
        throw std::runtime_error("Internal flash FAT controls did not update configuration");
    lv_obj_send_event(fat_content_browse_, LV_EVENT_CLICKED, nullptr);
    if (picker_target_ != fat_content_ || lv_group_get_default() != picker_group_)
        throw std::runtime_error("FAT host directory browser did not acquire its field and focus");
    close_folder_picker();
    lv_textarea_set_text(fat_mount_path_, "relative");
    if (validate_fat_configuration(options()).empty())
        throw std::runtime_error("Relative FAT mount path was accepted by the UI");
    probe.fat_backend = FatStorage::Sdmmc;
    probe.fat_sdmmc_width = 4;
    probe.fat_sdmmc_slot = 1;
    probe.fat_sdmmc_clk = 4; probe.fat_sdmmc_cmd = 5; probe.fat_sdmmc_d0 = 6;
    probe.fat_sdmmc_d1 = 7; probe.fat_sdmmc_d2 = 15; probe.fat_sdmmc_d3 = 16;
    set_fat_values(probe);
    if (options().fat_sdmmc_width != 4 || options().fat_sdmmc_d3 != 16 ||
        lv_obj_is_hidden(fat_sdmmc_) || lv_obj_is_hidden(fat_sdmmc_extra_) || !lv_obj_is_hidden(fat_flash_))
        throw std::runtime_error("Four-bit SDMMC controls did not update configuration");
    lv_dropdown_set_selected(fat_sdmmc_width_, 0);
    update_preview();
    if (!lv_obj_is_hidden(fat_sdmmc_extra_) || options().fat_sdmmc_d3 != 16)
        throw std::runtime_error("One-bit SDMMC did not preserve hidden four-bit pin settings");
    probe.fat_backend = FatStorage::Sdspi;
    probe.fat_sdspi_host = 3;
    probe.fat_sdspi_clk = 12; probe.fat_sdspi_mosi = 11; probe.fat_sdspi_miso = 13; probe.fat_sdspi_cs = 10;
    set_fat_values(probe);
    if (options().fat_sdspi_host != 3 || options().fat_sdspi_miso != 13 ||
        lv_obj_is_hidden(fat_sdspi_) || !lv_obj_is_hidden(fat_sdmmc_))
        throw std::runtime_error("SDSPI controls did not update configuration");
    set_fat_values(original);
    const auto restored = options();
    if (restored.fat_backend != original.fat_backend || restored.fat_mount_path != original.fat_mount_path ||
        restored.fat_partition_size_kib != original.fat_partition_size_kib ||
        restored.fat_content_directory != original.fat_content_directory ||
        restored.fat_sdmmc_d3 != original.fat_sdmmc_d3 || restored.fat_sdspi_cs != original.fat_sdspi_cs)
        throw std::runtime_error("FAT interaction checks did not restore the original settings");
    Options saved_project = original;
    if (load_fat_configuration(original.output_parent / original.project_name, saved_project)) {
        lv_obj_send_event(fat_load_, LV_EVENT_CLICKED, nullptr);
        const auto loaded = options();
        if (loaded.fat_backend != saved_project.fat_backend || loaded.fat_mount_path != saved_project.fat_mount_path ||
            loaded.fat_content_directory != saved_project.fat_content_directory ||
            loaded.fat_sdmmc_d3 != saved_project.fat_sdmmc_d3 || loaded.fat_sdspi_cs != saved_project.fat_sdspi_cs)
            throw std::runtime_error("Load project FAT settings did not restore its metadata");
        set_fat_values(original);
    }
}

Options ProjectCreatorUI::options() const {
    Options value;
    value.project_name = lv_textarea_get_text(name_);
    value.source_root = std::filesystem::u8path(lv_textarea_get_text(source_));
    value.output_parent = std::filesystem::u8path(lv_textarea_get_text(output_));
    const auto& targets = supported_targets();
    const auto selected_target = lv_dropdown_get_selected(board_);
    value.board = selected_target < targets.size() ? targets[selected_target].board : Board::GenericS3;
    value.profile = lv_dropdown_get_selected(profile_) == 0 ? Profile::Minimal : Profile::Full;
    value.wifi = lv_obj_has_state(wifi_, LV_STATE_CHECKED);
    value.lvgl = lv_obj_has_state(lvgl_, LV_STATE_CHECKED);
    read_lvgl_values(value);
    value.sntp = lv_obj_has_state(sntp_, LV_STATE_CHECKED);
    value.sntp_sync_on_startup = lv_obj_has_state(sntp_startup_, LV_STATE_CHECKED);
    value.sntp_daily_sync = lv_obj_has_state(sntp_daily_, LV_STATE_CHECKED);
    value.sntp_server = lv_textarea_get_text(sntp_server_);
    const auto sntp_timeout = integer_field(sntp_timeout_, 0);
    value.sntp_timeout_ms = sntp_timeout < 0 ? 0 : static_cast<unsigned>(sntp_timeout);
    value.boot_title = lv_textarea_get_text(boot_title_);
    value.boot_logo = std::filesystem::u8path(lv_textarea_get_text(boot_logo_));
    value.boot_background_color = lv_textarea_get_text(boot_colors_[0]);
    value.boot_title_color = lv_textarea_get_text(boot_colors_[1]);
    value.boot_text_color = lv_textarea_get_text(boot_colors_[2]);
    value.boot_muted_color = lv_textarea_get_text(boot_colors_[3]);
    value.boot_bar_background_color = lv_textarea_get_text(boot_colors_[4]);
    value.boot_bar_color = lv_textarea_get_text(boot_colors_[5]);
    value.boot_error_color = lv_textarea_get_text(boot_colors_[6]);
    value.task_scheduler = value.profile == Profile::Full || value.sntp || lv_obj_has_state(task_scheduler_, LV_STATE_CHECKED);
    value.vault = lv_obj_has_state(vault_, LV_STATE_CHECKED);
    value.amqp = lv_obj_has_state(amqp_, LV_STATE_CHECKED);
    value.coap = lv_obj_has_state(coap_, LV_STATE_CHECKED);
    value.dds = lv_obj_has_state(dds_, LV_STATE_CHECKED);
    value.lwm2m = lv_obj_has_state(lwm2m_, LV_STATE_CHECKED);
    value.websocket = lv_obj_has_state(websocket_, LV_STATE_CHECKED);
    value.esphome_api = lv_obj_has_state(esphome_api_, LV_STATE_CHECKED);
    value.ddns = lv_obj_has_state(ddns_, LV_STATE_CHECKED);
    value.upnp = lv_obj_has_state(upnp_, LV_STATE_CHECKED);
    read_network_values(value);
    read_mqtt_values(value);
    value.mqtt_agent = lv_obj_has_state(mqtt_agent_, LV_STATE_CHECKED);
    value.mqtt = value.mqtt_agent || lv_obj_has_state(mqtt_, LV_STATE_CHECKED);
    value.task_scheduler = value.task_scheduler || value.mqtt_agent;
    value.fat_filesystem = lv_obj_has_state(fat_filesystem_, LV_STATE_CHECKED);
    const auto backend = lv_dropdown_get_selected(fat_backend_);
    value.fat_backend = backend == 1 ? FatStorage::InternalFlash : backend == 2 ? FatStorage::Sdmmc :
                        backend == 3 ? FatStorage::Sdspi : FatStorage::LibraryOnly;
    value.fat_mount_path = lv_textarea_get_text(fat_mount_path_);
    value.fat_partition_label = lv_textarea_get_text(fat_partition_label_);
    const auto partition_size = integer_field(fat_partition_size_, 0);
    value.fat_partition_size_kib = partition_size < 0 ? 0 : static_cast<unsigned>(partition_size);
    value.fat_content_directory = std::filesystem::u8path(lv_textarea_get_text(fat_content_));
    value.fat_sdmmc_width = lv_dropdown_get_selected(fat_sdmmc_width_) == 1 ? 4 : 1;
    value.fat_sdmmc_slot = static_cast<int>(lv_dropdown_get_selected(fat_sdmmc_slot_)) - 1;
    value.fat_sdmmc_clk = integer_field(fat_sdmmc_clk_);
    value.fat_sdmmc_cmd = integer_field(fat_sdmmc_cmd_);
    value.fat_sdmmc_d0 = integer_field(fat_sdmmc_d0_);
    value.fat_sdmmc_d1 = integer_field(fat_sdmmc_d1_);
    value.fat_sdmmc_d2 = integer_field(fat_sdmmc_d2_);
    value.fat_sdmmc_d3 = integer_field(fat_sdmmc_d3_);
    value.fat_sdspi_host = lv_dropdown_get_selected(fat_sdspi_host_) == 1 ? 3 : 2;
    value.fat_sdspi_clk = integer_field(fat_sdspi_clk_);
    value.fat_sdspi_mosi = integer_field(fat_sdspi_mosi_);
    value.fat_sdspi_miso = integer_field(fat_sdspi_miso_);
    value.fat_sdspi_cs = integer_field(fat_sdspi_cs_);
    read_service_values(value);
    value.grasp = detail::any_service_library(value) || value.sntp || value.vault || value.amqp || value.coap || value.dds || value.lwm2m || value.websocket || value.esphome_api || value.upnp || value.mqtt || value.mqtt_agent || (value.lvgl && value.profile == Profile::Full) || lv_obj_has_state(grasp_, LV_STATE_CHECKED);
    value.core_mqtt = value.core_mqtt_agent = false;
    // Legacy protocol-only flags stay in initial_ and YAML for compatibility;
    // they are intentionally absent from the new library-selection interface.
    value.trace_enabled = lv_obj_has_state(trace_enabled_, LV_STATE_CHECKED);
    value.trace_stream = lv_obj_has_state(trace_stream_, LV_STATE_CHECKED);
    const auto trace_size = lv_dropdown_get_selected(trace_buffer_);
    value.trace_buffer_events = trace_size < trace_buffer_choices_.size() ? trace_buffer_choices_[trace_size] : 1024;
    return value;
}

void ProjectCreatorUI::update_preview() {
    update_fat_storage();
    const bool trace_capture = lv_obj_has_state(trace_enabled_, LV_STATE_CHECKED);
    for (auto field : {trace_stream_, trace_buffer_}) {
        if (!busy_ && trace_capture) lv_obj_remove_state(field, LV_STATE_DISABLED);
        else lv_obj_add_state(field, LV_STATE_DISABLED);
    }
    const bool mqtt_agent = lv_obj_has_state(mqtt_agent_, LV_STATE_CHECKED);
    if (mqtt_agent) lv_obj_add_state(mqtt_, LV_STATE_CHECKED);
    if (!busy_ && !mqtt_agent) lv_obj_remove_state(mqtt_, LV_STATE_DISABLED);
    else lv_obj_add_state(mqtt_, LV_STATE_DISABLED);
    const bool allow_lvgl = lv_dropdown_get_selected(profile_) == 1;
    if (!allow_lvgl) lv_obj_remove_state(lvgl_, LV_STATE_CHECKED);
    if (!busy_ && allow_lvgl) lv_obj_remove_state(lvgl_, LV_STATE_DISABLED);
    else lv_obj_add_state(lvgl_, LV_STATE_DISABLED);
    if (detail::mqtt_sync_required(options()) || detail::services_need_time(options())) {
        lv_obj_add_state(sntp_, LV_STATE_CHECKED); lv_obj_add_state(sntp_startup_, LV_STATE_CHECKED);
    }
    const bool include_sntp = lv_obj_has_state(sntp_, LV_STATE_CHECKED);
    if (allow_lvgl || include_sntp || mqtt_agent) lv_obj_add_state(task_scheduler_, LV_STATE_CHECKED);
    if (!busy_ && !allow_lvgl && !include_sntp && !mqtt_agent) lv_obj_remove_state(task_scheduler_, LV_STATE_DISABLED);
    else lv_obj_add_state(task_scheduler_, LV_STATE_DISABLED);
    const bool needs_grasp = detail::any_service_library(options()) || include_sntp || mqtt_agent || lv_obj_has_state(mqtt_, LV_STATE_CHECKED) || lv_obj_has_state(vault_, LV_STATE_CHECKED) ||
        lv_obj_has_state(amqp_, LV_STATE_CHECKED) || lv_obj_has_state(coap_, LV_STATE_CHECKED) || lv_obj_has_state(dds_, LV_STATE_CHECKED) || lv_obj_has_state(lwm2m_, LV_STATE_CHECKED) || lv_obj_has_state(websocket_, LV_STATE_CHECKED) || lv_obj_has_state(esphome_api_, LV_STATE_CHECKED) || lv_obj_has_state(upnp_, LV_STATE_CHECKED) ||
        (allow_lvgl && lv_obj_has_state(lvgl_, LV_STATE_CHECKED));
    if (needs_grasp) lv_obj_add_state(grasp_, LV_STATE_CHECKED);
    if (!busy_ && !needs_grasp) lv_obj_remove_state(grasp_, LV_STATE_DISABLED);
    else lv_obj_add_state(grasp_, LV_STATE_DISABLED);
    const auto target = options().board;
    const bool sntp_network = include_sntp && (lv_obj_has_state(sntp_startup_, LV_STATE_CHECKED) ||
                                             lv_obj_has_state(sntp_daily_, LV_STATE_CHECKED));
    const bool automatic_network = detail::managed_network_services(options()) || detail::managed_mqtt(options()) || detail::services_need_wifi(options());
    if ((sntp_network || automatic_network) && target_info(target).wifi) lv_obj_add_state(wifi_, LV_STATE_CHECKED);
    if (!target_info(target).wifi) lv_obj_remove_state(wifi_, LV_STATE_CHECKED);
    if (!busy_ && target_info(target).wifi && !sntp_network && !automatic_network) lv_obj_remove_state(wifi_, LV_STATE_DISABLED);
    else lv_obj_add_state(wifi_, LV_STATE_DISABLED);
    const auto value = options();
    const auto& selected_target = target_info(value.board);
    lv_label_set_text(overview_target_, (std::string(selected_target.label) + "\n" +
        (value.profile == Profile::Minimal ? "Minimal application" : "Full services")).c_str());
    std::string features;
    for (const auto& item : {std::pair{value.wifi, "Wi-Fi"}, std::pair{value.lvgl, "LVGL"}}) {
        if (item.first) { if (!features.empty()) features += "  /  "; features += item.second; }
    }
    const unsigned libraries = unsigned(value.task_scheduler) + unsigned(value.grasp) + unsigned(value.vault) +
        unsigned(value.amqp) + unsigned(value.coap) + unsigned(value.dds) + unsigned(value.lwm2m) +
        unsigned(value.websocket) + unsigned(value.esphome_api) + unsigned(value.ddns) + unsigned(value.upnp) + unsigned(value.fat_filesystem) + unsigned(value.sntp) +
        unsigned(value.mqtt) + unsigned(value.mqtt_agent) + unsigned(value.core_sntp) +
        unsigned(value.core_json) + unsigned(value.core_pkcs11) + unsigned(value.ota_manager) + unsigned(value.runtime_settings) + unsigned(value.diagnostics) + unsigned(value.app_state) + unsigned(value.mdns_service) + unsigned(value.http_service) + unsigned(value.mqtt_outbox);
    if (!features.empty()) features += "\n";
    features += std::to_string(libraries) + (libraries == 1 ? " optional library" : " optional libraries");
    lv_label_set_text(overview_features_, features.c_str());
    try { lv_label_set_text(preview_, yaml(value).c_str()); }
    catch (const std::exception&) { lv_label_set_text(preview_, "Enter a valid project name to preview the configuration."); }
    lv_label_set_text(build_files_, "Build system: ESP-IDF 6.1 / CMakePresets.json");
    if (!busy_ && !finished_) {
        lv_label_set_text(commands_, "Open an ESP-IDF 6.1 terminal in the generated folder.\n\ncmake --preset espos\ncmake --build --preset espos");
    }
    lv_label_set_text(destination_, (value.output_parent / std::filesystem::u8path(value.project_name)).u8string().c_str());
    std::string hint = value.profile == Profile::Minimal
        ? "Minimal starts an ESP-OS application task. Select Full to include LVGL and keyboard components."
        : "Full includes configuration, prediction and task services. LVGL is available on every target.";
    if (value.lvgl) hint += detail::effective_lvgl_board(value) == "custom" ?
        " Select a board or configure a custom port in LVGL Setup." : " The selected display and touch setup starts automatically.";
    if (value.board == Board::CrowPanelP4)
        hint += " P4 uses the CrowPanel 9-inch hardware defaults (16 MiB flash).";
    if (target_info(value.board).preview) hint += " This processor has preview support in ESP-IDF 6.1.";
    if (!target_info(value.board).wifi) hint += " This processor has no Wi-Fi radio.";
    if (value.wifi && value.board == Board::CrowPanelP4)
        hint += " Wi-Fi on P4 requires an external radio backend.";
    lv_label_set_text(hint_, hint.c_str());
    if (!busy_) {
        const bool existing = destination_exists(value);
        const auto problem = existing ? validate_regeneration(value) : validate(value);
        lv_label_set_text(generate_label_, existing ? "Regenerate project" : "Generate project");
        if (problem.empty()) lv_obj_remove_state(generate_, LV_STATE_DISABLED);
        else lv_obj_add_state(generate_, LV_STATE_DISABLED);
        if (!finished_) {
            BuildRequest request;
            request.options = value;
            request.project_directory = value.output_parent / value.project_name;
            const bool changed_settings = existing && !validate_project_settings(request).empty();
            lv_label_set_text(status_, !problem.empty() ? "Check project settings" :
                changed_settings ? "Settings changed" : existing ? "Project ready" : "Ready to generate");
            color(status_, problem.empty() ? ink : 0xae482c);
            lv_label_set_text(detail_, !problem.empty() ? problem.c_str() : existing ?
                changed_settings ? "Regenerate to apply these settings before building or uploading." :
                "Regenerate to refresh settings, or build and upload the existing project." :
                "A new folder will contain the selected firmware source.");
        }
    }
    update_boot_screen();
    update_sntp();
    update_lvgl();
    update_network_services();
    update_mqtt();
    update_services();
    update_actions();
}

void ProjectCreatorUI::set_editable(bool editable) {
    for (auto object : controls_) {
        if (editable) lv_obj_remove_state(object, LV_STATE_DISABLED);
        else lv_obj_add_state(object, LV_STATE_DISABLED);
    }
}

unsigned ProjectCreatorUI::selected_qemu_trace_port() const {
    const auto* value = lv_textarea_get_text(trace_port_);
    unsigned port = 0;
    if (!value || !*value) return 0;
    for (const auto* digit = value; *digit; ++digit) {
        if (*digit < '0' || *digit > '9') return 0;
        port = port * 10 + static_cast<unsigned>(*digit - '0');
        if (port > 65535) return 0;
    }
    return port;
}

void ProjectCreatorUI::remember() const { save_settings(settings_file_, options(), {tools_, preferred_port_, selected_baud(), preferred_ui_format_, lv_obj_has_state(trace_qemu_, LV_STATE_CHECKED), selected_qemu_trace_port() ? selected_qemu_trace_port() : preferred_qemu_trace_port_}); }

bool ProjectCreatorUI::output_contains(const std::string& text) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (log_text_ + pending_output_).find(text) != std::string::npos;
}

void ProjectCreatorUI::configure_qemu_viewer(const std::filesystem::path& executable, bool headless,
    const std::filesystem::path& input_script, const std::filesystem::path& screenshot) {
    qemu_viewer_executable_ = executable;
    qemu_viewer_headless_ = headless;
    qemu_input_script_ = input_script;
    qemu_screenshot_ = screenshot;
}

void ProjectCreatorUI::verify_interactions() {
    const auto original_services = options();
    for (auto* field : service_libraries_) lv_obj_remove_state(field, LV_STATE_CHECKED);
    update_preview();
    const auto original_tools = tools_;
    open_tools();
    if (tool_fields_.size() != 3 ||
        std::filesystem::u8path(lv_textarea_get_text(tool_fields_[0])) != original_tools.idf_path ||
        std::filesystem::u8path(lv_textarea_get_text(tool_fields_[1])) != original_tools.idf_python ||
        std::filesystem::u8path(lv_textarea_get_text(tool_fields_[2])) != original_tools.cmake_executable)
        throw std::runtime_error("Build tools did not expose the three native ESP-IDF paths");
    auto* tool_actions = lv_obj_get_child(lv_obj_get_child(picker_, 0), -1);
    lv_obj_send_event(lv_obj_get_child(tool_actions, 0), LV_EVENT_CLICKED, nullptr);
    if (picker_ || tools_.idf_path != original_tools.idf_path || tools_.idf_python != original_tools.idf_python ||
        tools_.cmake_executable != original_tools.cmake_executable)
        throw std::runtime_error("Saving native Build tools changed or swapped SDK paths");
    verify_fat_storage_interactions();
    verify_boot_screen_interactions();
    verify_sntp_interactions();
    verify_network_interactions();
    verify_mqtt_interactions();
    verify_lvgl_interactions();
    const auto original_tab = lv_tabview_get_tab_active(tabs_);
    lv_tabview_set_active(tabs_, 0, LV_ANIM_OFF);
    lv_obj_send_event(libraries_button_, LV_EVENT_CLICKED, nullptr);
    if (lv_tabview_get_tab_active(tabs_) != 4)
        throw std::runtime_error("Choose libraries must open the library selections");
    lv_tabview_set_active(tabs_, original_tab, LV_ANIM_OFF);
    const auto original_libraries = options();
    lv_obj_add_state(mqtt_agent_, LV_STATE_CHECKED);
    lv_obj_send_event(mqtt_agent_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!options().mqtt || !options().mqtt_agent || !lv_obj_has_state(mqtt_, LV_STATE_DISABLED))
        throw std::runtime_error("MQTTAgent must include its MQTT dependency");
    lv_obj_remove_state(mqtt_agent_, LV_STATE_CHECKED);
    lv_obj_send_event(mqtt_agent_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (lv_obj_has_state(mqtt_, LV_STATE_DISABLED))
        throw std::runtime_error("MQTT must be independently selectable without MQTTAgent");
    const auto original_library_profile = lv_dropdown_get_selected(profile_);
    lv_dropdown_set_selected(profile_, 0);
    lv_obj_send_event(profile_, LV_EVENT_VALUE_CHANGED, nullptr);
    const auto clear_application_libraries = [&] {
        for (auto field : {task_scheduler_, grasp_, vault_, amqp_, coap_, dds_, lwm2m_, websocket_, esphome_api_, ddns_, upnp_, mqtt_, mqtt_agent_, fat_filesystem_, sntp_})
            lv_obj_remove_state(field, LV_STATE_CHECKED);
    };
    clear_application_libraries();
    lv_obj_send_event(grasp_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().task_scheduler || options().grasp || options().vault || options().amqp || options().coap || options().dds || options().lwm2m || options().websocket || options().esphome_api || options().ddns || options().upnp || options().fat_filesystem || options().sntp)
        throw std::runtime_error("Minimal profile must allow all application library selections off");
    for (auto field : {task_scheduler_, grasp_, vault_, amqp_, coap_, dds_, lwm2m_, websocket_, esphome_api_, ddns_, upnp_, mqtt_, mqtt_agent_, fat_filesystem_}) {
        clear_application_libraries();
        lv_obj_add_state(field, LV_STATE_CHECKED);
        lv_obj_send_event(field, LV_EVENT_VALUE_CHANGED, nullptr);
        const auto selected = options();
        if ((field == task_scheduler_ && !selected.task_scheduler) ||
            (field == grasp_ && !selected.grasp) || (field == vault_ && !selected.vault) ||
            (field == amqp_ && !selected.amqp) || (field == coap_ && !selected.coap) || (field == dds_ && !selected.dds) ||
            (field == lwm2m_ && !selected.lwm2m) || (field == websocket_ && !selected.websocket) || (field == esphome_api_ && !selected.esphome_api) ||
            (field == ddns_ && !selected.ddns) || (field == upnp_ && !selected.upnp) || (field == mqtt_ && !selected.mqtt) || (field == mqtt_agent_ && !selected.mqtt_agent) || (field == fat_filesystem_ && !selected.fat_filesystem))
            throw std::runtime_error("Application library checkbox did not update generation settings");
        if ((field == vault_ || field == amqp_ || field == coap_ || field == dds_ || field == lwm2m_ || field == websocket_ || field == esphome_api_ || field == upnp_ || field == mqtt_ || field == mqtt_agent_) &&
            (!selected.grasp || !lv_obj_has_state(grasp_, LV_STATE_CHECKED) || !lv_obj_has_state(grasp_, LV_STATE_DISABLED)))
            throw std::runtime_error("Selected memory-owning protocol libraries must include Grasp");
        if ((field == fat_filesystem_ || field == ddns_) && (selected.grasp || lv_obj_has_state(grasp_, LV_STATE_DISABLED)))
            throw std::runtime_error("The SDK FAT filesystem and bounded DDNS library must not require Grasp");
    }
    clear_application_libraries();
    lv_obj_send_event(amqp_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (lv_obj_has_state(grasp_, LV_STATE_DISABLED))
        throw std::runtime_error("Grasp must be independently selectable without its dependents");
    lv_dropdown_set_selected(profile_, 1);
    lv_obj_send_event(profile_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!options().task_scheduler || !lv_obj_has_state(task_scheduler_, LV_STATE_DISABLED))
        throw std::runtime_error("Full profile must include Task Scheduler");
    lv_obj_add_state(lvgl_, LV_STATE_CHECKED);
    lv_obj_send_event(lvgl_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!options().grasp || !lv_obj_has_state(grasp_, LV_STATE_DISABLED))
        throw std::runtime_error("LVGL must include Grasp");
    lv_dropdown_set_selected(profile_, original_library_profile);
    if (original_libraries.lvgl) lv_obj_add_state(lvgl_, LV_STATE_CHECKED);
    else lv_obj_remove_state(lvgl_, LV_STATE_CHECKED);
    const std::pair<lv_obj_t*, bool> library_values[] = {
        {task_scheduler_, original_libraries.task_scheduler}, {grasp_, original_libraries.grasp},
        {vault_, original_libraries.vault}, {amqp_, original_libraries.amqp},
        {coap_, original_libraries.coap}, {dds_, original_libraries.dds},
        {lwm2m_, original_libraries.lwm2m}, {websocket_, original_libraries.websocket}, {esphome_api_, original_libraries.esphome_api},
        {ddns_, original_libraries.ddns}, {upnp_, original_libraries.upnp},
        {fat_filesystem_, original_libraries.fat_filesystem},
        {sntp_, original_libraries.sntp},
        {mqtt_, original_libraries.mqtt}, {mqtt_agent_, original_libraries.mqtt_agent},
        };
    for (const auto& item : library_values) {
        if (item.second) lv_obj_add_state(item.first, LV_STATE_CHECKED);
        else lv_obj_remove_state(item.first, LV_STATE_CHECKED);
    }
    update_preview();
    const auto original_trace = options();
    const auto original_trace_port = std::string(lv_textarea_get_text(trace_port_));
    lv_textarea_set_text(trace_port_, "45679");
    lv_obj_send_event(trace_port_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (selected_qemu_trace_port() != 45679) throw std::runtime_error("QEMU trace port did not follow the input");
    lv_textarea_set_text(trace_port_, "65536");
    lv_obj_send_event(trace_port_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (selected_qemu_trace_port() || !lv_obj_has_state(trace_open_, LV_STATE_DISABLED))
        throw std::runtime_error("Invalid QEMU trace port must disable trace launch");
    lv_textarea_set_text(trace_port_, original_trace_port.c_str());
    lv_obj_send_event(trace_port_, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_add_state(trace_enabled_, LV_STATE_CHECKED);
    lv_obj_add_state(trace_stream_, LV_STATE_CHECKED);
    lv_dropdown_set_selected(trace_buffer_, 4);
    lv_obj_send_event(trace_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!options().trace_enabled || !options().trace_stream || options().trace_buffer_events != 2048 ||
        lv_obj_has_state(trace_buffer_, LV_STATE_DISABLED))
        throw std::runtime_error("Trace recorder controls did not update generation settings");
    lv_obj_remove_state(trace_enabled_, LV_STATE_CHECKED);
    lv_obj_send_event(trace_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!lv_obj_has_state(trace_buffer_, LV_STATE_DISABLED) || !lv_obj_has_state(trace_stream_, LV_STATE_DISABLED) ||
        !lv_obj_has_state(trace_qemu_, LV_STATE_DISABLED))
        throw std::runtime_error("Disabled recorder must disable its buffer and streaming controls");
    if (original_trace.trace_enabled) lv_obj_add_state(trace_enabled_, LV_STATE_CHECKED);
    if (!original_trace.trace_stream) lv_obj_remove_state(trace_stream_, LV_STATE_CHECKED);
    const auto trace_choice = std::find(trace_buffer_choices_.begin(), trace_buffer_choices_.end(), original_trace.trace_buffer_events);
    lv_dropdown_set_selected(trace_buffer_, static_cast<uint32_t>(trace_choice - trace_buffer_choices_.begin()));
    lv_obj_send_event(trace_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    const auto saved_ui_format = lv_dropdown_get_selected(designer_format_);
    lv_dropdown_set_selected(designer_format_, 1);
    lv_obj_send_event(designer_format_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (preferred_ui_format_ != "protobuf") throw std::runtime_error("UI integration selection did not update");
    lv_dropdown_set_selected(designer_format_, saved_ui_format);
    lv_obj_send_event(designer_format_, LV_EVENT_VALUE_CHANGED, nullptr);
    const auto original_target = lv_dropdown_get_selected(board_);
    const auto original_profile = lv_dropdown_get_selected(profile_);
    const bool original_lvgl = options().lvgl, original_wifi = options().wifi;
    lv_dropdown_set_selected(profile_, 1);
    lv_obj_send_event(profile_, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_add_state(lvgl_, LV_STATE_CHECKED);
    lv_obj_send_event(lvgl_, LV_EVENT_VALUE_CHANGED, nullptr);
    const auto& targets = supported_targets();
    for (size_t i = 0; i < targets.size(); ++i) {
        lv_dropdown_set_selected(board_, static_cast<uint32_t>(i));
        lv_obj_send_event(board_, LV_EVENT_VALUE_CHANGED, nullptr);
        if (options().board != targets[i].board || !options().lvgl || lv_obj_has_state(lvgl_, LV_STATE_DISABLED))
            throw std::runtime_error("Target selection must retain enabled LVGL in the Full profile");
        if (!targets[i].wifi && (options().wifi || !lv_obj_has_state(wifi_, LV_STATE_DISABLED)))
            throw std::runtime_error("Processors without a Wi-Fi radio must disable that option");
    }
    lv_dropdown_set_selected(board_, original_target);
    lv_dropdown_set_selected(profile_, original_profile);
    if (original_lvgl) lv_obj_add_state(lvgl_, LV_STATE_CHECKED);
    else lv_obj_remove_state(lvgl_, LV_STATE_CHECKED);
    if (original_wifi) lv_obj_add_state(wifi_, LV_STATE_CHECKED);
    else lv_obj_remove_state(wifi_, LV_STATE_CHECKED);
    lv_obj_send_event(board_, LV_EVENT_VALUE_CHANGED, nullptr);
    const auto original_name = std::string(lv_textarea_get_text(name_));
    lv_textarea_set_text(name_, "");
    lv_obj_send_event(name_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!lv_obj_has_state(generate_, LV_STATE_DISABLED))
        throw std::runtime_error("An empty project name did not disable generation");
    lv_textarea_set_text(name_, original_name.c_str());
    lv_obj_send_event(name_, LV_EVENT_VALUE_CHANGED, nullptr);
    const auto original_source = std::string(lv_textarea_get_text(source_));
    choose_folder(source_);
    if (lv_group_get_default() != picker_group_ || lv_group_get_focused(picker_group_) != picker_path_)
        throw std::runtime_error("The folder picker did not acquire keyboard focus");
    lv_group_send_data(picker_group_, 'x');
    if (original_source != lv_textarea_get_text(source_))
        throw std::runtime_error("The folder picker changed the background form");
    close_folder_picker();
    if (lv_group_get_default() != input_group_)
        throw std::runtime_error("The main form did not regain keyboard focus");
    // Full/LVGL interaction checks select required libraries along the way.
    // Restore the requested library set before the smoke test generates output.
    for (const auto& item : library_values) {
        if (item.second) lv_obj_add_state(item.first, LV_STATE_CHECKED);
        else lv_obj_remove_state(item.first, LV_STATE_CHECKED);
    }
    set_lvgl_values(original_libraries);
    set_network_values(original_libraries);
    if (original_libraries.wifi) lv_obj_add_state(wifi_, LV_STATE_CHECKED); else lv_obj_remove_state(wifi_, LV_STATE_CHECKED);
    update_preview();
    const auto restored = options();
    if (detail::lvgl_metadata(restored) != detail::lvgl_metadata(original_libraries))
        throw std::runtime_error("UI verification did not preserve LVGL display and buffer settings");
    if (restored.task_scheduler != original_libraries.task_scheduler || restored.grasp != original_libraries.grasp ||
        restored.vault != original_libraries.vault || restored.amqp != original_libraries.amqp || restored.coap != original_libraries.coap || restored.dds != original_libraries.dds || restored.lwm2m != original_libraries.lwm2m || restored.websocket != original_libraries.websocket || restored.esphome_api != original_libraries.esphome_api || restored.ddns != original_libraries.ddns || restored.upnp != original_libraries.upnp || restored.fat_filesystem != original_libraries.fat_filesystem)
        throw std::runtime_error("UI interaction checks did not preserve application library selections");
    set_service_values(original_services); set_sntp_values(original_services);
    if (original_services.wifi) lv_obj_add_state(wifi_,LV_STATE_CHECKED); else lv_obj_remove_state(wifi_,LV_STATE_CHECKED);
    if (original_services.task_scheduler) lv_obj_add_state(task_scheduler_,LV_STATE_CHECKED); else lv_obj_remove_state(task_scheduler_,LV_STATE_CHECKED);
    update_preview(); verify_service_interactions();
}

void ProjectCreatorUI::begin_generation() {
    if (busy_) { cancel_ = true; return; }
    const auto value = options();
    // Read UI-owned selections on this thread; the generation worker uses the
    // same SDK/Python/tool snapshot even if the next operation changes them.
    const auto selected_tools = tools_;
    const bool regenerate = destination_exists(value);
    if (const auto problem = regenerate ? validate_regeneration(value) : validate(value); !problem.empty()) {
        lv_label_set_text(status_, "Check project settings");
        color(status_, 0xae482c);
        lv_label_set_text(detail_, problem.c_str());
        finished_ = true;
        succeeded_ = false;
        return;
    }
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_ = {};
        result_ = {};
        error_.clear();
        worker_done_ = false;
    }
    busy_ = true;
    regenerating_ = regenerate;
    action_ = Action::Generate;
    finished_ = succeeded_ = false;
    cancel_ = false;
    set_editable(false);
    update_actions();
    lv_label_set_text(generate_label_, "Cancel");
    lv_label_set_text(status_, regenerate ? "Preparing regeneration..." : "Preparing project...");
    color(status_, ink);
    lv_bar_set_value(bar_, 0, LV_ANIM_OFF);
    try { remember(); } catch (const std::exception& error) {
        lv_label_set_text(detail_, error.what());
    }
    worker_ = std::thread([this, value, regenerate, selected_tools] {
        try {
            const auto progress_callback = [this](const Progress& progress) {
                std::lock_guard<std::mutex> lock(mutex_);
                progress_ = progress;
            };
            auto generated = regenerate ? espos::creator::regenerate(value, progress_callback, &cancel_) :
                                         espos::creator::generate(value, progress_callback, &cancel_);
            std::string editor_status;
            try {
                BuildRequest editor_request;
                editor_request.project_directory = generated.project_directory;
                editor_request.options = value;
                editor_request.tools = selected_tools;
                const auto editor = configure_vscode_project(editor_request);
                editor_status = std::string(editor.configured ? "VS Code setup: " : "VS Code setup warning: ") + editor.message;
            } catch (const std::exception& error) {
                // Firmware generation has already committed successfully. A
                // local editor setup problem must leave that result usable.
                editor_status = std::string("VS Code setup warning: ") + error.what();
            }
            generated.build_instructions += "\n\n" + editor_status;
            std::lock_guard<std::mutex> lock(mutex_);
            progress_.status = std::move(editor_status);
            result_ = std::move(generated);
        } catch (const std::exception& error) {
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = error.what();
        }
        std::lock_guard<std::mutex> lock(mutex_);
        worker_done_ = true;
    });
}

void ProjectCreatorUI::poll() {
    poll_ui_designer();
    poll_monitor();
    if (!busy_) return;
    if (action_ != Action::Generate) { poll_build(); return; }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto percentage = progress_.total_bytes ?
        static_cast<int>(100.0 * progress_.bytes_done / progress_.total_bytes) : 0;
    lv_bar_set_value(bar_, percentage, LV_ANIM_OFF);
    const auto status = std::string(regenerating_ ? "Regenerating project - " : "Generating project - ") + std::to_string(percentage) + "%";
    lv_label_set_text(status_, status.c_str());
    auto detail = std::to_string(progress_.files_done) + " / " + std::to_string(progress_.total_files) + " files  |  "
        + compact_bytes(progress_.bytes_done) + " / " + compact_bytes(progress_.total_bytes);
    if (!progress_.status.empty()) detail += "\n" + progress_.status;
    lv_label_set_text(detail_, detail.c_str());
    if (!worker_done_) return;
    busy_ = false;
    finished_ = true;
    succeeded_ = error_.empty();
    set_editable(true);
    lv_label_set_text(generate_label_, "Generate project");
    lv_label_set_text(status_, succeeded_ ? regenerating_ ? "Project regenerated" : "Project created" : "Generation stopped");
    color(status_, succeeded_ ? 0x18744a : 0xae482c);
    if (succeeded_) {
        // A committed password is no longer a pending edit. Never replay a
        // stale masked value over a credential rotated outside this window.
        updating_network_ = true;
        lv_textarea_set_text(mqtt_password_, "");
        lv_textarea_set_placeholder_text(mqtt_password_, "Leave unchanged to keep the project secret");
        mqtt_password_edited_ = false;
        initial_.mqtt_password.clear(); initial_.mqtt_password_provided = false;
        updating_services_ = true;
        lv_textarea_set_text(service_paths_[2], ""); lv_textarea_set_text(service_paths_[3], "");
        http_key_edited_ = http_token_edited_ = false;
        initial_.http_private_key_file.clear(); initial_.http_token_file.clear(); initial_.http_private_key_provided = initial_.http_token_provided = false;
        updating_services_ = false;
        updating_network_ = false;
        lv_bar_set_value(bar_, 100, LV_ANIM_OFF);
        auto final_detail = std::to_string(result_.files) + " files  |  " + compact_bytes(result_.bytes)
            + "\n" + result_.project_directory.u8string();
        if (!result_.backup_directory.empty()) final_detail += "\nBackup: " + result_.backup_directory.u8string();
        if (progress_.status.rfind("VS Code setup", 0) == 0) final_detail += "\n" + progress_.status;
        if (progress_.status.rfind("VS Code setup warning:", 0) == 0) {
            lv_label_set_text(status_, regenerating_ ? "Project regenerated; check VS Code setup" : "Project created; check VS Code setup");
            color(status_, 0xae482c);
        }
        lv_label_set_text(detail_, final_detail.c_str());
        lv_label_set_text(commands_, result_.build_instructions.c_str());
        if (options().lvgl && project_has_designed_ui(result_.project_directory)) {
            try {
                mark_designed_ui_applied(result_.project_directory);
                lv_label_set_text(designer_status_, "Designed UI applied. Build or Upload now includes it at startup.");
            } catch (const std::exception& error) { lv_label_set_text(designer_status_, error.what()); }
        }
        lv_obj_add_state(generate_, LV_STATE_DISABLED);
    } else lv_label_set_text(detail_, error_.c_str());
    update_preview();
}

std::string ProjectCreatorUI::selected_port() const {
    const auto selected = lv_dropdown_get_selected(port_dropdown_);
    return selected > 0 && selected <= ports_.size() ? ports_[selected - 1].device : std::string{};
}

void ProjectCreatorUI::refresh_ports() {
    ports_ = enumerate_serial_ports();
    std::string choices = ports_.empty() ? "No serial ports found" : "Select a serial port";
    uint32_t selected = 0;
    for (size_t i = 0; i < ports_.size(); ++i) {
        const auto& port = ports_[i];
        choices += "\n" + port.device;
        if (!port.description.empty()) choices += " - " + port.description;
        if (port.device == preferred_port_) selected = static_cast<uint32_t>(i + 1);
    }
    if (!preferred_port_.empty() && !selected) {
        choices += "\n" + preferred_port_ + " (not connected)";
        selected = static_cast<uint32_t>(ports_.size() + 1);
    }
    lv_dropdown_set_options(port_dropdown_, choices.c_str());
    lv_dropdown_set_selected(port_dropdown_, selected);
    update_actions();
}

void ProjectCreatorUI::update_actions() {
    if (!build_button_) return;
    const auto value = options();
    std::error_code error;
    const auto project = value.output_parent / value.project_name;
    const bool project_exists = std::filesystem::is_regular_file(project / "project.json", error) &&
                               std::filesystem::is_regular_file(project / "CMakeLists.txt", error);
    const auto enable = [](lv_obj_t* object, bool enabled) {
        if (enabled) lv_obj_remove_state(object, LV_STATE_DISABLED);
        else lv_obj_add_state(object, LV_STATE_DISABLED);
    };
    enable(trace_stream_, !busy_ && value.trace_enabled);
    enable(trace_buffer_, !busy_ && value.trace_enabled);
    enable(trace_qemu_, !busy_ && value.trace_enabled);
    enable(trace_port_, !busy_);
    const bool trace_port_valid = selected_qemu_trace_port() != 0;
    enable(trace_open_, (!busy_ && trace_port_valid) || (qemu_running_ && qemu_trace_port_ != 0));
    BuildRequest request;
    request.options = value;
    request.project_directory = project;
    const bool settings_match = project_exists && validate_project_settings(request).empty();
    request.tools = tools_;
    const bool ui_applied = !value.lvgl || !designed_ui_needs_regeneration(project);
    enable(build_button_, !busy_ && settings_match && ui_applied);
    enable(upload_button_, !busy_ && settings_match && ui_applied && !selected_port().empty());
    const auto qemu_problem = validate_qemu(request, value.source_root / "tools/qemu");
    enable(qemu_button_, !busy_ && settings_match && qemu_problem.empty() && (!value.trace_enabled || trace_port_valid));
    lv_label_set_text(qemu_hint_, qemu_problem.empty() ?
        value.trace_enabled && !trace_port_valid ? "Enter a QEMU trace port from 1 to 65535 in the Trace tab." :
        "QEMU opens the LVGL UI in a separate window. Use the mouse as touch; Stop ends emulation." : qemu_problem.c_str());
    enable(cancel_button_, busy_ && action_ != Action::Generate);
    lv_label_set_text(lv_obj_get_child(cancel_button_, 0), busy_ && action_ == Action::Qemu ? "Stop" : "Cancel");
    enable(port_dropdown_, !busy_ && !monitor_active_);
    enable(port_refresh_button_, !busy_ && !monitor_active_);
    std::error_code designer_error;
    enable(designer_button_, !busy_ && project_exists &&
        std::filesystem::is_regular_file(ui_designer_executable(value.source_root), designer_error));
    enable(designer_apply_, !busy_ && project_has_designed_ui(project));
    update_monitor_actions();
}

void ProjectCreatorUI::open_ui_designer() {
    if (busy_) return;
    designer_poll_ = {};
    poll_ui_designer();
    try {
        const auto command = plan_ui_designer(options(), preferred_ui_format_);
        launch_application(command);
        lv_label_set_text(designer_status_, "Designer opened. Use File > Send UI to ESP-OS to return your screens.");
        color(designer_status_, muted);
        lv_tabview_set_active(tabs_, 3, LV_ANIM_OFF);
    } catch (const std::exception& error) {
        lv_label_set_text(designer_status_, error.what());
        color(designer_status_, 0xae482c);
    }
}
void ProjectCreatorUI::show_ui_designer() { lv_tabview_set_active(tabs_, 3, LV_ANIM_OFF); }
void ProjectCreatorUI::show_libraries() { lv_tabview_set_active(tabs_, 4, LV_ANIM_OFF); }
void ProjectCreatorUI::show_trace() { lv_tabview_set_active(tabs_, 5, LV_ANIM_OFF); }
void ProjectCreatorUI::show_fat_storage() { lv_tabview_set_active(tabs_, 6, LV_ANIM_OFF); }

void ProjectCreatorUI::trace_open_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    try {
        Command command;
        command.executable = self->options().source_root / "build/espos-trace/bin/ESPOSTrace";
#ifdef _WIN32
        command.executable += ".exe";
#endif
        if (!std::filesystem::is_regular_file(command.executable))
            throw std::runtime_error("Build the trace viewer with tools/ESPOSTrace/scripts/build.ps1 first.");
        command.working_directory = command.executable.parent_path();
        const auto port = self->selected_port();
        if (self->qemu_running_ && self->qemu_trace_port_)
            command.arguments = {"--qemu-port", std::to_string(self->qemu_trace_port_)};
        else if (!port.empty()) command.arguments = {"--serial-port", port, "--baud", std::to_string(self->selected_baud())};
        command.arguments.insert(command.arguments.end(), {"--qemu-default-port", std::to_string(self->selected_qemu_trace_port())});
        launch_application(command);
        lv_label_set_text(self->trace_status_, self->qemu_running_ && self->qemu_trace_port_ ?
            "ESPOS Trace connected to the running QEMU application." : "ESPOS Trace opened. Connect to a device or running QEMU there.");
    } catch (const std::exception& error) { lv_label_set_text(self->trace_status_, error.what()); }
}

void ProjectCreatorUI::poll_ui_designer() {
    const auto now = std::chrono::steady_clock::now();
    if (now < designer_poll_) return;
    designer_poll_ = now + std::chrono::milliseconds(500);
    const auto value = options();
    const auto project = value.output_parent / value.project_name;
    const bool changed_project = project != designer_project_;
    if (changed_project) {
        designer_project_ = project; designer_received_ = false; designer_stamp_ = {};
        lv_label_set_text(designer_status_, destination_exists(value) ?
            "Open the UI Designer to create screens for this project." :
            "Generate this project, then open its UI Designer.");
        color(designer_status_, muted);
    }
    const bool received = project_has_designed_ui(project);
    std::error_code error;
    const auto stamp = received ? std::filesystem::last_write_time(project / "components/GeneratedUI/espos-ui.json", error) :
                                 std::filesystem::file_time_type{};
    if (!busy_ && received && !error && (changed_project || !designer_received_ || stamp != designer_stamp_)) {
        const bool new_export = !changed_project;
        designer_received_ = true;
        designer_stamp_ = stamp;
        if (new_export) {
            lv_dropdown_set_selected(profile_, 1);
            lv_obj_add_state(lvgl_, LV_STATE_CHECKED);
            finished_ = succeeded_ = false;
            update_preview();
        }
        lv_label_set_text(designer_status_,
            "UI received in components/GeneratedUI. Apply UI settings and regenerate, then Build or Upload. QEMU also displays this UI.");
        color(designer_status_, 0x18744a);
    } else if (!busy_ && !received && designer_received_) {
        designer_received_ = false;
        lv_label_set_text(designer_status_, "No generated UI is attached to this project.");
        color(designer_status_, muted);
    }
    if (!busy_) update_actions();
}

void ProjectCreatorUI::designer_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->open_ui_designer();
}
void ProjectCreatorUI::designer_format_changed(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->preferred_ui_format_ = lv_dropdown_get_selected(self->designer_format_) == 1 ? "protobuf" : "c";
    try { self->remember(); } catch (const std::exception& error) { lv_label_set_text(self->designer_status_, error.what()); }
}
void ProjectCreatorUI::designer_apply_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    if (self->busy_) return;
    lv_dropdown_set_selected(self->profile_, 1);
    lv_obj_add_state(self->lvgl_, LV_STATE_CHECKED);
    self->finished_ = self->succeeded_ = false;
    self->update_preview();
    self->begin_generation();
}

void ProjectCreatorUI::begin_build(bool upload, bool emulate) {
    if (busy_) return;
    if (emulate) upload = false;
    BuildRequest request;
    request.options = options();
    request.project_directory = request.options.output_parent / request.options.project_name;
    request.tools = tools_;
    request.serial_port = selected_port();
    request.upload = upload;
    if (!emulate && request.options.lvgl && designed_ui_needs_regeneration(request.project_directory)) {
        lv_label_set_text(status_, "Apply the returned UI first");
        lv_label_set_text(detail_, "Open UI Designer and select Apply UI settings and regenerate, then build or upload.");
        color(status_, 0xae482c);
        finished_ = true;
        succeeded_ = false;
        return;
    }
    const auto qemu_bundle = request.options.source_root / "tools/qemu";
    const auto trace_port = selected_qemu_trace_port();
    if (emulate && request.options.trace_enabled && !trace_port) {
        lv_label_set_text(status_, "Check QEMU trace port");
        lv_label_set_text(detail_, "Enter a QEMU trace port from 1 to 65535 in the Trace tab.");
        color(status_, 0xae482c);
        finished_ = true; succeeded_ = false; return;
    }
    std::filesystem::path qemu_trace_viewer;
    if (emulate && request.options.trace_enabled && lv_obj_has_state(trace_qemu_, LV_STATE_CHECKED)) {
        qemu_trace_viewer = request.options.source_root / "build/espos-trace/bin/ESPOSTrace";
#ifdef _WIN32
        qemu_trace_viewer += ".exe";
#endif
        if (!std::filesystem::is_regular_file(qemu_trace_viewer)) {
            lv_label_set_text(status_, "Build ESP-OS Trace first");
            lv_label_set_text(detail_, "Build tools/ESPOSTrace, or clear Open live trace with QEMU in the Trace tab.");
            color(status_, 0xae482c);
            finished_ = true; succeeded_ = false; return;
        }
    }
    if (emulate) {
        if (const auto problem = validate_qemu(request, qemu_bundle); !problem.empty()) {
            lv_label_set_text(status_, "Check QEMU settings");
            lv_label_set_text(detail_, problem.c_str());
            color(status_, 0xae482c);
            finished_ = true;
            succeeded_ = false;
            return;
        }
    }
    if (upload) {
        const auto available = enumerate_serial_ports();
        if (request.serial_port.empty() || std::none_of(available.begin(), available.end(), [&](const SerialPort& port) {
                return port.device == request.serial_port;
            })) {
            lv_label_set_text(status_, "Select a connected serial port");
            lv_label_set_text(detail_, "Connect the board, choose Refresh, then select its serial port.");
            color(status_, 0xae482c);
            finished_ = true;
            succeeded_ = false;
            refresh_ports();
            return;
        }
    }
    if (const auto problem = validate_build(request); !problem.empty()) {
        lv_label_set_text(status_, "Check build settings");
        lv_label_set_text(detail_, problem.c_str());
        color(status_, 0xae482c);
        finished_ = true;
        succeeded_ = false;
        return;
    }
    upload_monitor_options_.reset();
    if (upload) {
        upload_monitor_options_ = SerialMonitorOptions{request.serial_port, selected_baud()};
        if (monitor_active_) disconnect_monitor("Disconnected for upload. Monitor will reconnect after a successful upload.");
    }
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_output_.clear();
        log_text_.clear();
        error_.clear();
        worker_done_ = false;
        build_step_ = build_steps_ = 0;
        qemu_running_ = false;
        qemu_trace_port_ = 0;
    }
    log_path_ = request.project_directory / ".creator" / (emulate ? "last-qemu.log" : upload ? "last-upload.log" : "last-build.log");
    busy_ = true;
    action_ = emulate ? Action::Qemu : upload ? Action::Upload : Action::Build;
    finished_ = succeeded_ = false;
    cancel_ = false;
    build_started_ = std::chrono::steady_clock::now();
    set_editable(false);
    lv_obj_add_state(generate_, LV_STATE_DISABLED);
    update_actions();
    lv_tabview_set_active(tabs_, 1, LV_ANIM_OFF);
    lv_label_set_text(log_label_, "Starting tools...");
    lv_label_set_text(status_, emulate ? "Building for QEMU..." : upload ? "Building and uploading..." : "Building project...");
    color(status_, ink);
    lv_bar_set_value(bar_, 0, LV_ANIM_OFF);
    try { remember(); } catch (const std::exception& error) { lv_label_set_text(detail_, error.what()); }
    worker_ = std::thread([this, request, emulate, qemu_bundle, qemu_trace_viewer, trace_port] {
        try {
            if (request.upload) {
                while (!monitor_done_) {
                    if (cancel_) throw std::runtime_error("Operation cancelled.");
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
            std::filesystem::create_directories(log_path_.parent_path());
            std::ofstream log(log_path_, std::ios::binary | std::ios::trunc);
            if (!log) throw std::runtime_error("Cannot create the build log: " + log_path_.u8string());
            const auto output = [&](const std::string& chunk) {
                log << chunk;
                log.flush();
                std::lock_guard<std::mutex> lock(mutex_);
                pending_output_ += chunk;
                if (pending_output_.size() > 262144) pending_output_.erase(0, pending_output_.size() - 262144);
            };
            auto commands = emulate ? plan_qemu_build(request, qemu_bundle) : plan_build(request);
            if (emulate) commands.push_back(plan_qemu(request, qemu_bundle,
                qemu_viewer_executable_, qemu_viewer_headless_, qemu_input_script_, qemu_screenshot_, qemu_trace_viewer, trace_port));
            {
                std::lock_guard<std::mutex> lock(mutex_);
                build_steps_ = commands.size();
            }
            for (size_t i = 0; i < commands.size(); ++i) {
                if (cancel_) throw std::runtime_error("Operation cancelled.");
                const auto& command = commands[i];
                std::ostringstream description;
                description << "\n> " << std::quoted(command.executable.u8string());
                for (const auto& argument : command.arguments) description << ' ' << std::quoted(argument);
                description << "\n";
                output(description.str());
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    build_step_ = i + 1;
                    qemu_running_ = emulate && i + 1 == commands.size();
                }
                auto child = command;
                child.environment["PYTHONUNBUFFERED"] = "1";
                child.environment["NO_COLOR"] = "1";
                child.environment["IDF_NOCOLOR"] = "1";
                const auto result = run_process(child, output, &cancel_);
                if (result.cancelled) throw std::runtime_error("Operation cancelled.");
                if (result.exit_code != 0)
                    throw std::runtime_error("Tool exited with code " + std::to_string(result.exit_code) + ". See Output for details.");
            }
            output(emulate ? "\nQEMU exited successfully.\n" : request.upload ? "\nUpload completed successfully.\n" : "\nBuild completed successfully.\n");
        } catch (const std::exception& error) {
            std::ofstream failure_log(log_path_, std::ios::binary | std::ios::app);
            if (failure_log) failure_log << '\n' << error.what() << '\n';
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = error.what();
            pending_output_ += "\n" + error_ + "\n";
        }
        std::lock_guard<std::mutex> lock(mutex_);
        worker_done_ = true;
    });
}

void ProjectCreatorUI::poll_build() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!pending_output_.empty()) {
        log_text_ += pending_output_;
        pending_output_.clear();
        if (action_ == Action::Qemu && !qemu_trace_port_) {
            std::smatch trace_endpoint;
            if (std::regex_search(log_text_, trace_endpoint, std::regex("ESPOS_QEMU_TRACE_PORT=([0-9]{1,5})\\r?\\n"))) {
                const auto port = std::stoul(trace_endpoint[1]);
                if (port && port <= 65535) {
                    qemu_trace_port_ = static_cast<unsigned>(port);
                    const auto hint = "Live QEMU trace: 127.0.0.1:" + std::to_string(qemu_trace_port_) +
                        ". Open ESPOS Trace to attach or reconnect while the application runs.";
                    lv_label_set_text(trace_status_, hint.c_str());
                    update_actions();
                }
            }
        }
        if (log_text_.size() > 196608) {
            log_text_.erase(0, log_text_.size() - 196608);
            const auto line = log_text_.find('\n');
            if (line != std::string::npos) log_text_.erase(0, line + 1);
        }
        std::replace(log_text_.begin(), log_text_.end(), '\r', '\n');
        lv_label_set_text(log_label_, log_text_.c_str());
        lv_obj_update_layout(log_panel_);
        lv_obj_scroll_to_y(log_panel_, LV_COORD_MAX, LV_ANIM_OFF);
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - build_started_).count();
    std::string state = action_ == Action::Qemu ? qemu_running_ ? "QEMU running" : "Building for QEMU" :
        action_ == Action::Upload ? "Building / uploading" : "Building";
    if (!qemu_running_) state += " with ESP-IDF";
    state += " - " + std::to_string(elapsed) + "s";
    lv_label_set_text(status_, state.c_str());
    const auto stage = "Step " + std::to_string(build_step_) + " of " + std::to_string(build_steps_) + " | " + log_path_.u8string();
    lv_label_set_text(detail_, stage.c_str());
    if (build_steps_) lv_bar_set_value(bar_, static_cast<int>(100 * (build_step_ ? build_step_ - 1 : 0) / build_steps_), LV_ANIM_OFF);
    if (!worker_done_) return;
    busy_ = false;
    qemu_running_ = false;
    qemu_trace_port_ = 0;
    finished_ = true;
    succeeded_ = error_.empty() && !cancel_;
    if (!succeeded_ && error_.empty()) error_ = "Operation cancelled.";
    set_editable(true);
    lv_label_set_text(status_, succeeded_ ? action_ == Action::Qemu ? "QEMU exited" :
        action_ == Action::Upload ? "Upload complete" : "Build complete" : "Operation stopped");
    color(status_, succeeded_ ? 0x18744a : 0xae482c);
    lv_label_set_text(detail_, succeeded_ ? ("Log: " + log_path_.u8string()).c_str() : error_.c_str());
    if (succeeded_) lv_bar_set_value(bar_, 100, LV_ANIM_OFF);
    update_preview();
    if (action_ == Action::Upload && succeeded_ && upload_monitor_options_) {
        // Use the exact upload port and baud even while USB enumeration still
        // reports the board missing. The monitor worker retries without
        // blocking LVGL or selecting an unrelated serial device.
        poll_monitor(); // Reap the pre-upload session even if it ended during this UI poll.
        start_monitor(*upload_monitor_options_, true);
    }
    upload_monitor_options_.reset();
}

void ProjectCreatorUI::build_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->begin_build(false);
}
void ProjectCreatorUI::upload_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->begin_build(true);
}
void ProjectCreatorUI::qemu_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->begin_build(false, true);
}
void ProjectCreatorUI::cancel_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->cancel_operation();
}
void ProjectCreatorUI::ports_refresh_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->refresh_ports();
}
void ProjectCreatorUI::port_changed(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    const auto selected = lv_dropdown_get_selected(self->port_dropdown_);
    if (!selected) self->preferred_port_.clear();
    else if (selected <= self->ports_.size()) self->preferred_port_ = self->ports_[selected - 1].device;
    self->update_actions();
}
void ProjectCreatorUI::tools_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->open_tools();
}

void ProjectCreatorUI::open_tools() {
    close_folder_picker();
    picker_group_ = lv_group_create();
    lv_group_set_default(picker_group_);
    for (auto input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_KEYPAD || lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER)
            lv_indev_set_group(input, picker_group_);
    picker_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(picker_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(picker_, lv_color_hex(0x12283e), 0);
    lv_obj_set_style_bg_opa(picker_, LV_OPA_50, 0);
    lv_obj_set_style_border_width(picker_, 0, 0);
    lv_obj_set_style_radius(picker_, 0, 0);
    lv_obj_set_scrollable(picker_, false);
    auto dialog = card(picker_);
    lv_obj_set_size(dialog, LV_PCT(85), LV_PCT(85));
    lv_obj_center(dialog);
    text(dialog, "Build tools", &lv_font_montserrat_20);
    auto explanation = text(dialog, "Detected paths are shown below. Set an executable or SDK path for a custom installation.", &lv_font_montserrat_14);
    lv_obj_set_width(explanation, LV_PCT(100));
    tool_fields_.clear();
    const std::pair<const char*, std::filesystem::path> fields[] = {
        {"ESP-IDF 6.1 directory", tools_.idf_path},
        {"ESP-IDF Python executable", tools_.idf_python},
        {"CMake executable", tools_.cmake_executable},
    };
    for (const auto& field : fields) {
        text(dialog, field.first, &lv_font_montserrat_14);
        auto input = lv_textarea_create(dialog);
        lv_textarea_set_one_line(input, true);
        lv_obj_set_scrollbar_mode(input, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_pad_all(input, 8, 0);
        lv_textarea_set_text(input, field.second.u8string().c_str());
        lv_obj_set_size(input, LV_PCT(100), 42);
        tool_fields_.push_back(input);
    }
    auto actions = box(dialog, LV_FLEX_FLOW_ROW);
    primary(button(actions, "Save", tools_action, this));
    button(actions, "Auto-detect", tools_action, this);
    button(actions, "Cancel", tools_action, this);
    lv_group_focus_obj(tool_fields_.front());
}

void ProjectCreatorUI::tools_action(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto object = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const std::string action = lv_label_get_text(lv_obj_get_child(object, 0));
    if (action == "Cancel") { self->close_folder_picker(); return; }
    if (action == "Auto-detect") {
        const auto tools = discover_build_tools(self->options().source_root);
        const std::filesystem::path values[] = {tools.idf_path, tools.idf_python, tools.cmake_executable};
        for (size_t i = 0; i < std::size(values); ++i) lv_textarea_set_text(self->tool_fields_[i], values[i].u8string().c_str());
        return;
    }
    BuildTools configured;
    configured.idf_path = std::filesystem::u8path(lv_textarea_get_text(self->tool_fields_[0]));
    configured.idf_python = std::filesystem::u8path(lv_textarea_get_text(self->tool_fields_[1]));
    configured.cmake_executable = std::filesystem::u8path(lv_textarea_get_text(self->tool_fields_[2]));
    self->tools_ = discover_build_tools(self->options().source_root, configured);
    self->close_folder_picker();
    try { self->remember(); } catch (const std::exception& error) { lv_label_set_text(self->detail_, error.what()); }
    self->update_actions();
}

unsigned ProjectCreatorUI::selected_baud() const {
    if (!monitor_baud_) return preferred_baud_;
    const auto& rates = serial_baud_rates();
    const auto selected = lv_dropdown_get_selected(monitor_baud_);
    return selected < rates.size() ? rates[selected] : 115200;
}

void ProjectCreatorUI::show_monitor() { lv_tabview_set_active(tabs_, 2, LV_ANIM_OFF); }

void ProjectCreatorUI::update_monitor_actions() {
    if (!monitor_connect_) return;
    const bool uploading = busy_ && action_ == Action::Upload;
    const auto enable = [](lv_obj_t* object, bool enabled) {
        if (enabled) lv_obj_remove_state(object, LV_STATE_DISABLED);
        else lv_obj_add_state(object, LV_STATE_DISABLED);
    };
    enable(monitor_connect_, !monitor_active_ && !uploading && !selected_port().empty());
    enable(monitor_disconnect_, monitor_active_ && !monitor_stop_);
    enable(monitor_baud_, !monitor_active_ && !uploading);
}

void ProjectCreatorUI::connect_monitor() {
    if (monitor_active_ || (busy_ && action_ == Action::Upload)) return;
    const auto device = selected_port();
    if (device.empty()) {
        lv_label_set_text(monitor_status_, "Select a connected serial port above, then Connect.");
        color(monitor_status_, 0xae482c);
        return;
    }
    start_monitor(SerialMonitorOptions{device, selected_baud()});
}

void ProjectCreatorUI::start_monitor(const SerialMonitorOptions& settings, bool after_upload) {
    if (monitor_active_ || (busy_ && action_ == Action::Upload)) return;
    if (monitor_thread_.joinable()) monitor_thread_.join();
    {
        std::lock_guard<std::mutex> lock(monitor_mutex_);
        monitor_pending_.clear();
        monitor_error_.clear();
        monitor_retry_status_.clear();
        monitor_dropped_ = 0;
        monitor_connected_ = false;
    }
    monitor_stop_ = false;
    monitor_done_ = false;
    monitor_active_ = true;
    monitor_announced_ = false;
    monitor_disconnect_reason_.clear();
    monitor_connection_label_ = settings.device + " at " + std::to_string(settings.baud) + " baud";
    monitor_text_.reset_stream();
    lv_label_set_text(monitor_status_, ("Connecting to " + monitor_connection_label_ + "...").c_str());
    color(monitor_status_, muted);
    show_monitor();
    update_actions();
    try { remember(); } catch (const std::exception& error) { lv_label_set_text(monitor_status_, error.what()); }
    monitor_thread_ = std::thread([this, settings, after_upload] {
        try {
            const auto received = [this](const std::string& bytes) {
                std::lock_guard<std::mutex> lock(monitor_mutex_);
                // Drop whole incoming chunks rather than allowing a slow UI to
                // accumulate unbounded data. poll_monitor reports and recovers
                // the decoder after any gap in the byte stream.
                if (!monitor_dropped_ && monitor_pending_.size() + bytes.size() <= 262144) monitor_pending_ += bytes;
                else monitor_dropped_ += bytes.size();
            };
            const auto connected = [this] {
                std::lock_guard<std::mutex> lock(monitor_mutex_);
                if (!monitor_stop_) monitor_connected_ = true;
                monitor_retry_status_.clear();
            };
            if (after_upload) {
                monitor_serial_after_upload(settings, received, connected, [this](const std::string& error) {
                    std::lock_guard<std::mutex> lock(monitor_mutex_);
                    monitor_retry_status_ = "Waiting for " + monitor_connection_label_ +
                        " after upload (up to 15s; Disconnect to cancel).\n" + error;
                }, monitor_stop_);
            } else monitor_serial(settings, received, connected, monitor_stop_);
        } catch (const std::exception& error) {
            std::lock_guard<std::mutex> lock(monitor_mutex_);
            monitor_error_ = error.what();
        }
        // monitor_serial has returned and its native port handle is closed
        // before Upload is allowed to continue past this flag.
        monitor_done_ = true;
    });
}

void ProjectCreatorUI::disconnect_monitor(const std::string& reason) {
    if (!monitor_active_) return;
    monitor_disconnect_reason_ = reason;
    monitor_stop_ = true;
    lv_label_set_text(monitor_status_, "Disconnecting...");
    color(monitor_status_, muted);
    update_monitor_actions();
}

void ProjectCreatorUI::poll_monitor() {
    if (!monitor_active_) return;
    const bool done = monitor_done_;
    if (done && monitor_thread_.joinable()) monitor_thread_.join();
    std::string pending, error, retry_status;
    size_t dropped = 0;
    bool connected = false;
    {
        std::lock_guard<std::mutex> lock(monitor_mutex_);
        pending.swap(monitor_pending_);
        dropped = monitor_dropped_;
        monitor_dropped_ = 0;
        connected = monitor_connected_;
        error = monitor_error_;
        retry_status.swap(monitor_retry_status_);
    }
    bool changed = false;
    if (!retry_status.empty() && !connected && !done && !monitor_stop_) {
        lv_label_set_text(monitor_status_, retry_status.c_str());
        color(monitor_status_, muted);
    }
    if (connected && !monitor_announced_) {
        monitor_announced_ = true;
        monitor_text_.append("\n[Connected to " + monitor_connection_label_ + "]\n");
        if (!monitor_stop_) {
            lv_label_set_text(monitor_status_, ("Connected: " + monitor_connection_label_).c_str());
            color(monitor_status_, 0x18744a);
        }
        changed = true;
    }
    if (!pending.empty()) { monitor_text_.append(pending); changed = true; }
    if (dropped) {
        monitor_text_.reset_stream();
        monitor_text_.append("\n[Monitor skipped " + std::to_string(dropped) + " bytes while the display was busy]\n");
        changed = true;
    }
    if (done) {
        monitor_active_ = false;
        monitor_stop_ = true;
        monitor_text_.reset_stream();
        const auto message = !error.empty() ? error : !monitor_disconnect_reason_.empty() ?
                             monitor_disconnect_reason_ : "Serial connection closed.";
        monitor_text_.append("\n[" + message + "]\n");
        lv_label_set_text(monitor_status_, message.c_str());
        color(monitor_status_, error.empty() ? muted : 0xae482c);
        changed = true;
        update_actions();
    }
    if (changed) {
        lv_label_set_text(monitor_label_, monitor_text_.text().c_str());
        if (lv_obj_has_state(monitor_autoscroll_, LV_STATE_CHECKED)) {
            lv_obj_update_layout(monitor_panel_);
            lv_obj_scroll_to_y(monitor_panel_, LV_COORD_MAX, LV_ANIM_OFF);
        }
    }
}

void ProjectCreatorUI::monitor_connect_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->connect_monitor();
}
void ProjectCreatorUI::monitor_disconnect_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->disconnect_monitor();
}
void ProjectCreatorUI::monitor_clear_clicked(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    {
        std::lock_guard<std::mutex> lock(self->monitor_mutex_);
        self->monitor_pending_.clear();
        self->monitor_dropped_ = 0;
    }
    self->monitor_text_.clear();
    lv_label_set_text(self->monitor_label_, "");
}
void ProjectCreatorUI::monitor_baud_changed(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->preferred_baud_ = self->selected_baud();
}

void ProjectCreatorUI::verify_monitor_preview() {
    if (monitor_active_) throw std::runtime_error("Monitor preview verification requires a disconnected monitor");
    if (!lv_obj_has_state(monitor_disconnect_, LV_STATE_DISABLED))
        throw std::runtime_error("Disconnect must be disabled without a connection");
    if (selected_port().empty() && !lv_obj_has_state(monitor_connect_, LV_STATE_DISABLED))
        throw std::runtime_error("Connect must require a selected port");
    const auto original = lv_dropdown_get_selected(monitor_baud_);
    const auto& rates = serial_baud_rates();
    lv_dropdown_set_selected(monitor_baud_, static_cast<uint32_t>(rates.size() - 1));
    lv_obj_send_event(monitor_baud_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (selected_baud() != rates.back()) throw std::runtime_error("Baud rate selection did not update");
    lv_dropdown_set_selected(monitor_baud_, original);
    lv_obj_send_event(monitor_baud_, LV_EVENT_VALUE_CHANGED, nullptr);
    // Exercise upload/retry controls without opening a physical serial port.
    const auto saved_action = action_;
    const auto saved_busy = busy_;
    busy_ = true;
    action_ = Action::Upload;
    update_actions();
    if (!lv_obj_has_state(monitor_connect_, LV_STATE_DISABLED) ||
        !lv_obj_has_state(monitor_baud_, LV_STATE_DISABLED))
        throw std::runtime_error("Upload must prevent connecting or changing monitor baud");
    busy_ = false;
    monitor_active_ = true;
    monitor_stop_ = false;
    update_actions();
    if (lv_obj_has_state(monitor_disconnect_, LV_STATE_DISABLED) ||
        !lv_obj_has_state(monitor_connect_, LV_STATE_DISABLED) ||
        !lv_obj_has_state(monitor_baud_, LV_STATE_DISABLED) ||
        !lv_obj_has_state(port_dropdown_, LV_STATE_DISABLED))
        throw std::runtime_error("Reconnect must lock its port/baud and allow Disconnect");
    disconnect_monitor();
    if (!monitor_stop_ || !lv_obj_has_state(monitor_disconnect_, LV_STATE_DISABLED))
        throw std::runtime_error("Disconnect must cancel an automatic reconnect");
    monitor_active_ = false;
    monitor_disconnect_reason_.clear();
    busy_ = saved_busy;
    action_ = saved_action;
    update_actions();
    monitor_text_.clear();
    monitor_text_.append("\x1b[32mI (123) ESP-OS: minimal profile, one static application task\x1b[0m\r");
    monitor_text_.append("\nI (1123) ESP-OS: ESP_OS_READY: delayed application task is running\r\n");
    if (monitor_text_.text().find("ESP_OS_READY") == std::string::npos || monitor_text_.text().find('\x1b') != std::string::npos)
        throw std::runtime_error("Monitor text rendering did not handle the ESP-OS log fixture");
    lv_label_set_text(monitor_label_, monitor_text_.text().c_str());
    lv_label_set_text(monitor_status_, "Preview verification - no serial connection opened.");
    show_monitor();
}

void ProjectCreatorUI::changed(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    if (self->updating_fat_ || self->updating_lvgl_ || self->updating_network_) return;
    if (lv_event_get_target(event) == self->board_) {
        auto value = self->options();
        if (value.lvgl && value.lvgl_board == "automatic" && value.board == Board::CrowPanelP4) {
            value.lvgl_width = 1024; value.lvgl_height = 600;
            value.lvgl_buffer_lines = 16; value.lvgl_double_buffer = false;
            value.lvgl_draw_buffers_in_psram = false;
            value.lvgl_psram_mode = "automatic";
            self->set_lvgl_values(value);
        } else if (!detail::lvgl_psram_mode_selectable(value) && value.lvgl_psram_mode != "automatic") {
            value.lvgl_psram_mode = "automatic";
            self->set_lvgl_values(value);
        }
    }
    if (lv_event_get_target(event) == self->mqtt_password_) self->mqtt_password_edited_ = true;
    self->finished_ = self->succeeded_ = false;
    self->update_preview();
}
void ProjectCreatorUI::fat_enabled_changed(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    if (lv_obj_has_state(self->fat_enabled_, LV_STATE_CHECKED)) lv_obj_add_state(self->fat_filesystem_, LV_STATE_CHECKED);
    else lv_obj_remove_state(self->fat_filesystem_, LV_STATE_CHECKED);
    changed(event);
}
void ProjectCreatorUI::fat_load_clicked(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto value = self->options();
    try {
        if (!load_fat_configuration(value.output_parent / value.project_name, value))
            throw std::runtime_error("The selected project has no saved FAT settings.");
        self->set_fat_values(value);
    } catch (const std::exception& error) {
        lv_label_set_text(self->fat_status_, error.what());
        color(self->fat_status_, 0xae482c);
    }
}
void ProjectCreatorUI::browse_fat_content(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->choose_folder(self->fat_content_);
}
void ProjectCreatorUI::libraries_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->show_libraries();
}
void ProjectCreatorUI::generate_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->begin_generation();
}
void ProjectCreatorUI::browse_source(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->choose_folder(self->source_);
}
void ProjectCreatorUI::browse_output(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->choose_folder(self->output_);
}
void ProjectCreatorUI::textarea_focus(lv_event_t* event) {
    lv_textarea_set_cursor_pos(static_cast<lv_obj_t*>(lv_event_get_target(event)), LV_TEXTAREA_CURSOR_LAST);
}

void ProjectCreatorUI::choose_folder(lv_obj_t* target, bool files) {
    close_folder_picker();
    picker_files_ = files;
    picker_target_ = target;
    picker_directory_ = std::filesystem::u8path(lv_textarea_get_text(target));
    std::error_code error;
    if (files && std::filesystem::is_regular_file(picker_directory_, error))
        picker_directory_ = picker_directory_.parent_path();
    if (picker_directory_.empty() || !std::filesystem::is_directory(picker_directory_, error))
        picker_directory_ = std::filesystem::current_path(error);
    picker_group_ = lv_group_create();
    lv_group_set_default(picker_group_);
    for (auto input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_KEYPAD || lv_indev_get_type(input) == LV_INDEV_TYPE_ENCODER)
            lv_indev_set_group(input, picker_group_);
    picker_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(picker_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(picker_, lv_color_hex(0x12283e), 0);
    lv_obj_set_style_bg_opa(picker_, LV_OPA_50, 0);
    lv_obj_set_style_border_width(picker_, 0, 0);
    lv_obj_set_style_radius(picker_, 0, 0);
    lv_obj_set_scrollable(picker_, false);
    auto dialog = lv_obj_create(picker_);
    lv_obj_set_size(dialog, LV_PCT(85), LV_PCT(85));
    lv_obj_center(dialog);
    lv_obj_set_flex_flow(dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(dialog, 24, 0);
    lv_obj_set_style_pad_row(dialog, 12, 0);
    lv_obj_set_style_shadow_width(dialog, 40, 0);
    lv_obj_set_style_shadow_opa(dialog, LV_OPA_30, 0);
    text(dialog, files ? (target == mqtt_ca_ ? "Choose a PEM CA certificate" : "Choose a PNG logo") : "Choose a directory", &lv_font_montserrat_20);
    auto path_row = box(dialog, LV_FLEX_FLOW_ROW);
    picker_path_ = lv_textarea_create(path_row);
    lv_textarea_set_one_line(picker_path_, true);
    lv_obj_set_scrollbar_mode(picker_path_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(picker_path_, 8, 0);
    lv_obj_set_size(picker_path_, 0, 42);
    lv_obj_set_flex_grow(picker_path_, 1);
    lv_group_add_obj(picker_group_, picker_path_);
    button(path_row, "Go", folder_action, this);
    button(path_row, "Up", folder_action, this);
    picker_list_ = lv_list_create(dialog);
    lv_obj_set_size(picker_list_, LV_PCT(100), 0);
    lv_obj_set_flex_grow(picker_list_, 1);
    picker_error_ = text(dialog, "", &lv_font_montserrat_14);
    lv_obj_set_width(picker_error_, LV_PCT(100));
    color(picker_error_, 0xae482c);
    auto actions = box(dialog, LV_FLEX_FLOW_ROW);
    if (!files) button(actions, "Use this directory", folder_action, this);
    button(actions, "Cancel", folder_action, this);
    refresh_folders();
    lv_group_focus_obj(picker_path_);
}

void ProjectCreatorUI::refresh_folders() {
    lv_obj_clean(picker_list_);
    picker_entries_.clear();
    lv_textarea_set_text(picker_path_, picker_directory_.u8string().c_str());
    lv_label_set_text(picker_error_, "");
    std::error_code error;
    for (std::filesystem::directory_iterator it(picker_directory_, std::filesystem::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
        std::error_code type_error;
        bool include = it->is_directory(type_error);
        if (picker_files_ && !include && it->is_regular_file(type_error)) {
            auto extension = it->path().extension().u8string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            include = picker_target_ == mqtt_ca_ ? (extension == ".pem" || extension == ".crt" || extension == ".cer") : extension == ".png";
        }
        if (include) picker_entries_.push_back(it->path());
    }
    if (error) lv_label_set_text(picker_error_, error.message().c_str());
    std::sort(picker_entries_.begin(), picker_entries_.end());
    for (size_t i = 0; i < picker_entries_.size(); ++i) {
        std::error_code entry_error;
        const auto icon = std::filesystem::is_directory(picker_entries_[i], entry_error) ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_IMAGE;
        auto item = lv_list_add_button(picker_list_, icon, picker_entries_[i].filename().u8string().c_str());
        lv_obj_set_user_data(item, reinterpret_cast<void*>(i));
        lv_obj_add_event_cb(item, folder_selected, LV_EVENT_CLICKED, this);
    }
}

void ProjectCreatorUI::close_folder_picker() {
    if (picker_) lv_obj_delete(picker_);
    if (picker_group_) {
        for (auto input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
            if (lv_indev_get_group(input) == picker_group_) lv_indev_set_group(input, input_group_);
        lv_group_set_default(input_group_);
        lv_group_delete(picker_group_);
        picker_group_ = nullptr;
    }
    picker_ = picker_target_ = nullptr;
    picker_files_ = false;
    picker_entries_.clear();
    tool_fields_.clear();
}

void ProjectCreatorUI::folder_action(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto object = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const std::string action = lv_label_get_text(lv_obj_get_child(object, 0));
    if (action == "Cancel") { self->close_folder_picker(); return; }
    if (action == "Up") {
        if (self->picker_directory_.has_parent_path()) self->picker_directory_ = self->picker_directory_.parent_path();
        self->refresh_folders();
        return;
    }
    auto path = std::filesystem::u8path(lv_textarea_get_text(self->picker_path_));
    std::error_code error;
    if (self->picker_files_ && std::filesystem::is_regular_file(path, error)) {
        auto extension = path.extension().u8string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool certificate = self->picker_target_ == self->mqtt_ca_;
        if (certificate ? (extension != ".pem" && extension != ".crt" && extension != ".cer") : extension != ".png") {
            lv_label_set_text(self->picker_error_, certificate ? "Select a PEM certificate (.pem, .crt or .cer)." : "Select a PNG logo."); return;
        }
        lv_textarea_set_text(self->picker_target_, std::filesystem::absolute(path).u8string().c_str());
        self->close_folder_picker(); self->update_preview(); return;
    }
    if (!std::filesystem::is_directory(path, error)) {
        lv_label_set_text(self->picker_error_, "Enter an existing directory. You can also type a new destination in the main form.");
        return;
    }
    self->picker_directory_ = std::filesystem::absolute(path, error);
    if (action == "Go") self->refresh_folders();
    else {
        lv_textarea_set_text(self->picker_target_, self->picker_directory_.u8string().c_str());
        self->close_folder_picker();
        self->update_preview();
    }
}

void ProjectCreatorUI::folder_selected(lv_event_t* event) {
    auto self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    const auto index = reinterpret_cast<size_t>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(event))));
    if (index < self->picker_entries_.size()) {
        std::error_code error;
        if (self->picker_files_ && std::filesystem::is_regular_file(self->picker_entries_[index], error)) {
            lv_textarea_set_text(self->picker_target_, self->picker_entries_[index].u8string().c_str());
            self->close_folder_picker(); self->update_preview(); return;
        }
        self->picker_directory_ = self->picker_entries_[index];
        self->refresh_folders();
    }
}
}

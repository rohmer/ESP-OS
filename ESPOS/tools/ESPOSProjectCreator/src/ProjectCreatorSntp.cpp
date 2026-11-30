#include "ProjectCreatorUI.h"
#include "MqttConfiguration.h"
#include "ServiceConfiguration.h"
#include <algorithm>
#include <stdexcept>

namespace espos::creator {
namespace {
lv_obj_t* caption(lv_obj_t* parent, const char* value, const lv_font_t* font = &lv_font_montserrat_14) {
    auto* object = lv_label_create(parent);
    lv_label_set_text(object, value);
    lv_obj_set_width(object, LV_PCT(100));
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(0x17283e), 0);
    return object;
}
void checked(lv_obj_t* object, bool value) {
    if (value) lv_obj_add_state(object, LV_STATE_CHECKED);
    else lv_obj_remove_state(object, LV_STATE_CHECKED);
}
lv_obj_t* group(lv_obj_t* parent, lv_flex_flow_t flow, int padding = 0) {
    auto* object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_size(object, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(object, flow);
    lv_obj_set_style_pad_all(object, padding, 0);
    lv_obj_set_style_pad_row(object, 10, 0);
    lv_obj_set_style_pad_column(object, 16, 0);
    lv_obj_set_scrollable(object, false);
    return object;
}
void note(lv_obj_t* parent, const char* value) {
    auto* object = caption(parent, value);
    lv_obj_set_style_text_color(object, lv_color_hex(0x60748a), 0);
    lv_obj_set_style_text_line_space(object, 3, 0);
}
}

void ProjectCreatorUI::build_sntp() {
    auto* tab = lv_tabview_add_tab(tabs_, "Time");
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(tab, 16, 0);
    lv_obj_set_style_pad_row(tab, 16, 0);
    lv_obj_set_style_bg_color(tab, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
    auto* heading = group(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(heading, 6, 0);
    caption(heading, "Time synchronization", &lv_font_montserrat_20);
    note(heading, "Keep the device's UTC clock current with SNTP.");
    const auto checkbox = [&](lv_obj_t* parent, const char* title, bool enabled, lv_event_cb_t callback) {
        auto* object = lv_checkbox_create(parent);
        lv_obj_set_style_text_font(object, &lv_font_montserrat_14, 0);
        lv_checkbox_set_text(object, title);
        checked(object, enabled);
        lv_obj_add_event_cb(object, callback, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object);
        return object;
    };
    auto* enabled = group(tab, LV_FLEX_FLOW_COLUMN, 14);
    lv_obj_set_style_bg_color(enabled, lv_color_hex(0xf4f8fb), 0);
    lv_obj_set_style_bg_opa(enabled, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(enabled, 1, 0);
    lv_obj_set_style_border_color(enabled, lv_color_hex(0xdce5ee), 0);
    lv_obj_set_style_radius(enabled, 10, 0);
    sntp_enabled_ = checkbox(enabled, "Enable SNTP time synchronization", initial_.sntp, sntp_enabled_changed);
    auto* connection = group(tab, LV_FLEX_FLOW_ROW);
    auto* server = group(connection, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(server, 0); lv_obj_set_flex_grow(server, 3);
    auto* timeout = group(connection, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(timeout, 0); lv_obj_set_flex_grow(timeout, 1);
    caption(server, "Time server");
    sntp_server_ = lv_textarea_create(server);
    lv_textarea_set_one_line(sntp_server_, true);
    lv_textarea_set_max_length(sntp_server_, 253);
    lv_textarea_set_text(sntp_server_, initial_.sntp_server.c_str());
    lv_textarea_set_placeholder_text(sntp_server_, "pool.ntp.org");
    lv_obj_set_size(sntp_server_, LV_PCT(100), 42);
    note(server, "Hostname or IPv4 address, without a URL or port.");
    caption(timeout, "Timeout (ms)");
    sntp_timeout_ = lv_textarea_create(timeout);
    lv_textarea_set_one_line(sntp_timeout_, true);
    lv_textarea_set_max_length(sntp_timeout_, 6);
    lv_textarea_set_accepted_chars(sntp_timeout_, "0123456789");
    lv_textarea_set_text(sntp_timeout_, std::to_string(initial_.sntp_timeout_ms).c_str());
    lv_obj_set_size(sntp_timeout_, LV_PCT(100), 42);
    note(timeout, "1,000-120,000 ms");
    for (auto* field : {sntp_server_, sntp_timeout_}) {
        lv_obj_set_style_pad_all(field, 8, 0);
        lv_obj_set_scrollbar_mode(field, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_text_font(field, &lv_font_montserrat_14, 0);
        lv_obj_set_style_radius(field, 7, 0);
        lv_obj_set_style_border_color(field, lv_color_hex(0xd5dfeb), 0);
        lv_obj_set_style_border_color(field, lv_color_hex(0x087f8c), LV_STATE_FOCUSED);
        lv_obj_add_event_cb(field, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(field, textarea_focus, LV_EVENT_FOCUSED, this);
        lv_group_add_obj(input_group_, field); controls_.push_back(field);
    }
    auto* schedule = group(tab, LV_FLEX_FLOW_COLUMN);
    caption(schedule, "Sync schedule", &lv_font_montserrat_16);
    auto* schedule_options = group(schedule, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(schedule_options, 28, 0);
    sntp_startup_ = checkbox(schedule_options, "Sync during startup", initial_.sntp_sync_on_startup, changed);
    sntp_daily_ = checkbox(schedule_options, "Resync every 24 hours", initial_.sntp_daily_sync, changed);
    note(schedule,
        "Automatic sync includes Wi-Fi. Boot continues if the server is unavailable, with retries in the background. "
        "Clear both options for manual use with application-managed networking.");
    auto* buttons = group(tab, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(buttons, 8, 0);
    const auto action = [&](const char* title, lv_event_cb_t callback) {
        auto* object = lv_button_create(buttons);
        lv_obj_set_size(object, LV_SIZE_CONTENT, 38);
        lv_obj_set_style_bg_color(object, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_bg_color(object, lv_color_hex(0xf1f7f8), LV_STATE_PRESSED);
        lv_obj_set_style_border_width(object, 1, 0);
        lv_obj_set_style_border_color(object, lv_color_hex(0xd0dce5), 0);
        lv_obj_set_style_radius(object, 7, 0);
        lv_obj_set_style_shadow_width(object, 0, 0);
        auto* label = lv_label_create(object); lv_label_set_text(label, title);
        lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0x17283e), 0); lv_obj_center(label);
        lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object);
    };
    action("Restore defaults", sntp_defaults_clicked);
    action("Load project settings", sntp_load_clicked);
    sntp_status_ = caption(tab, "");
}

void ProjectCreatorUI::set_sntp_values(const Options& value) {
    updating_sntp_ = true;
    checked(sntp_, value.sntp); checked(sntp_enabled_, value.sntp);
    checked(sntp_startup_, value.sntp_sync_on_startup); checked(sntp_daily_, value.sntp_daily_sync);
    lv_textarea_set_text(sntp_server_, value.sntp_server.c_str());
    lv_textarea_set_text(sntp_timeout_, std::to_string(value.sntp_timeout_ms).c_str());
    updating_sntp_ = false;
}

void ProjectCreatorUI::update_sntp() {
    if (!sntp_status_ || updating_sntp_) return;
    const auto value = options();
    checked(sntp_enabled_, value.sntp);
    const bool required = detail::mqtt_sync_required(value) || detail::services_need_time(value);
    for (auto* field : {sntp_, sntp_enabled_}) {
        if (!busy_ && !required) lv_obj_remove_state(field, LV_STATE_DISABLED); else lv_obj_add_state(field, LV_STATE_DISABLED);
    }
    for (auto* field : {sntp_server_, sntp_startup_, sntp_daily_, sntp_timeout_}) {
        if (!busy_ && value.sntp && !(required && field == sntp_startup_)) lv_obj_remove_state(field, LV_STATE_DISABLED);
        else lv_obj_add_state(field, LV_STATE_DISABLED);
    }
    const auto problem = validate_sntp_configuration(value);
    const auto* state = !value.sntp ? "SNTP is disabled. Existing coreSNTP remains a separate protocol-only library." :
        !value.sntp_sync_on_startup && !value.sntp_daily_sync ?
        "Library-only mode: the application starts SNTP and supplies its network connection." :
        "Generate or regenerate to apply these settings. The boot screen reports time-sync startup progress.";
    lv_label_set_text(sntp_status_, problem.empty() ? state : problem.c_str());
    lv_obj_set_style_text_color(sntp_status_, lv_color_hex(problem.empty() ? 0x60748a : 0xae482c), 0);
}

void ProjectCreatorUI::show_sntp() { lv_tabview_set_active(tabs_, 8, LV_ANIM_OFF); }
void ProjectCreatorUI::sntp_open_clicked(lv_event_t* event) {
    static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->show_sntp();
}
void ProjectCreatorUI::sntp_enabled_changed(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    if (self->updating_sntp_) return;
    checked(self->sntp_, lv_obj_has_state(self->sntp_enabled_, LV_STATE_CHECKED));
    changed(event);
}
void ProjectCreatorUI::sntp_defaults_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->set_sntp_values(Options{}); self->update_preview();
}
void ProjectCreatorUI::sntp_load_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto value = self->options();
    if (load_sntp_configuration(value.output_parent / value.project_name, value)) {
        self->set_sntp_values(value); self->update_preview();
    } else {
        lv_label_set_text(self->sntp_status_, "No valid SNTP settings were found in the selected project.");
        lv_obj_set_style_text_color(self->sntp_status_, lv_color_hex(0xae482c), 0);
    }
}

void ProjectCreatorUI::verify_sntp_interactions() {
    const auto original = options();
    auto independent = original; independent.mqtt_auto_start = false; set_mqtt_values(independent);
    const bool previous_finished = finished_, previous_succeeded = succeeded_;
    const auto tab = lv_tabview_get_tab_active(tabs_);
    const auto board_index = lv_dropdown_get_selected(board_);
    const auto profile_index = lv_dropdown_get_selected(profile_);
    const auto select_board = [&](Board board) {
        const auto& targets = supported_targets();
        const auto entry = std::find_if(targets.begin(), targets.end(), [&](const auto& target) { return target.board == board; });
        lv_dropdown_set_selected(board_, static_cast<std::uint32_t>(entry - targets.begin()));
    };
    lv_obj_send_event(sntp_open_, LV_EVENT_CLICKED, nullptr);
    if (lv_tabview_get_tab_active(tabs_) != 8) throw std::runtime_error("Time settings button did not open its tab");
    select_board(Board::GenericS3); lv_dropdown_set_selected(profile_, 0);
    auto test = original; test.sntp = true; test.sntp_sync_on_startup = test.sntp_daily_sync = true;
    test.sntp_server = "pool.ntp.org"; test.sntp_timeout_ms = 15000;
    checked(wifi_, false); set_sntp_values(test); update_preview();
    if (!options().sntp || !options().wifi || !options().task_scheduler || !options().grasp ||
        !lv_obj_has_state(task_scheduler_, LV_STATE_DISABLED) || !lv_obj_has_state(wifi_, LV_STATE_DISABLED))
        throw std::runtime_error("SNTP did not include its worker/network dependencies");
    finished_ = succeeded_ = true;
    checked(sntp_enabled_, false); lv_obj_send_event(sntp_enabled_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().sntp || !lv_obj_has_state(sntp_server_, LV_STATE_DISABLED))
        throw std::runtime_error("Time and library SNTP selections did not stay synchronized");
    if (finished_ || succeeded_)
        throw std::runtime_error("Changing Time settings did not clear the prior generation result");
    checked(sntp_, true); lv_obj_send_event(sntp_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (!lv_obj_has_state(sntp_enabled_, LV_STATE_CHECKED)) throw std::runtime_error("Library SNTP selection did not update Time");
    lv_textarea_set_text(sntp_server_, "https://invalid.example/"); update_preview();
    if (validate_sntp_configuration(options()).empty()) throw std::runtime_error("An SNTP URL was accepted as a server");
    lv_textarea_set_text(sntp_server_, "time.example.org");
    checked(sntp_startup_, false); checked(sntp_daily_, false);
    select_board(Board::GenericH2); update_preview();
    if (!validate_sntp_configuration(options()).empty() || options().wifi)
        throw std::runtime_error("Library-only SNTP must work without Wi-Fi");
    lv_textarea_set_text(sntp_timeout_, "999"); update_preview();
    if (validate_sntp_configuration(options()).empty()) throw std::runtime_error("Invalid SNTP timeout was accepted");
    lv_dropdown_set_selected(board_, board_index); lv_dropdown_set_selected(profile_, profile_index);
    set_mqtt_values(original); set_sntp_values(original); checked(wifi_, original.wifi); checked(lvgl_, original.lvgl);
    checked(task_scheduler_, original.task_scheduler); checked(grasp_, original.grasp); update_preview();
    lv_tabview_set_active(tabs_, tab, LV_ANIM_OFF);
    const auto restored = options();
    if (restored.sntp != original.sntp || restored.sntp_server != original.sntp_server ||
        restored.sntp_timeout_ms != original.sntp_timeout_ms || restored.wifi != original.wifi ||
        restored.lvgl != original.lvgl || restored.profile != original.profile || restored.board != original.board)
        throw std::runtime_error("SNTP interaction checks did not restore the requested settings");
    finished_ = previous_finished; succeeded_ = previous_succeeded;
}
} // namespace espos::creator

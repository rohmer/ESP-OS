#include "ProjectCreatorUI.h"
#include "MqttConfiguration.h"
#include <charconv>
#include <stdexcept>
#include <fstream>
namespace espos::creator {
namespace {
void checked(lv_obj_t* field, bool value) { if (value) lv_obj_add_state(field, LV_STATE_CHECKED); else lv_obj_remove_state(field, LV_STATE_CHECKED); }
unsigned number(lv_obj_t* field) {
    const std::string text = lv_textarea_get_text(field); unsigned value = 0;
    const auto parsed = std::from_chars(text.data(), text.data()+text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data()+text.size() ? value : ~0u;
}
}
void ProjectCreatorUI::set_mqtt_values(const Options& o) {
    updating_network_ = true;
    checked(mqtt_, o.mqtt || o.mqtt_agent); checked(mqtt_agent_, o.mqtt_agent);
    checked(mqtt_auto_start_, o.mqtt_auto_start); checked(mqtt_tls_, o.mqtt_tls); checked(mqtt_sync_time_, o.mqtt_sync_time);
    checked(mqtt_plaintext_, o.mqtt_allow_plaintext_credentials);
    for (std::size_t i = 0; i < mqtt_texts_.size(); ++i) lv_textarea_set_text(mqtt_texts_[i], (o.*detail::mqtt_texts[i].member).c_str());
    for (std::size_t i = 0; i < mqtt_numbers_.size(); ++i) lv_textarea_set_text(mqtt_numbers_[i], std::to_string(o.*detail::mqtt_numbers[i].member).c_str());
    lv_textarea_set_text(mqtt_ca_, o.mqtt_ca_certificate.u8string().c_str());
    lv_textarea_set_text(mqtt_password_, o.mqtt_password.c_str());
    mqtt_password_edited_ = o.mqtt_password_provided; mqtt_previous_tls_ = o.mqtt_tls;
    updating_network_ = false;
}
void ProjectCreatorUI::read_mqtt_values(Options& o) const {
    o.mqtt_auto_start = lv_obj_has_state(mqtt_auto_start_, LV_STATE_CHECKED); o.mqtt_tls = lv_obj_has_state(mqtt_tls_, LV_STATE_CHECKED);
    o.mqtt_sync_time = lv_obj_has_state(mqtt_sync_time_, LV_STATE_CHECKED);
    o.mqtt_allow_plaintext_credentials = lv_obj_has_state(mqtt_plaintext_, LV_STATE_CHECKED);
    for (std::size_t i = 0; i < mqtt_texts_.size(); ++i) o.*detail::mqtt_texts[i].member = lv_textarea_get_text(mqtt_texts_[i]);
    for (std::size_t i = 0; i < mqtt_numbers_.size(); ++i) o.*detail::mqtt_numbers[i].member = number(mqtt_numbers_[i]);
    o.mqtt_ca_certificate = std::filesystem::u8path(lv_textarea_get_text(mqtt_ca_));
    o.mqtt_password = lv_textarea_get_text(mqtt_password_); o.mqtt_password_provided = mqtt_password_edited_;
}
void ProjectCreatorUI::update_mqtt() {
    if (!mqtt_status_ || updating_network_) return;
    const auto o = options(); const bool included = o.mqtt || o.mqtt_agent;
    const auto enable = [&](lv_obj_t* field, bool enabled) { if (!busy_ && enabled) lv_obj_remove_state(field, LV_STATE_DISABLED); else lv_obj_add_state(field, LV_STATE_DISABLED); };
    enable(mqtt_auto_start_, o.mqtt_agent);
    for (auto* field : mqtt_texts_) enable(field, included);
    for (auto* field : mqtt_numbers_) enable(field, included);
    enable(mqtt_password_, included); enable(mqtt_tls_, included); enable(mqtt_ca_, included && o.mqtt_tls);
    enable(mqtt_ca_browse_, included && o.mqtt_tls); enable(mqtt_sync_time_, included && o.mqtt_tls);
    enable(mqtt_plaintext_, included && !o.mqtt_tls);
    const auto problem = validate_mqtt_configuration(o);
    const char* state = !o.mqtt_agent ? "Select MQTTAgent in Libraries to enable automatic startup. MQTT alone remains caller-started." :
        !o.mqtt_auto_start ? "Caller-started mode: application code owns the connection and Agent lifecycle." :
        o.mqtt_tls && !o.mqtt_sync_time ? "Automatic TLS waits for a valid UTC clock supplied by your application or RTC." :
        "Generate or regenerate to apply the connection settings. Password changes stay inside the selected project.";
    lv_label_set_text(mqtt_status_, problem.empty() ? state : problem.c_str());
    lv_obj_set_style_text_color(mqtt_status_, lv_color_hex(problem.empty() ? 0x60748a : 0xae482c), 0);
}
void ProjectCreatorUI::mqtt_tls_changed(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event)); if (self->updating_network_) return;
    const bool tls = lv_obj_has_state(self->mqtt_tls_, LV_STATE_CHECKED);
    if (tls != self->mqtt_previous_tls_ && number(self->mqtt_numbers_[0]) == (self->mqtt_previous_tls_ ? 8883u : 1883u)) {
        self->updating_network_ = true;
        lv_textarea_set_text(self->mqtt_numbers_[0], tls ? "8883" : "1883"); self->updating_network_ = false;
    }
    self->mqtt_previous_tls_ = tls; changed(event);
}
void ProjectCreatorUI::browse_mqtt_ca(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event)); self->choose_folder(self->mqtt_ca_, true);
}
void ProjectCreatorUI::show_mqtt() {
    show_network_services(); lv_tabview_set_active(network_pages_, 0, LV_ANIM_OFF);
}
void ProjectCreatorUI::verify_mqtt_secret_regeneration(unsigned stage) {
    const auto o = options();
    const auto path = o.output_parent / o.project_name / detail::mqtt_secret_path;
    if (o.mqtt_password_provided || mqtt_password_edited_)
        throw std::runtime_error("A successfully committed password remained marked as an unsaved edit");
    constexpr const char* rotated = "ui-fixture-external-rotation";
    if (stage == 0) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc); file << rotated; file.close();
        if (!file) throw std::runtime_error("Cannot prepare private credential rotation fixture");
        lv_textarea_set_text(mqtt_numbers_[3], std::to_string(o.mqtt_retry_seconds == 3600 ? 1 : o.mqtt_retry_seconds + 1).c_str());
        begin_generation();
    } else if (detail::read_mqtt_password_file(path) != rotated) {
        throw std::runtime_error("Unrelated UI regeneration overwrote an externally rotated password");
    }
}
void ProjectCreatorUI::verify_mqtt_interactions() {
    const auto original = options(); const auto tab = lv_tabview_get_tab_active(tabs_);
    const auto page = lv_tabview_get_tab_active(network_pages_);
    auto test = original; test.mqtt = test.mqtt_agent = true; test.mqtt_auto_start = false;
    test.mqtt_broker = "broker.example.test"; test.mqtt_client_id = "kitchen"; test.mqtt_username = "device";
    test.mqtt_password = "UI-redaction-test-only"; test.mqtt_password_provided = true; test.mqtt_port = 8883; test.mqtt_tls = true;
    set_mqtt_values(test); show_mqtt(); update_preview();
    if (!lv_textarea_get_password_mode(mqtt_password_) || lv_textarea_get_password_show_time(mqtt_password_) != 0)
        throw std::runtime_error("MQTT password must stay masked, including the last typed character");
    checked(mqtt_tls_, false); lv_obj_send_event(mqtt_tls_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().mqtt_port != 1883) throw std::runtime_error("TLS checkbox did not select the default plaintext port");
    checked(mqtt_tls_, true); lv_obj_send_event(mqtt_tls_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().mqtt_port != 8883) throw std::runtime_error("TLS checkbox did not restore the default secure port");
    lv_textarea_set_text(mqtt_numbers_[0], "9443"); checked(mqtt_tls_, false); lv_obj_send_event(mqtt_tls_, LV_EVENT_VALUE_CHANGED, nullptr);
    if (options().mqtt_port != 9443) throw std::runtime_error("TLS checkbox overwrote a custom broker port");
    test.mqtt_auto_start = true; test.mqtt_tls = false; test.mqtt_port = 1883; test.mqtt_allow_plaintext_credentials = true;
    set_mqtt_values(test); update_preview();
    if (target_info(test.board).wifi && !options().wifi) throw std::runtime_error("Automatic MQTTAgent must include Wi-Fi");
    if (options().mqtt_password != test.mqtt_password || !options().mqtt_password_provided)
        throw std::runtime_error("MQTT password input did not reach the project-local secret workflow");
    checked(mqtt_plaintext_, false); update_preview();
    if (validate_mqtt_configuration(options()).empty()) throw std::runtime_error("Plaintext credentials were accepted without explicit permission");
    set_mqtt_values(original); set_sntp_values(original);
    checked(wifi_, original.wifi); checked(task_scheduler_, original.task_scheduler); checked(grasp_, original.grasp); update_preview();
    lv_tabview_set_active(network_pages_, page, LV_ANIM_OFF); lv_tabview_set_active(tabs_, tab, LV_ANIM_OFF);
    if (!detail::same_mqtt_configuration(options(), original) || options().mqtt_password != original.mqtt_password ||
        options().mqtt_password_provided != original.mqtt_password_provided)
        throw std::runtime_error("MQTT UI verification did not restore the requested settings");
}
}

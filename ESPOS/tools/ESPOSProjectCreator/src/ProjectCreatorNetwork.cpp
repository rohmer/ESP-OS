#include "ProjectCreatorUI.h"
#include "NetworkServicesConfiguration.h"
#include "MqttConfiguration.h"
#include <charconv>
#include <stdexcept>
namespace espos::creator {
namespace {
void checked(lv_obj_t* field, bool value) {
    if (value) lv_obj_add_state(field, LV_STATE_CHECKED); else lv_obj_remove_state(field, LV_STATE_CHECKED);
}
lv_obj_t* group(lv_obj_t* parent, lv_flex_flow_t flow) {
    auto* object = lv_obj_create(parent); lv_obj_remove_style_all(object);
    lv_obj_set_size(object, LV_PCT(100), LV_SIZE_CONTENT); lv_obj_set_flex_flow(object, flow);
    lv_obj_set_style_pad_row(object, 10, 0); lv_obj_set_style_pad_column(object, 14, 0);
    lv_obj_set_scrollable(object, false); return object;
}
lv_obj_t* label(lv_obj_t* parent, const char* value, const lv_font_t* font = &lv_font_montserrat_14) {
    auto* object = lv_label_create(parent); lv_label_set_text(object, value); lv_obj_set_width(object, LV_PCT(100));
    lv_obj_set_style_text_font(object, font, 0); lv_obj_set_style_text_color(object, lv_color_hex(0x17283e), 0); return object;
}
}
void ProjectCreatorUI::build_network_services() {
    auto* tab = lv_tabview_add_tab(tabs_, "Network");
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(tab, 16, 0); lv_obj_set_style_pad_row(tab, 16, 0);
    label(tab, "Network services", &lv_font_montserrat_20);
    label(tab, "Select libraries in Libraries. Automatic services start after Wi-Fi has an IP address and recover when the connection changes.");
    network_pages_ = lv_tabview_create(tab);
    lv_tabview_set_tab_bar_size(network_pages_, 36);
    lv_obj_set_size(network_pages_, LV_PCT(100), 0); lv_obj_set_flex_grow(network_pages_, 1);
    lv_obj_set_style_text_font(lv_tabview_get_tab_bar(network_pages_), &lv_font_montserrat_14, 0);
    auto* mqtt_page = lv_tabview_add_tab(network_pages_, "MQTT");
    auto* dns_page = lv_tabview_add_tab(network_pages_, "DDNS");
    auto* upnp_page = lv_tabview_add_tab(network_pages_, "UPnP");
    for (auto* page : {mqtt_page, dns_page, upnp_page}) {
        lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(page, 0, 0);
        lv_obj_set_style_pad_row(page, 10, 0); lv_obj_set_scroll_dir(page, LV_DIR_VER);
    }
    const auto card = [&](lv_obj_t* parent, const char* title, const char* description) {
        auto* object = group(parent, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(object, 14, 0);
        lv_obj_set_style_bg_color(object, lv_color_hex(0xf4f8fb), 0); lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(object, 1, 0); lv_obj_set_style_border_color(object, lv_color_hex(0xdce5ee), 0);
        lv_obj_set_style_radius(object, 9, 0); label(object, title, &lv_font_montserrat_16); label(object, description); return object;
    };
    const auto checkbox = [&](lv_obj_t* parent, const char* caption) {
        auto* object = lv_checkbox_create(parent); lv_checkbox_set_text(object, caption);
        lv_obj_set_style_text_font(object, &lv_font_montserrat_14, 0);
        lv_obj_add_event_cb(object, changed, LV_EVENT_VALUE_CHANGED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object); return object;
    };
    const auto field = [&](lv_obj_t* parent, const char* caption, bool numeric, unsigned length) {
        auto* column = group(parent, LV_FLEX_FLOW_COLUMN); lv_obj_set_width(column, LV_PCT(47)); label(column, caption);
        auto* object = lv_textarea_create(column); lv_textarea_set_one_line(object, true);
        lv_textarea_set_max_length(object, length); if (numeric) lv_textarea_set_accepted_chars(object, "0123456789");
        lv_obj_set_size(object, LV_PCT(100), 40); lv_obj_set_style_pad_all(object, 8, 0);
        lv_obj_set_style_text_font(object, &lv_font_montserrat_14, 0); lv_obj_set_scrollbar_mode(object, LV_SCROLLBAR_MODE_OFF);
        lv_obj_add_event_cb(object, changed, LV_EVENT_VALUE_CHANGED, this); lv_obj_add_event_cb(object, textarea_focus, LV_EVENT_FOCUSED, this);
        lv_group_add_obj(input_group_, object); controls_.push_back(object); return object;
    };
    auto* mqtt = card(mqtt_page, "MQTT broker", "Configure a verified connection and optionally run MQTTAgent after Wi-Fi connects.");
    mqtt_auto_start_ = checkbox(mqtt, "Start MQTTAgent automatically after Wi-Fi connects");
    auto* mqtt_fields = group(mqtt, LV_FLEX_FLOW_ROW_WRAP);
    mqtt_texts_[0] = field(mqtt_fields, "Broker hostname or IP address", false, 254);
    mqtt_numbers_[0] = field(mqtt_fields, "Broker port", true, 5);
    mqtt_texts_[1] = field(mqtt_fields, "Client ID (blank: unique device ID)", false, 128);
    mqtt_texts_[2] = field(mqtt_fields, "Username (optional)", false, 128);
    mqtt_password_ = field(mqtt_fields, "Password (project-local secret)", false, 1024);
    lv_textarea_set_password_mode(mqtt_password_, true); lv_textarea_set_password_show_time(mqtt_password_, 0);
    mqtt_texts_[3] = field(mqtt_fields, "TLS server name (blank: broker)", false, 254);
    mqtt_tls_ = checkbox(mqtt, "Use TLS with server certificate verification");
    lv_obj_add_event_cb(mqtt_tls_, mqtt_tls_changed, LV_EVENT_VALUE_CHANGED, this);
    mqtt_sync_time_ = checkbox(mqtt, "Synchronize time for TLS");
    auto* ca_row = group(mqtt, LV_FLEX_FLOW_ROW_WRAP);
    mqtt_ca_ = field(ca_row, "CA certificate (PEM)", false, 1024);
    mqtt_ca_browse_ = lv_button_create(ca_row); lv_obj_set_size(mqtt_ca_browse_, LV_SIZE_CONTENT, 40);
    auto* ca_caption = lv_label_create(mqtt_ca_browse_); lv_label_set_text(ca_caption, "Browse certificate"); lv_obj_center(ca_caption);
    lv_obj_add_event_cb(mqtt_ca_browse_, browse_mqtt_ca, LV_EVENT_CLICKED, this); controls_.push_back(mqtt_ca_browse_); lv_group_add_obj(input_group_, mqtt_ca_browse_);
    mqtt_plaintext_ = checkbox(mqtt, "Allow sending credentials without TLS");
    auto* timing = group(mqtt, LV_FLEX_FLOW_ROW_WRAP);
    mqtt_numbers_[1] = field(timing, "Keepalive (1-65535 seconds)", true, 5);
    mqtt_numbers_[2] = field(timing, "Connection timeout (1-120000 ms)", true, 6);
    mqtt_numbers_[3] = field(timing, "Reconnect delay (1-3600 seconds)", true, 4);
    mqtt_numbers_[4] = field(timing, "Agent poll interval (1-1000 ms)", true, 4);
    label(mqtt, "Passwords are stored only in an ignored file inside this project, never in global preferences or the YAML preview. TLS requires a CA certificate and a valid UTC clock. Clear time synchronization if your application or RTC supplies the clock.");
    mqtt_status_ = label(mqtt, "");
    auto* dns = card(dns_page, "DDNS / DNS update", "Publish this device's IPv4 address to a DNS server that permits RFC 2136 updates.");
    ddns_auto_start_ = checkbox(dns, "Start DDNS automatically after Wi-Fi connects");
    auto* dns_fields = group(dns, LV_FLEX_FLOW_ROW_WRAP);
    network_texts_[0] = field(dns_fields, "DNS server (numeric IP)", false, 45);
    network_texts_[1] = field(dns_fields, "DNS zone", false, 254);
    network_texts_[2] = field(dns_fields, "Complete hostname", false, 254);
    network_numbers_[0] = field(dns_fields, "DNS server port", true, 5);
    network_numbers_[1] = field(dns_fields, "Record TTL (seconds)", true, 10);
    network_numbers_[2] = field(dns_fields, "Refresh interval (30-86400 seconds)", true, 5);
    network_numbers_[3] = field(dns_fields, "Request timeout (1-120000 ms)", true, 6);
    auto* protocol = group(dns_fields, LV_FLEX_FLOW_COLUMN); lv_obj_set_width(protocol, LV_PCT(47)); label(protocol, "Transport");
    ddns_protocol_ = lv_dropdown_create(protocol); lv_dropdown_set_options(ddns_protocol_, "TCP (recommended)\nUDP, TCP on truncation");
    lv_obj_set_size(ddns_protocol_, LV_PCT(100), 40); lv_obj_set_style_text_font(ddns_protocol_, &lv_font_montserrat_14, 0);
    lv_obj_add_event_cb(ddns_protocol_, changed, LV_EVENT_VALUE_CHANGED, this); controls_.push_back(ddns_protocol_); lv_group_add_obj(input_group_, ddns_protocol_);
    ddns_unsigned_ = checkbox(dns, "Allow unsigned DNS updates on my trusted LAN");
    label(dns, "This mode has no TSIG authentication. Explicit permission is required; use only a trusted LAN and a server configured for these updates.");
    auto* discovery = card(upnp_page, "UPnP / LAN discovery", "Advertise a Basic:1 device and serve its description to other devices on the local network.");
    upnp_auto_start_ = checkbox(discovery, "Start UPnP automatically after Wi-Fi connects");
    auto* upnp_fields = group(discovery, LV_FLEX_FLOW_ROW_WRAP);
    network_texts_[4] = field(upnp_fields, "Device name", false, 128);
    network_numbers_[4] = field(upnp_fields, "Description HTTP port", true, 5);
    network_numbers_[5] = field(upnp_fields, "Advertisement lifetime (1800-86400 seconds)", true, 5);
    label(discovery, "The stable device UUID comes from the hardware MAC address. This provides discovery, not router port mapping.");
    auto* load = lv_button_create(tab); lv_obj_set_size(load, LV_SIZE_CONTENT, 38);
    auto* caption = lv_label_create(load); lv_label_set_text(caption, "Load project network settings"); lv_obj_center(caption);
    lv_obj_add_event_cb(load, network_load_clicked, LV_EVENT_CLICKED, this); controls_.push_back(load); lv_group_add_obj(input_group_, load);
    network_status_ = label(tab, ""); set_network_values(initial_); set_mqtt_values(initial_);
}
void ProjectCreatorUI::set_network_values(const Options& o) {
    updating_network_ = true;
    checked(ddns_, o.ddns); checked(upnp_, o.upnp); checked(ddns_auto_start_, o.ddns_auto_start);
    checked(upnp_auto_start_, o.upnp_auto_start); checked(ddns_unsigned_, o.ddns_allow_unsigned_updates);
    for (std::size_t i = 0; i < network_texts_.size(); ++i) if (network_texts_[i]) lv_textarea_set_text(network_texts_[i], (o.*detail::network_texts[i].member).c_str());
    for (std::size_t i = 0; i < network_numbers_.size(); ++i) lv_textarea_set_text(network_numbers_[i], std::to_string(o.*detail::network_numbers[i].member).c_str());
    lv_dropdown_set_selected(ddns_protocol_, o.ddns_protocol == "udp" ? 1 : 0); updating_network_ = false;
}
void ProjectCreatorUI::read_network_values(Options& o) const {
    o.ddns_auto_start = lv_obj_has_state(ddns_auto_start_, LV_STATE_CHECKED); o.upnp_auto_start = lv_obj_has_state(upnp_auto_start_, LV_STATE_CHECKED);
    o.ddns_allow_unsigned_updates = lv_obj_has_state(ddns_unsigned_, LV_STATE_CHECKED);
    for (std::size_t i = 0; i < network_texts_.size(); ++i) if (network_texts_[i]) o.*detail::network_texts[i].member = lv_textarea_get_text(network_texts_[i]);
    for (std::size_t i = 0; i < network_numbers_.size(); ++i) {
        const std::string value = lv_textarea_get_text(network_numbers_[i]); unsigned number = 0;
        const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
        o.*detail::network_numbers[i].member = result.ec == std::errc{} && result.ptr == value.data() + value.size() ? number : ~0u;
    }
    o.ddns_protocol = lv_dropdown_get_selected(ddns_protocol_) == 1 ? "udp" : "tcp";
}
void ProjectCreatorUI::update_network_services() {
    if (!network_status_ || updating_network_) return;
    const auto o = options();
    for (auto* field : {ddns_auto_start_, upnp_auto_start_}) {
        const bool selected = field == ddns_auto_start_ ? o.ddns : o.upnp;
        if (!busy_ && selected) lv_obj_remove_state(field, LV_STATE_DISABLED); else lv_obj_add_state(field, LV_STATE_DISABLED);
    }
    for (std::size_t i = 0; i < network_texts_.size(); ++i) if (network_texts_[i]) {
        if (!busy_ && (i == 4 ? o.upnp : o.ddns)) lv_obj_remove_state(network_texts_[i], LV_STATE_DISABLED);
        else lv_obj_add_state(network_texts_[i], LV_STATE_DISABLED);
    }
    for (std::size_t i = 0; i < network_numbers_.size(); ++i) {
        if (!busy_ && (i >= 4 ? o.upnp : o.ddns)) lv_obj_remove_state(network_numbers_[i], LV_STATE_DISABLED);
        else lv_obj_add_state(network_numbers_[i], LV_STATE_DISABLED);
    }
    for (auto* field : {ddns_protocol_, ddns_unsigned_}) {
        if (!busy_ && o.ddns) lv_obj_remove_state(field, LV_STATE_DISABLED); else lv_obj_add_state(field, LV_STATE_DISABLED);
    }
    const auto problem = validate_network_services_configuration(o);
    lv_label_set_text(network_status_, problem.empty() ? "Clear automatic startup to use these APIs with application-managed Wi-Fi or Ethernet. Generate or regenerate to apply changes." : problem.c_str());
    lv_obj_set_style_text_color(network_status_, lv_color_hex(problem.empty() ? 0x60748a : 0xae482c), 0);
}
void ProjectCreatorUI::show_network_services() {
    lv_tabview_set_active(tabs_, 10, LV_ANIM_OFF);
    lv_tabview_set_active(network_pages_, 1, LV_ANIM_OFF);
    lv_obj_update_layout(tabs_);
    lv_obj_scroll_to_view(lv_obj_get_child(lv_tabview_get_tab_bar(tabs_), 10), LV_ANIM_OFF);
}
void ProjectCreatorUI::network_load_clicked(lv_event_t* event) {
    auto* self = static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event)); auto o = self->options();
    if (load_network_services_configuration(o.output_parent / o.project_name, o)) {
        if (!load_mqtt_configuration(o.output_parent / o.project_name, o)) { lv_label_set_text(self->network_status_, "No valid MQTT settings or project-local secret were found."); return; }
        self->set_network_values(o); self->set_mqtt_values(o); self->update_preview();
    } else lv_label_set_text(self->network_status_, "No valid network settings were found in the selected project.");
}
void ProjectCreatorUI::verify_network_interactions() {
    const auto original = options();
    auto test = original; test.mqtt_agent = false; test.ddns = test.upnp = true; test.ddns_auto_start = test.upnp_auto_start = true;
    test.ddns_server = "192.0.2.53"; test.ddns_zone = "example.test"; test.ddns_hostname = "esp.example.test";
    test.ddns_allow_unsigned_updates = true; test.upnp_device_name = "ESP-OS kitchen";
    set_network_values(test); set_mqtt_values(test); update_preview();
    if (target_info(test.board).wifi && (!options().wifi || !lv_obj_has_state(wifi_, LV_STATE_DISABLED)))
        throw std::runtime_error("Automatic network services must include Wi-Fi");
    if (options().ddns_hostname != test.ddns_hostname || options().upnp_device_name != test.upnp_device_name)
        throw std::runtime_error("Network setup values did not reach generator options");
    checked(ddns_unsigned_, false); update_preview();
    if (validate_network_services_configuration(options()).empty()) throw std::runtime_error("Unsigned automatic DDNS was accepted without acknowledgement");
    test.ddns_auto_start = test.upnp_auto_start = false; set_network_values(test); update_preview();
    if (target_info(test.board).wifi && !original.sntp && lv_obj_has_state(wifi_, LV_STATE_DISABLED))
        throw std::runtime_error("Library-only network mode must leave Wi-Fi independently selectable");
    set_network_values(original); set_mqtt_values(original); checked(wifi_, original.wifi); update_preview();
    if (!detail::same_network_services(options(), original)) throw std::runtime_error("Network verification did not restore settings");
}
}

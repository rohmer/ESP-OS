#include "espos_keyboard/WifiSetup.h"
#include "lv_advanced_keyboard.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace espos::keyboard {
namespace {
portMUX_TYPE backend_lock = portMUX_INITIALIZER_UNLOCKED;
WifiSetupBackend configured_backend;
esp_err_t rendering_error = ESP_OK;

void rendering_failed(esp_err_t error) {
    if (error == ESP_ERR_NO_MEM) {
        lv_mem_monitor_t memory{};
        lv_mem_monitor(&memory);
        ESP_LOGE("wifi_setup", "Wi-Fi screen allocation failed: LVGL free=%u largest=%u total=%u bytes",
                 static_cast<unsigned>(memory.free_size), static_cast<unsigned>(memory.free_biggest_size),
                 static_cast<unsigned>(memory.total_size));
    }
    portENTER_CRITICAL(&backend_lock); rendering_error = error; portEXIT_CRITICAL(&backend_lock);
}

WifiSetupBackend backend() {
    portENTER_CRITICAL(&backend_lock);
    const auto copy = configured_backend;
    portEXIT_CRITICAL(&backend_lock);
    return copy;
}

constexpr unsigned background = 0x091722, panel = 0x132b3b, foreground = 0xf1f7fb;
constexpr unsigned muted = 0x9fb8c8, accent = 0x45cdb1, failure = 0xf17979;

void name(lv_obj_t* object, const char* value) {
#if LV_USE_OBJ_NAME
    lv_obj_set_name_static(object, value);
#else
    (void)object; (void)value;
#endif
}
void visible(lv_obj_t* object, bool show) { lv_obj_set_hidden(object, !show); }
void enabled(lv_obj_t* object, bool enable) { lv_obj_set_disabled(object, !enable); }

// UTF-8 SSIDs are displayed normally. Arbitrary Wi-Fi identifier bytes remain
// connectable but use a reversible hex label instead of invalid LVGL text.
bool utf8(const std::uint8_t* bytes, std::size_t length) {
    for (std::size_t i = 0; i < length;) {
        const auto first = bytes[i++];
        if (!first || first < 0x20 || first == 0x7f) return false;
        if (first < 0x80) continue;
        unsigned more;
        std::uint32_t value, minimum;
        if (first >= 0xc2 && first <= 0xdf) { more = 1; value = first & 0x1f; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { more = 2; value = first & 0x0f; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { more = 3; value = first & 7; minimum = 0x10000; }
        else return false;
        if (i + more > length) return false;
        while (more--) {
            if ((bytes[i] & 0xc0) != 0x80) return false;
            value = (value << 6) | (bytes[i++] & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}
void network_name(const std::uint8_t* bytes, std::size_t length, char (&output)[100]) {
    if (utf8(bytes, length)) {
        std::memcpy(output, bytes, length); output[length] = 0;
    } else {
        std::memcpy(output, "SSID ", 5);
        constexpr char hex[] = "0123456789ABCDEF";
        for (std::size_t i = 0; i < length; ++i) { output[5 + 2 * i] = hex[bytes[i] >> 4]; output[6 + 2 * i] = hex[bytes[i] & 15]; }
        output[5 + 2 * length] = 0;
    }
}

class WifiScreen final {
public:
    bool poll(lv_display_t* display, const WifiSetupBackend& callbacks) {
        callbacks_ = callbacks;
        WifiSetupSnapshot snapshot;
        if (callbacks.snapshot) callbacks.snapshot(callbacks.context, snapshot);
        snapshot.network_count = std::min(snapshot.network_count, wifi_setup_max_networks);
        snapshot.status[sizeof(snapshot.status) - 1] = 0;
        for (std::size_t i = 0; i < snapshot.network_count; ++i)
            snapshot.networks[i].ssid_length = std::min<std::uint8_t>(32, snapshot.networks[i].ssid_length);
        const bool active = snapshot.state == WifiSetupState::ChooseNetwork || snapshot.state == WifiSetupState::Connecting ||
            snapshot.state == WifiSetupState::Saving || snapshot.state == WifiSetupState::Error;
        if (!active) { close(); return false; }
        const bool first = !root_;
        if (first && !create(display)) { rendering_failed(ESP_ERR_NO_MEM); close(); return false; }
        if (display_ != display) { close(); return false; }
        const bool network_change = snapshot.scanning != snapshot_.scanning || snapshot.network_count != snapshot_.network_count ||
            std::memcmp(snapshot.networks, snapshot_.networks, sizeof(snapshot.networks)) != 0;
        const bool update = first || snapshot.revision != snapshot_.revision || snapshot.state != snapshot_.state ||
            snapshot.scanning != snapshot_.scanning || snapshot.error != snapshot_.error ||
            std::strcmp(snapshot.status, snapshot_.status) != 0;
        snapshot_ = snapshot;
        if (first || network_change) rebuild_networks();
        if (wifi_setup_status() != ESP_OK) { close(); return false; }
        if (update) {
            const bool busy = snapshot.state == WifiSetupState::Connecting || snapshot.state == WifiSetupState::Saving;
            enabled(rescan_, !busy && !snapshot.scanning);
            enabled(other_, !busy);
            enabled(back_, !busy);
            enabled(connect_, !busy);
            enabled(password_, !busy);
            enabled(ssid_, !busy && manual_);
            enabled(show_, !busy);
            enabled(keyboard_, !busy);
            lv_label_set_text(status_, snapshot.status[0] ? snapshot.status : busy ? "Connecting..." : "Select a network to continue.");
            lv_obj_set_style_text_color(status_, lv_color_hex(snapshot.state == WifiSetupState::Error ? failure : muted), 0);
        }
        layout();
        // The shared keyboard creates its Unicode-variant popup as a sibling
        // on the top layer. Keep that later popup above this modal screen.
        if (first) {
            lv_obj_move_to_index(root_, -1);
            ESP_LOGI("wifi_setup", "ESP_OS_WIFI_SETUP_READY: %dx%d", width_, height_);
        }
        if (first && snapshot.state == WifiSetupState::ChooseNetwork && !snapshot.scanning && callbacks_.scan) {
            const auto result = callbacks_.scan(callbacks_.context);
            if (result != ESP_OK && result != ESP_ERR_NOT_FINISHED) message("Could not scan. Tap Scan again to retry.");
        }
        return true;
    }

    void close() {
        if (root_) {
            // Clear plaintext before releasing LVGL-owned field storage.
            if (password_) lv_textarea_set_text(password_, "");
            if (ssid_) lv_textarea_set_text(ssid_, "");
            if (keyboard_) lv_advanced_keyboard_unbind_all(keyboard_);
            lv_obj_delete(root_);
        }
        root_ = nullptr; display_ = nullptr; editing_ = manual_ = false;
        keyboard_ = password_ = ssid_ = nullptr;
        selected_length_ = 0; std::memset(selected_, 0, sizeof(selected_));
        snapshot_ = {}; callbacks_ = {}; width_ = height_ = 0;
    }

private:
    struct Row { WifiScreen* screen = nullptr; std::size_t index = 0; unsigned signal = 0; } rows_[wifi_setup_max_networks];
    static unsigned signal_bars(int rssi) {
        return rssi >= -55 ? 4u : rssi >= -65 ? 3u : rssi >= -75 ? 2u : 1u;
    }
    static void draw_signal(lv_event_t* event) {
        const auto* row = static_cast<const Row*>(lv_event_get_user_data(event));
        const auto* object = static_cast<lv_obj_t*>(lv_event_get_target(event));
        lv_area_t bounds;
        lv_obj_get_content_coords(object, &bounds);
        auto* layer = lv_event_get_layer(event);
        for (unsigned bar = 0; bar < 4; ++bar) {
            lv_draw_rect_dsc_t style;
            lv_draw_rect_dsc_init(&style);
            style.radius = 1;
            style.bg_color = lv_color_hex(bar < row->signal ? accent : muted);
            style.bg_opa = static_cast<lv_opa_t>(bar < row->signal ? LV_OPA_COVER : LV_OPA_30);
            const auto left = bounds.x1 + static_cast<int>(bar) * 7;
            const auto bottom = bounds.y2 - 1;
            const lv_area_t rectangle{left, bottom - static_cast<int>(bar + 1) * 5 + 1, left + 3, bottom};
            lv_draw_rect(layer, &style, &rectangle);
        }
    }
    static void action(lv_event_t* event) {
        auto* self = static_cast<WifiScreen*>(lv_event_get_user_data(event));
        auto* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
        if (target == self->rescan_) self->rescan();
        else if (target == self->other_) self->edit(nullptr);
        else if (target == self->back_) self->show_networks();
        else if (target == self->connect_ || (target == self->keyboard_ && lv_event_get_code(event) == LV_EVENT_READY)) self->connect();
        else if (target == self->keyboard_ && lv_event_get_code(event) == LV_EVENT_CANCEL) self->show_networks();
        else if (target == self->show_) {
            lv_textarea_set_password_mode(self->password_, !lv_obj_has_state(self->show_, LV_STATE_CHECKED));
        }
    }
    static void choose(lv_event_t* event) {
        auto* row = static_cast<Row*>(lv_event_get_user_data(event));
        if (row->index < row->screen->snapshot_.network_count)
            row->screen->edit(&row->screen->snapshot_.networks[row->index]);
    }
    static void deleted(lv_event_t* event) {
        auto* self = static_cast<WifiScreen*>(lv_event_get_user_data(event));
        self->root_ = self->keyboard_ = self->password_ = self->ssid_ = nullptr;
        self->display_ = nullptr; self->editing_ = self->manual_ = false;
        self->selected_length_ = 0; std::memset(self->selected_, 0, sizeof(self->selected_));
        self->snapshot_ = {}; self->width_ = self->height_ = 0;
    }
    lv_obj_t* label(lv_obj_t* parent, const char* text, unsigned color = foreground) {
        auto* object = lv_label_create(parent);
        if (!object) return nullptr;
        lv_label_set_text(object, text); lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
        return object;
    }
    lv_obj_t* button(lv_obj_t* parent, const char* text) {
        auto* object = lv_button_create(parent);
        if (!object) return nullptr;
        lv_obj_set_style_radius(object, 10, 0);
        lv_obj_set_style_bg_color(object, lv_color_hex(panel), 0);
        lv_obj_set_style_border_width(object, 0, 0);
        auto* caption = label(object, text);
        if (!caption) { lv_obj_delete(object); return nullptr; }
        lv_obj_center(caption);
        return object;
    }
    bool create(lv_display_t* display) {
        display_ = display;
        root_ = lv_obj_create(lv_display_get_layer_top(display));
        if (!root_) return false;
        if (!lv_obj_add_event_cb(root_, deleted, LV_EVENT_DELETE, this)) return false;
        name(root_, "espos.wifi.setup");
        lv_obj_remove_style_all(root_);
        lv_obj_set_style_bg_color(root_, lv_color_hex(background), 0);
        lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(root_, 0, 0);
        lv_obj_set_scrollable(root_, false);
        lv_obj_set_clickable(root_, true);
#if LV_FONT_MONTSERRAT_14
        lv_obj_set_style_text_font(root_, &lv_font_montserrat_14, 0);
#endif
        title_ = label(root_, "Connect to Wi-Fi");
        status_ = label(root_, "Select a network to continue.", muted);
        list_ = lv_obj_create(root_);
        back_ = button(root_, "Networks"); rescan_ = button(root_, "Scan again"); other_ = button(root_, "Other network");
        form_ = lv_obj_create(root_);
        if (!title_ || !status_ || !list_ || !back_ || !rescan_ || !other_ || !form_) return false;
        lv_obj_remove_style_all(list_); lv_obj_remove_style_all(form_);
        lv_obj_set_style_pad_all(list_, 0, 0); lv_obj_set_style_pad_row(list_, 8, 0);
        lv_obj_set_layout(list_, LV_LAYOUT_FLEX); lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scroll_dir(list_, LV_DIR_VER);
        lv_obj_set_scrollable(form_, false);
        ssid_caption_ = label(form_, "Network"); ssid_ = lv_textarea_create(form_);
        password_caption_ = label(form_, "Password"); password_ = lv_textarea_create(form_);
        show_ = button(form_, "Show"); connect_ = button(form_, "Connect");
        if (!ssid_caption_ || !ssid_ || !password_caption_ || !password_ || !show_ || !connect_) return false;
        name(ssid_, "espos.wifi.ssid"); name(password_, "espos.wifi.password");
        name(connect_, "espos.wifi.connect"); name(rescan_, "espos.wifi.scan"); name(other_, "espos.wifi.other");
        for (auto* field : {ssid_, password_}) {
            lv_textarea_set_one_line(field, true);
            lv_obj_set_style_bg_color(field, lv_color_hex(panel), 0);
            lv_obj_set_style_text_color(field, lv_color_hex(foreground), 0);
            lv_obj_set_style_border_color(field, lv_color_hex(accent), LV_STATE_FOCUSED);
            lv_obj_set_style_radius(field, 8, 0);
        }
        lv_textarea_set_max_length(ssid_, 32); lv_textarea_set_max_length(password_, 64);
        lv_textarea_set_password_mode(password_, true);
        lv_textarea_set_placeholder_text(ssid_, "Network name");
        lv_textarea_set_placeholder_text(password_, "Enter network password");
        lv_obj_set_checkable(show_, true);
        lv_obj_set_style_bg_color(connect_, lv_color_hex(accent), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(connect_, 0), lv_color_hex(background), 0);
        keyboard_ = lv_advanced_keyboard_create(root_);
        if (!keyboard_) return false;
        name(keyboard_, "espos.wifi.keyboard");
        lv_advanced_keyboard_set_predictor(keyboard_, nullptr);
        lv_advanced_keyboard_set_autocorrect(keyboard_, false);
        lv_advanced_keyboard_set_hide_on_defocus(keyboard_, false);
        if (!lv_advanced_keyboard_bind_textarea(keyboard_, ssid_) || !lv_advanced_keyboard_bind_textarea(keyboard_, password_)) return false;
        for (auto* object : {back_, rescan_, other_, connect_})
            if (!lv_obj_add_event_cb(object, action, LV_EVENT_CLICKED, this)) return false;
        if (!lv_obj_add_event_cb(show_, action, LV_EVENT_VALUE_CHANGED, this) ||
            !lv_obj_add_event_cb(keyboard_, action, LV_EVENT_READY, this) ||
            !lv_obj_add_event_cb(keyboard_, action, LV_EVENT_CANCEL, this)) return false;
        show_networks();
        return true;
    }
    void layout() {
        const int width = static_cast<int>(lv_display_get_horizontal_resolution(display_));
        const int height = static_cast<int>(lv_display_get_vertical_resolution(display_));
        if (width == width_ && height == height_) return;
        width_ = width; height_ = height;
        lv_obj_set_size(root_, width, height);
        const int margin = width < 500 ? 14 : 24;
        const int heading = height < 500 ? 16 : 24;
        lv_obj_set_pos(title_, margin, heading); lv_obj_set_width(title_, width - 2 * margin - (editing_ ? 120 : 0));
        lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
#if LV_FONT_MONTSERRAT_28
        lv_obj_set_style_text_font(title_, &lv_font_montserrat_28, 0);
#endif
        lv_obj_set_pos(status_, margin, heading + 38); lv_obj_set_width(status_, width - 2 * margin);
        lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
        const int top = height < 500 ? 96 : 112;
        lv_obj_set_pos(list_, margin, top); lv_obj_set_size(list_, width - 2 * margin, std::max(80, height - top - 76));
        lv_obj_set_pos(rescan_, margin, height - 62); lv_obj_set_size(rescan_, 130, 44);
        lv_obj_set_pos(other_, width - margin - 150, height - 62); lv_obj_set_size(other_, 150, 44);
        lv_obj_set_pos(back_, width - margin - 110, heading); lv_obj_set_size(back_, 110, 36);
        lv_obj_set_pos(form_, margin, top); lv_obj_set_size(form_, width - 2 * margin, 158);
        const int field_width = width - 2 * margin;
        lv_obj_set_pos(ssid_caption_, 0, 0); lv_obj_set_pos(ssid_, 0, 22); lv_obj_set_size(ssid_, field_width, 42);
        lv_obj_set_pos(password_caption_, 0, 74); lv_obj_set_pos(password_, 0, 96); lv_obj_set_size(password_, std::max(80, field_width - 210), 42);
        lv_obj_set_pos(show_, field_width - 198, 96); lv_obj_set_size(show_, 76, 42);
        lv_obj_set_pos(connect_, field_width - 110, 96); lv_obj_set_size(connect_, 110, 42);
        const int keyboard_height = std::min(std::max(160, height - top - 150), std::max(180, width / 2));
        const int keyboard_top = height - keyboard_height;
        lv_obj_set_pos(keyboard_, 0, keyboard_top);
        lv_obj_set_size(keyboard_, width, keyboard_height);
    }
    void rebuild_networks() {
        lv_obj_clean(list_);
        for (std::size_t i = 0; i < snapshot_.network_count; ++i) {
            const auto& network = snapshot_.networks[i];
            if (!network.ssid_length) continue;
            char ssid[100], text[160]; network_name(network.ssid, network.ssid_length, ssid);
            std::snprintf(text, sizeof(text), "%s   %s", ssid, network.secured ? "Secured" : "Open");
            auto* row = button(list_, text);
            if (!row) { rendering_failed(ESP_ERR_NO_MEM); return; }
            lv_obj_set_width(row, lv_pct(100)); lv_obj_set_height(row, 52);
            lv_obj_set_style_pad_hor(row, 14, 0); lv_obj_set_style_pad_ver(row, 0, 0);
            lv_obj_set_style_pad_column(row, 12, 0);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_scrollable(row, false);
            auto* caption = lv_obj_get_child(row, 0);
            lv_obj_set_width(caption, 0); lv_obj_set_flex_grow(caption, 1);
            lv_obj_set_height(caption, lv_font_get_line_height(lv_obj_get_style_text_font(caption, LV_PART_MAIN)));
            lv_label_set_long_mode(caption, LV_LABEL_LONG_MODE_DOTS);
            auto* signal = lv_obj_create(row);
            if (!signal) { rendering_failed(ESP_ERR_NO_MEM); return; }
            name(signal, "espos.wifi.signal");
            lv_obj_remove_style_all(signal);
            lv_obj_set_size(signal, 28, 22);
            lv_obj_set_scrollable(signal, false); lv_obj_set_clickable(signal, false);
            rows_[i] = {this, i, signal_bars(network.rssi)};
            if (!lv_obj_add_event_cb(signal, draw_signal, LV_EVENT_DRAW_MAIN, &rows_[i])) {
                lv_obj_delete(row); rendering_failed(ESP_ERR_NO_MEM); return;
            }
            if (!lv_obj_add_event_cb(row, choose, LV_EVENT_CLICKED, &rows_[i])) {
                lv_obj_delete(row); rendering_failed(ESP_ERR_NO_MEM); return;
            }
        }
        if (!snapshot_.network_count) {
            auto* empty = label(list_, snapshot_.scanning ? "Scanning for networks..." : "No networks found. Scan again or enter a network name.", muted);
            if (empty) { lv_obj_set_width(empty, lv_pct(100)); lv_label_set_long_mode(empty, LV_LABEL_LONG_MODE_WRAP); }
        }
    }
    void message(const char* text) { lv_label_set_text(status_, text); lv_obj_set_style_text_color(status_, lv_color_hex(failure), 0); }
    void rescan() {
        if (!callbacks_.scan) { message("Wi-Fi is unavailable."); return; }
        const auto result = callbacks_.scan(callbacks_.context);
        if (result != ESP_OK && result != ESP_ERR_NOT_FINISHED) message("Could not scan. Please try again.");
    }
    void show_networks() {
        editing_ = manual_ = false;
        width_ = height_ = 0;
        lv_textarea_set_text(password_, ""); lv_textarea_set_text(ssid_, "");
        lv_advanced_keyboard_close(keyboard_);
        visible(list_, true); visible(rescan_, true); visible(other_, true);
        visible(form_, false); visible(back_, false); visible(keyboard_, false);
        lv_label_set_text(title_, "Connect to Wi-Fi");
    }
    void edit(const WifiSetupNetwork* network) {
        editing_ = true; manual_ = network == nullptr;
        width_ = height_ = 0;
        selected_length_ = network ? network->ssid_length : 0;
        if (network) std::memcpy(selected_, network->ssid, selected_length_);
        lv_textarea_set_text(password_, ""); lv_textarea_set_password_mode(password_, true);
        lv_obj_set_checked(show_, false);
        char ssid[100]{}; if (network) network_name(network->ssid, network->ssid_length, ssid);
        lv_textarea_set_text(ssid_, network && utf8(network->ssid, network->ssid_length) ? ssid : "");
        lv_textarea_set_placeholder_text(ssid_, network ? ssid : "Network name");
        enabled(ssid_, manual_);
        visible(list_, false); visible(rescan_, false); visible(other_, false);
        visible(form_, true); visible(back_, true); visible(keyboard_, true);
        lv_label_set_text(title_, network ? "Enter Wi-Fi password" : "Other Wi-Fi network");
        lv_obj_set_style_text_color(status_, lv_color_hex(muted), 0);
        lv_label_set_text(status_, network && !network->secured ? "This is an open network. Leave the password empty." : "Credentials are saved only after a successful connection.");
        lv_obj_update_layout(root_);
        auto* field = manual_ ? ssid_ : password_;
        lv_obj_set_focused(field, true);
        lv_advanced_keyboard_set_textarea(keyboard_, field);
    }
    void connect() {
        if (!editing_ || !callbacks_.connect) return;
        if (snapshot_.state == WifiSetupState::Connecting || snapshot_.state == WifiSetupState::Saving) return;
        const auto* ssid = manual_ ? reinterpret_cast<const std::uint8_t*>(lv_textarea_get_text(ssid_)) : selected_;
        const auto length = manual_ ? std::strlen(reinterpret_cast<const char*>(ssid)) : selected_length_;
        const auto* password = lv_textarea_get_text(password_);
        const auto password_length = std::strlen(password);
        if (!length || length > 32) { message("Network names must contain 1 to 32 bytes."); return; }
        if (password_length > 64) { message("The password must contain at most 64 bytes."); return; }
        const auto result = callbacks_.connect(callbacks_.context, ssid, length, password, password_length);
        if (result == ESP_OK) {
            lv_textarea_set_text(password_, "");
            lv_advanced_keyboard_close(keyboard_);
            lv_label_set_text(status_, "Connecting...");
            enabled(connect_, false);
        } else message(result == ESP_ERR_INVALID_ARG ? "Check the network name and password, then try again." : "Wi-Fi is busy. Please try again.");
    }
    WifiSetupBackend callbacks_;
    WifiSetupSnapshot snapshot_;
    lv_display_t* display_ = nullptr;
    lv_obj_t* root_ = nullptr; lv_obj_t* title_ = nullptr; lv_obj_t* status_ = nullptr;
    lv_obj_t* list_ = nullptr; lv_obj_t* rescan_ = nullptr; lv_obj_t* other_ = nullptr; lv_obj_t* back_ = nullptr;
    lv_obj_t* form_ = nullptr; lv_obj_t* ssid_caption_ = nullptr; lv_obj_t* ssid_ = nullptr;
    lv_obj_t* password_caption_ = nullptr; lv_obj_t* password_ = nullptr; lv_obj_t* show_ = nullptr; lv_obj_t* connect_ = nullptr;
    lv_obj_t* keyboard_ = nullptr;
    std::uint8_t selected_[32]{}; std::size_t selected_length_ = 0;
    int width_ = 0, height_ = 0;
    bool editing_ = false, manual_ = false;
};

// Fixed process-owned control storage. LVGL owns widget allocations; this view
// contains only borrowed handles and bounded snapshots, never C++ heap ownership.
WifiScreen screen;
}

void configure_wifi_setup_backend(const WifiSetupBackend& value) {
    portENTER_CRITICAL(&backend_lock); configured_backend = value; rendering_error = ESP_OK; portEXIT_CRITICAL(&backend_lock);
}
esp_err_t wifi_setup_status() {
    portENTER_CRITICAL(&backend_lock); const auto result = rendering_error; portEXIT_CRITICAL(&backend_lock); return result;
}
bool poll_wifi_setup(lv_display_t* display) {
    if (wifi_setup_status() != ESP_OK) { screen.close(); return false; }
    return display && screen.poll(display, backend());
}
void close_wifi_setup() { screen.close(); }
}

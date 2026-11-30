#pragma once

#include <cstddef>
#include <cstdint>
#include "esp_err.h"

struct _lv_display_t;
typedef struct _lv_display_t lv_display_t;

namespace espos::keyboard {

inline constexpr std::size_t wifi_setup_max_networks = 20;
enum class WifiSetupState { Inactive, ConnectingSaved, ChooseNetwork, Connecting, Saving, Connected, Error };

struct WifiSetupNetwork {
    std::uint8_t ssid[32]{};
    std::uint8_t ssid_length = 0;
    std::int8_t rssi = -127;
    bool secured = true;
};

// Bounded copies cross the networking/LVGL task boundary. Network identifiers
// retain their original bytes; labels are presentation only.
struct WifiSetupSnapshot {
    WifiSetupState state = WifiSetupState::Inactive;
    WifiSetupNetwork networks[wifi_setup_max_networks]{};
    std::size_t network_count = 0;
    std::uint32_t revision = 0;
    bool scanning = false;
    esp_err_t error = ESP_OK;
    char status[128]{};
};

// All callbacks return promptly; ESP-IDF scanning, connection and NVS work run
// off the LVGL task. The backend/context have process lifetime and must tolerate
// calls after network stop by returning an inactive snapshot/INVALID_STATE.
struct WifiSetupBackend {
    void* context = nullptr;
    void (*snapshot)(void*, WifiSetupSnapshot&) = nullptr;
    esp_err_t (*scan)(void*) = nullptr;
    esp_err_t (*connect)(void*, const std::uint8_t*, std::size_t, const char*, std::size_t) = nullptr;
};

// Publish from the serialized network lifecycle; no LVGL calls are made here.
void configure_wifi_setup_backend(const WifiSetupBackend& backend);
// Thread-safe rendering diagnostic. A UI allocation failure remains latched
// until the next backend lifecycle is configured, so startup cannot wait forever
// for credentials behind an invisible screen.
esp_err_t wifi_setup_status();

// Owning LVGL task only. Poll brings an active setup above the boot overlay and
// removes it after connection. Shutdown releases its borrowed LVGL objects.
bool poll_wifi_setup(lv_display_t* display);
void close_wifi_setup();

} // namespace espos::keyboard

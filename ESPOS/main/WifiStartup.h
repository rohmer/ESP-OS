#pragma once

#include "esp_err.h"
#include <string_view>

namespace espos::startup {

enum class WifiServiceState {
    NotStarted,
    Starting,
    Connecting,
    StartingProvisioning,
    StationReady,
    ProvisioningReady,
    Stopping,
    Unavailable,
    Failed,
};

// Task APIs; serialize start/poll/ready/stop in the startup controller. Headless
// mode advances on the caller; graphical mode uses one fixed, process-lifetime
// worker so LVGL never waits for the SDK or NVS. State/IP snapshots are atomic.
// ESP_OK means startup was accepted, not that networking is ready.
// Select before start (only while NotStarted). Graphical provisioning keeps
// startup pending until tested credentials have been saved, without restarting.
void set_wifi_graphical_provisioning(bool enabled);
esp_err_t start_wifi_service();
// Advance saved-station startup (25 s deadline), falling back to the setup AP.
// The AP must emit AP_START within 5 s and have all HTTP routes registered.
// ESP_ERR_NOT_FINISHED = pending; ESP_OK = station has IP or a headless setup AP
// is ready. Graphical entry/retry remains pending until tested credentials save.
// Terminal errors remain stable until stop; NOT_SUPPORTED never means ready.
esp_err_t poll_wifi_service();
bool wifi_service_ready();
WifiServiceState wifi_service_state() noexcept;
esp_err_t wifi_service_status() noexcept;
// Atomic usable-owned-station-IP snapshot, maintained after startup by IP and
// disconnect events. Safe across tasks/stop; does not dereference a netif.
bool wifi_station_has_ip() noexcept;
// Persist one bounded candidate for the next explicit reboot. This never
// disconnects/reconfigures the live station and never replaces verified
// credentials until the next boot connects to this SSID and obtains an IP.
// NVS must already be initialized. Thread safe; no credentials are logged.
esp_err_t queue_wifi_credentials(std::string_view ssid, std::string_view password) noexcept;
// Stop only the owned HTTP server, Wi-Fi driver, event registrations and netifs.
// SDK NVS/TCPIP/default event loop and fixed event storage remain available to
// other services. Idempotent; retain state and retry if native cleanup fails.
esp_err_t stop_wifi_service();

#ifdef ESPOS_WIFI_SETUP_TESTING
// Deterministic host execution of one real graphical worker iteration.
void process_wifi_setup_once_for_test();
#endif

} // namespace espos::startup

// Legacy standalone entry point. New startup graphs use the APIs above.
void start_wifi();

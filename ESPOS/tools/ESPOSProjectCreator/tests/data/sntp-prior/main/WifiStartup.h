#pragma once

#include "esp_err.h"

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

// Task APIs; serialize start/poll/ready/stop in the startup controller. No
// dedicated polling task is created. Only the state/status snapshot functions
// below are safe to inspect concurrently from other tasks.
// ESP_OK means startup was accepted, not that networking is ready.
esp_err_t start_wifi_service();
// Advance saved-station startup (25 s deadline), falling back to the setup AP.
// The AP must emit AP_START within 5 s and have all HTTP routes registered.
// ESP_ERR_NOT_FINISHED = pending; ESP_OK = station has IP or setup AP is ready.
// Terminal errors remain stable until stop; NOT_SUPPORTED never means ready.
esp_err_t poll_wifi_service();
bool wifi_service_ready();
WifiServiceState wifi_service_state() noexcept;
esp_err_t wifi_service_status() noexcept;
// Stop only the owned HTTP server, Wi-Fi driver, event registrations and netifs.
// SDK NVS/TCPIP/default event loop and fixed event storage remain available to
// other services. Idempotent; retain state and retry if native cleanup fails.
esp_err_t stop_wifi_service();

} // namespace espos::startup

// Legacy standalone entry point. New startup graphs use the APIs above.
void start_wifi();

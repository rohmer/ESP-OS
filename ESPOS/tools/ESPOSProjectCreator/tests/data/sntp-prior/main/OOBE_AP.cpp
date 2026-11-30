#include <cstring>
#include <atomic>

#include "WifiStartup.h"

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {
constexpr EventBits_t connected = BIT0;
constexpr EventBits_t disconnected = BIT1;
constexpr EventBits_t ap_started = BIT2;
constexpr TickType_t connection_timeout = pdMS_TO_TICKS(25000);
constexpr TickType_t ap_timeout = pdMS_TO_TICKS(5000);
StaticEventGroup_t connection_event_storage;
EventGroupHandle_t connection_events = nullptr;
std::atomic<espos::startup::WifiServiceState> service_state{espos::startup::WifiServiceState::NotStarted};
std::atomic<esp_err_t> service_status{ESP_ERR_INVALID_STATE};
std::atomic<bool> automatic_reconnect{false};
esp_netif_t* station_netif = nullptr;
std::atomic<esp_netif_t*> station_event_netif{nullptr};
esp_netif_t* setup_netif = nullptr;
httpd_handle_t setup_server = nullptr;
esp_event_handler_instance_t ip_handler = nullptr;
esp_event_handler_instance_t disconnect_handler = nullptr;
esp_event_handler_instance_t ap_handler = nullptr;
esp_event_handler_instance_t reconnect_handler = nullptr;
bool wifi_initialized = false;
bool wifi_started = false;
bool setup_routes_ready = false;
TickType_t phase_started = 0;

constexpr char setup_page[] = R"HTML(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ESPOS Wi-Fi setup</title>
<style>
body{font:1rem system-ui;max-width:32rem;margin:3rem auto;padding:0 1rem}
button,input{font:inherit;padding:.5rem;margin:.2rem}
#networks button{display:block;width:100%;text-align:left;overflow-wrap:anywhere}
dialog{max-width:calc(100% - 3rem)} label{display:block}
</style>
<h1>ESPOS Wi-Fi setup</h1>
<button id="scan">Scan again</button>
<button id="manual">Enter SSID manually</button>
<div id="networks"></div>
<p id="status" role="status"></p>
<dialog id="dialog">
<form id="credentials">
<label>Network SSID <input id="ssid" required maxlength="32"></label>
<label>Password <input id="password" type="password" maxlength="64" autocomplete="off"></label>
<button id="join">Connect</button>
<button id="cancel" type="button">Cancel</button>
<p id="result" role="status"></p>
</form>
</dialog>
<script>
const byId = id => document.getElementById(id);
const encoder = new TextEncoder();
const decoder = new TextDecoder();
let selected;
function openDialog(bytes) {
    selected = bytes;
    byId('ssid').value = bytes ? decoder.decode(bytes) : '';
    byId('ssid').readOnly = Boolean(bytes);
    byId('password').value = '';
    byId('result').textContent = '';
    byId('dialog').showModal();
    byId(bytes ? 'password' : 'ssid').focus();
}
async function scan() {
    byId('scan').disabled = true;
    byId('networks').replaceChildren();
    byId('status').textContent = 'Scanning for networks...';
    try {
        const response = await fetch('/scan', {cache: 'no-store'});
        if (!response.ok) throw Error('Scan failed. Try again.');
        const rows = (await response.text()).trim().split('\n').filter(Boolean);
        for (const row of new Set(rows)) {
            const bytes = Uint8Array.from(row.match(/../g), byte => parseInt(byte, 16));
            const button = document.createElement('button');
            button.textContent = decoder.decode(bytes);
            button.onclick = () => openDialog(bytes);
            byId('networks').append(button);
        }
        byId('status').textContent = rows.length ? 'Select a network.' : 'No networks found.';
    } catch (error) {
        byId('status').textContent = error.message;
    } finally {
        byId('scan').disabled = false;
    }
}
byId('scan').onclick = scan;
byId('manual').onclick = () => openDialog(null);
byId('cancel').onclick = () => byId('dialog').close();
byId('dialog').oncancel = event => {
    if (byId('join').disabled) event.preventDefault();
};
byId('credentials').onsubmit = async event => {
    event.preventDefault();
    const ssid = selected || encoder.encode(byId('ssid').value);
    const password = encoder.encode(byId('password').value);
    if (!ssid.length || ssid.length > 32 || password.length > 64) {
        byId('result').textContent = 'SSID must be 1–32 bytes and password at most 64 bytes.';
        return;
    }
    const body = new Uint8Array(1 + ssid.length + password.length);
    body[0] = ssid.length;
    body.set(ssid, 1);
    body.set(password, 1 + ssid.length);
    byId('join').disabled = byId('cancel').disabled = true;
    byId('result').textContent = 'Checking connection...';
    try {
        const response = await fetch('/connect', {
            method: 'POST', headers: {'Content-Type': 'application/octet-stream'}, body
        });
        byId('result').textContent = await response.text();
        if (response.ok) {
            byId('password').value = '';
            return;
        }
    } catch {
        byId('result').textContent = 'Setup connection dropped. If ESPOS-Setup is still available, reconnect and try again.';
    }
    byId('join').disabled = byId('cancel').disabled = false;
};
scan();
</script>
)HTML";

esp_err_t show_setup(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    return httpd_resp_send(request, setup_page, HTTPD_RESP_USE_STRLEN);
}

esp_err_t scan_networks(httpd_req_t *request)
{
    if (esp_wifi_scan_start(nullptr, true) != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Wi-Fi scan failed");
    }

    httpd_resp_set_type(request, "text/plain");
    uint16_t count = 0;
    esp_err_t result = esp_wifi_scan_get_ap_num(&count);
    for (uint16_t index = 0; result == ESP_OK && index < count; ++index) {
        wifi_ap_record_t record = {};
        result = esp_wifi_scan_get_ap_record(&record);
        const size_t length = strnlen(reinterpret_cast<const char *>(record.ssid), 32);
        if (result != ESP_OK || length == 0) {
            continue;
        }

        constexpr char hex[] = "0123456789abcdef";
        char row[65];
        for (size_t i = 0; i < length; ++i) {
            row[2 * i] = hex[record.ssid[i] >> 4];
            row[2 * i + 1] = hex[record.ssid[i] & 15];
        }
        row[2 * length] = '\n';
        result = httpd_resp_send_chunk(request, row, 2 * length + 1);
    }
    esp_wifi_clear_ap_list();
    return result == ESP_OK ? httpd_resp_send_chunk(request, nullptr, 0) : result;
}

esp_err_t connect_network(httpd_req_t *request)
{
    wifi_config_t station = {};
    unsigned char body[1 + sizeof(station.sta.ssid) + sizeof(station.sta.password)];
    char content_type[32];
    if (request->content_len < 2 || request->content_len > sizeof(body) ||
        httpd_req_get_hdr_value_str(request, "Content-Type", content_type, sizeof(content_type)) != ESP_OK ||
        std::strcmp(content_type, "application/octet-stream") != 0) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid Wi-Fi credentials");
    }

    size_t received = 0;
    while (received < request->content_len) {
        const int size = httpd_req_recv(request, reinterpret_cast<char *>(body + received),
                                       request->content_len - received);
        if (size <= 0) {
            return ESP_FAIL;
        }
        received += size;
    }

    const size_t ssid_length = body[0];
    if (ssid_length == 0 || ssid_length > sizeof(station.sta.ssid) ||
        ssid_length >= received || received - 1 - ssid_length > sizeof(station.sta.password) ||
        std::memchr(body + 1, 0, received - 1) != nullptr) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid SSID or password length");
    }
    std::memcpy(station.sta.ssid, body + 1, ssid_length);
    std::memcpy(station.sta.password, body + 1 + ssid_length, received - 1 - ssid_length);

    xEventGroupClearBits(connection_events, connected | disconnected);
    if (esp_wifi_set_config(WIFI_IF_STA, &station) != ESP_OK || esp_wifi_connect() != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Could not start Wi-Fi connection");
    }
    const EventBits_t outcome = xEventGroupWaitBits(connection_events, connected | disconnected,
                                                   pdTRUE, pdFALSE, connection_timeout);
    if (!(outcome & connected) || (outcome & disconnected)) {
        if (!(outcome & disconnected) && esp_wifi_disconnect() == ESP_OK) {
            xEventGroupWaitBits(connection_events, disconnected, pdTRUE, pdFALSE, pdMS_TO_TICKS(1000));
        }
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                  "Could not connect. Check the password and try again.");
    }

    const esp_err_t storage = esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    const esp_err_t saved = storage == ESP_OK ? esp_wifi_set_config(WIFI_IF_STA, &station) : storage;
    if (saved != ESP_OK) {
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        esp_wifi_disconnect();
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save Wi-Fi credentials");
    }

    httpd_resp_sendstr(request, "Connected. Credentials saved. ESPOS is restarting.");
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

void provisioning_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    // Fixed storage remains alive after unregister, so an already-dispatched
    // callback can finish safely even when cleanup runs on another core.
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        if (!event || event->esp_netif != station_event_netif.load()) return;
        xEventGroupClearBits(connection_events, disconnected);
        xEventGroupSetBits(connection_events, connected);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(connection_events, connected);
        xEventGroupSetBits(connection_events, disconnected);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        xEventGroupSetBits(connection_events, ap_started);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STOP) {
        xEventGroupClearBits(connection_events, ap_started);
    }
}

void ap_event(void* context, esp_event_base_t base, int32_t id, void* data)
{
    if (id == WIFI_EVENT_AP_START || id == WIFI_EVENT_AP_STOP)
        provisioning_event(context, base, id, data);
}

esp_err_t create_network_interface(bool access_point, esp_netif_t*& output)
{
    // The SDK's create_default_wifi_* convenience functions abort on failure.
    // Use their fallible primitives so Aspect can report/roll back the error.
    esp_netif_config_t config = ESP_NETIF_DEFAULT_WIFI_STA();
    if (access_point) config = ESP_NETIF_DEFAULT_WIFI_AP();
    output = esp_netif_new(&config);
    if (!output) return ESP_ERR_NO_MEM;
    auto result = access_point ? esp_netif_attach_wifi_ap(output) : esp_netif_attach_wifi_station(output);
    if (result == ESP_OK) result = access_point ? esp_wifi_set_default_wifi_ap_handlers()
                                               : esp_wifi_set_default_wifi_sta_handlers();
    return result;
}

esp_err_t fail_start(esp_err_t error)
{
    service_status.store(error);
    service_state.store(error == ESP_ERR_NOT_SUPPORTED ? espos::startup::WifiServiceState::Unavailable
                                                      : espos::startup::WifiServiceState::Failed);
    ESP_LOGE("oobe", "Wi-Fi startup failed: %s", esp_err_to_name(error));
    return error;
}

void connect_saved_network(void *, esp_event_base_t, int32_t, void *)
{
    if (automatic_reconnect.load()) (void)esp_wifi_connect();
}

esp_err_t start_setup_ap()
{
    using espos::startup::WifiServiceState;
    automatic_reconnect.store(false);
    if (reconnect_handler) {
        const auto result = esp_event_handler_instance_unregister(
            WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, reconnect_handler);
        if (result != ESP_OK) return fail_start(result);
        reconnect_handler = nullptr;
    }
    if (wifi_started) {
        const auto result = esp_wifi_stop();
        if (result != ESP_OK) return fail_start(result);
        wifi_started = false;
    }
    constexpr char setup_ssid[] = "ESPOS-Setup";
    wifi_config_t ap = {};
    std::memcpy(ap.ap.ssid, setup_ssid, sizeof(setup_ssid));
    ap.ap.ssid_len = sizeof(setup_ssid) - 1;
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.max_connection = 4;

    auto result = setup_netif ? ESP_OK : create_network_interface(true, setup_netif);
    if (result == ESP_OK) result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (result == ESP_OK) result = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (result == ESP_OK) result = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (result != ESP_OK) return fail_start(result);
    xEventGroupClearBits(connection_events, ap_started);
    service_state.store(WifiServiceState::StartingProvisioning);
    service_status.store(ESP_ERR_NOT_FINISHED);
    phase_started = xTaskGetTickCount();
    result = esp_wifi_start();
    if (result != ESP_OK) return fail_start(result);
    wifi_started = true;

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    result = httpd_start(&setup_server, &config);
    if (result != ESP_OK) return fail_start(result);
    const httpd_uri_t routes[] = {
        {"/", HTTP_GET, show_setup, nullptr},
        {"/scan", HTTP_GET, scan_networks, nullptr},
        {"/connect", HTTP_POST, connect_network, nullptr},
    };
    for (const auto &route : routes) {
        result = httpd_register_uri_handler(setup_server, &route);
        if (result != ESP_OK) return fail_start(result);
    }
    setup_routes_ready = true;
    return ESP_OK;
}
} // namespace

namespace espos::startup {

WifiServiceState wifi_service_state() noexcept { return service_state.load(); }
esp_err_t wifi_service_status() noexcept { return service_status.load(); }

esp_err_t start_wifi_service()
{
    if (service_state.load() != WifiServiceState::NotStarted) return ESP_ERR_INVALID_STATE;
    service_state.store(WifiServiceState::Starting);
    service_status.store(ESP_ERR_NOT_FINISHED);
    auto result = nvs_flash_init();
    if (result == ESP_OK) result = esp_netif_init();
    if (result != ESP_OK) return fail_start(result);
    result = esp_event_loop_create_default();
    // The default loop is shared platform infrastructure; adopt an existing
    // loop, and never delete it when this service stops.
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return fail_start(result);
    if (!connection_events) connection_events = xEventGroupCreateStatic(&connection_event_storage);
    if (!connection_events) return fail_start(ESP_ERR_NO_MEM);
    xEventGroupClearBits(connection_events, connected | disconnected | ap_started);

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    result = esp_wifi_init(&config);
    if (result != ESP_OK) return fail_start(result); // Includes missing P4 radio backend.
    wifi_initialized = true;
    result = esp_wifi_set_mode(WIFI_MODE_STA);
    if (result != ESP_OK) return fail_start(result);
    result = create_network_interface(false, station_netif);
    if (result != ESP_OK) return fail_start(result);
    station_event_netif.store(station_netif);
    result = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                 provisioning_event, nullptr, &ip_handler);
    if (result == ESP_OK) result = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                                                      provisioning_event, nullptr, &disconnect_handler);
    // Observe both AP transitions through a wildcard instance. The handler
    // ignores station events already handled by the instance above.
    if (result == ESP_OK) result = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                                      ap_event, nullptr, &ap_handler);
    if (result != ESP_OK) return fail_start(result);
    wifi_config_t station = {};
    result = esp_wifi_get_config(WIFI_IF_STA, &station);
    if (result != ESP_OK) return fail_start(result);
    if (station.sta.ssid[0] == 0) return start_setup_ap();

    service_state.store(WifiServiceState::Connecting);
    phase_started = xTaskGetTickCount();
    result = esp_wifi_start();
    if (result != ESP_OK) return fail_start(result);
    wifi_started = true;
    if (esp_wifi_connect() != ESP_OK) return start_setup_ap();
    return ESP_OK;
}

esp_err_t poll_wifi_service()
{
    const auto state = service_state.load();
    if (state == WifiServiceState::NotStarted || state == WifiServiceState::Stopping)
        return ESP_ERR_INVALID_STATE;
    if (state == WifiServiceState::Unavailable || state == WifiServiceState::Failed)
        return service_status.load();
    if (state == WifiServiceState::Starting) return ESP_ERR_NOT_FINISHED;
    const auto events = xEventGroupGetBits(connection_events);
    if (state == WifiServiceState::ProvisioningReady) {
        if ((events & ap_started) && setup_routes_ready) return ESP_OK;
        return fail_start(ESP_ERR_INVALID_STATE);
    }
    if (state == WifiServiceState::StartingProvisioning) {
        if ((events & ap_started) && setup_routes_ready) {
            service_state.store(WifiServiceState::ProvisioningReady);
            service_status.store(ESP_OK);
            ESP_LOGI("oobe", "ESP_OS_WIFI_READY: setup AP and HTTP portal ready");
            return ESP_OK;
        }
        if (static_cast<TickType_t>(xTaskGetTickCount() - phase_started) >= ap_timeout)
            return fail_start(ESP_ERR_TIMEOUT);
        return ESP_ERR_NOT_FINISHED;
    }
    esp_netif_ip_info_t address{};
    const bool station_has_ip = station_netif &&
        esp_netif_get_ip_info(station_netif, &address) == ESP_OK && address.ip.addr != 0;
    if ((events & connected) && !(events & disconnected) && station_has_ip) {
        if (!reconnect_handler) {
            const auto result = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                connect_saved_network, nullptr, &reconnect_handler);
            if (result != ESP_OK) return fail_start(result);
        }
        automatic_reconnect.store(true);
        service_state.store(WifiServiceState::StationReady);
        service_status.store(ESP_OK);
        return ESP_OK;
    }
    if (state == WifiServiceState::StationReady) {
        // Inspecting readiness after an actual disconnection must not report an
        // old GOT_IP as a live network. Existing SDK reconnect events continue.
        phase_started = xTaskGetTickCount();
        service_state.store(WifiServiceState::Connecting);
        service_status.store(ESP_ERR_NOT_FINISHED);
    }
    if ((events & disconnected) ||
        static_cast<TickType_t>(xTaskGetTickCount() - phase_started) >= connection_timeout) {
        const auto result = start_setup_ap();
        if (result != ESP_OK) return result;
    }
    return ESP_ERR_NOT_FINISHED;
}

bool wifi_service_ready() { return poll_wifi_service() == ESP_OK; }

esp_err_t stop_wifi_service()
{
    automatic_reconnect.store(false);
    station_event_netif.store(nullptr);
    service_state.store(WifiServiceState::Stopping);
    service_status.store(ESP_ERR_INVALID_STATE);
    if (setup_server) {
        const auto result = httpd_stop(setup_server);
        if (result != ESP_OK) return fail_start(result);
        setup_server = nullptr;
        setup_routes_ready = false;
    }
    if (wifi_started) {
        const auto result = esp_wifi_stop();
        if (result != ESP_OK && result != ESP_ERR_WIFI_NOT_STARTED) return fail_start(result);
        wifi_started = false;
    }
    // All callback targets are static. Keep fixed event-group storage alive;
    // unregistering an instance need not drain an already running other-core
    // callback, and freeing that storage here would otherwise be unsafe.
    const struct Registration { esp_event_base_t base; int32_t id; esp_event_handler_instance_t* instance; }
        registrations[] = {{WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &reconnect_handler},
                           {IP_EVENT, IP_EVENT_STA_GOT_IP, &ip_handler},
                           {WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &disconnect_handler},
                           {WIFI_EVENT, ESP_EVENT_ANY_ID, &ap_handler}};
    for (const auto& entry : registrations) {
        if (!*entry.instance) continue;
        const auto result = esp_event_handler_instance_unregister(entry.base, entry.id, *entry.instance);
        if (result != ESP_OK) return fail_start(result);
        *entry.instance = nullptr;
    }
    if (wifi_initialized) {
        const auto result = esp_wifi_deinit();
        if (result != ESP_OK) return fail_start(result);
        wifi_initialized = false;
    }
    if (setup_netif) { esp_netif_destroy_default_wifi(setup_netif); setup_netif = nullptr; }
    if (station_netif) { esp_netif_destroy_default_wifi(station_netif); station_netif = nullptr; }
    if (connection_events) xEventGroupClearBits(connection_events, connected | disconnected | ap_started);
    setup_routes_ready = false;
    phase_started = 0;
    service_state.store(WifiServiceState::NotStarted);
    service_status.store(ESP_ERR_INVALID_STATE);
    return ESP_OK;
}
} // namespace espos::startup

void start_wifi()
{
    auto result = espos::startup::start_wifi_service();
    while (result == ESP_OK || result == ESP_ERR_NOT_FINISHED) {
        result = espos::startup::poll_wifi_service();
        if (result != ESP_ERR_NOT_FINISHED) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (result != ESP_OK) ESP_LOGE("oobe", "Wi-Fi did not become ready: %s", esp_err_to_name(result));
}

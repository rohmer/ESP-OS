#include <cstring>
#include <atomic>
#include <cstdint>
#include <algorithm>
#include <mutex>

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
#include "nvs.h"
#include "sdkconfig.h"

#ifdef ESPOS_START_KEYBOARD
#include "espos_keyboard/WifiSetup.h"
#endif

namespace espos::startup { esp_err_t advance_wifi_service(); }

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
// Low bit is usable station IP; upper bits identify this registration lifetime.
// Opaque generation cookies prevent an already-dispatched callback from an old
// start from resurrecting readiness after stop or a netif-address reuse.
std::atomic<std::uint32_t> station_ip_state{0};
std::uint32_t station_generation = 0; // Serialized lifecycle calls only.
esp_netif_t* station_netif = nullptr;
std::atomic<esp_netif_t*> station_event_netif{nullptr};
esp_netif_t* setup_netif = nullptr;
httpd_handle_t setup_server = nullptr;
esp_event_handler_instance_t ip_handler = nullptr;
esp_event_handler_instance_t lost_ip_handler = nullptr;
esp_event_handler_instance_t disconnect_handler = nullptr;
esp_event_handler_instance_t ap_handler = nullptr;
esp_event_handler_instance_t reconnect_handler = nullptr;
bool wifi_initialized = false;
bool wifi_started = false;
bool setup_routes_ready = false;
TickType_t phase_started = 0;
esp_err_t fail_start(esp_err_t error);
esp_err_t start_setup_ap();

void erase_secret(void* data, std::size_t bytes) {
    auto* cursor = static_cast<volatile unsigned char*>(data);
    while (bytes--) *cursor++ = 0;
}
struct SecretWiper {
    void* data;
    std::size_t bytes;
    ~SecretWiper() { erase_secret(data,bytes); }
};
bool valid_credentials(const std::uint8_t* ssid,std::size_t ssid_length,
                       const void* password,std::size_t password_length) {
    if (!ssid || !ssid_length || ssid_length>32 || password_length>64 ||
        (password_length && !password) || std::memchr(ssid,0,ssid_length) ||
        (password_length && std::memchr(password,0,password_length))) return false;
    if (password_length && password_length<8) return false;
    if (password_length==64) {
        const auto* text=static_cast<const unsigned char*>(password);
        for (std::size_t i=0;i<64;++i)
            if (!((text[i]>='0'&&text[i]<='9')||(text[i]>='a'&&text[i]<='f')||
                  (text[i]>='A'&&text[i]<='F'))) return false;
    }
    return true;
}

// Store one versioned blob so SSID and password are never loaded separately.
// Driver configuration remains RAM-only, including all unverified attempts.
// A mode switch followed by the same driver config is not our persistence API.
struct StoredWifiCredentials {
    std::uint8_t magic[4]{'E','S','W','F'};
    std::uint8_t version=1,ssid_length=0,password_length=0,reserved=0;
    std::uint8_t ssid[32]{},password[64]{};
};
static_assert(sizeof(StoredWifiCredentials)==104);
constexpr char credential_namespace[]="espos_wifi";
constexpr char credential_key[]="credentials";
constexpr char pending_key[]="pending";
std::mutex credential_mutex;
// Lifecycle-owned copies exist only while an unverified boot candidate runs.
wifi_config_t attempted_pending{}, verified_fallback{};
bool pending_attempt_active = false;

esp_err_t load_credentials_unlocked(const char* key, wifi_config_t& station) {
    nvs_handle_t handle{};
    auto result=nvs_open(credential_namespace,NVS_READONLY,&handle);
    if (result!=ESP_OK) return result;
    StoredWifiCredentials record{};
    const SecretWiper wipe{&record,sizeof(record)};
    std::size_t length=sizeof(record);
    result=nvs_get_blob(handle,key,&record,&length);
    nvs_close(handle);
    if (result==ESP_ERR_NVS_INVALID_LENGTH || result==ESP_ERR_NVS_TYPE_MISMATCH)
        return ESP_ERR_INVALID_RESPONSE;
    if (result!=ESP_OK) return result;
    if (length!=sizeof(record) || std::memcmp(record.magic,"ESWF",4) ||
        record.version!=1 || record.reserved ||
        !valid_credentials(record.ssid,record.ssid_length,record.password,record.password_length))
        return ESP_ERR_INVALID_RESPONSE;
    station={};
    std::memcpy(station.sta.ssid,record.ssid,record.ssid_length);
    std::memcpy(station.sta.password,record.password,record.password_length);
    return ESP_OK;
}
esp_err_t load_station_credentials(wifi_config_t& station) {
    const std::lock_guard lock(credential_mutex);
    return load_credentials_unlocked(credential_key,station);
}
bool same_station(const wifi_config_t& a, const wifi_config_t& b) {
    return !std::memcmp(a.sta.ssid,b.sta.ssid,sizeof(a.sta.ssid)) &&
           !std::memcmp(a.sta.password,b.sta.password,sizeof(a.sta.password));
}
esp_err_t clear_pending_unlocked(const wifi_config_t* expected = nullptr) {
    if (expected) {
        wifi_config_t queued{};
        const SecretWiper wipe{&queued,sizeof queued};
        auto result=load_credentials_unlocked(pending_key,queued);
        if (result==ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
        if (result!=ESP_OK) return result;
        // An authenticated caller may have queued a different candidate while
        // this boot was checking the old one. Preserve the newer request.
        if (!same_station(queued,*expected)) return ESP_OK;
    }
    nvs_handle_t handle{};
    auto result=nvs_open(credential_namespace,NVS_READWRITE,&handle);
    if (result!=ESP_OK) return result;
    result=nvs_erase_key(handle,pending_key);
    if (result==ESP_OK) result=nvs_commit(handle);
    else if (result==ESP_ERR_NVS_NOT_FOUND) result=ESP_OK;
    nvs_close(handle);
    return result;
}
esp_err_t save_station_credentials(const wifi_config_t& station, const wifi_config_t* expected_pending=nullptr) {
    const std::lock_guard lock(credential_mutex);
    StoredWifiCredentials record{};
    const SecretWiper wipe{&record,sizeof(record)};
    const auto ssid_length=strnlen(reinterpret_cast<const char*>(station.sta.ssid),32);
    const auto password_length=strnlen(reinterpret_cast<const char*>(station.sta.password),64);
    if (!valid_credentials(station.sta.ssid,ssid_length,station.sta.password,password_length))
        return ESP_ERR_INVALID_ARG;
    record.ssid_length=static_cast<std::uint8_t>(ssid_length);
    record.password_length=static_cast<std::uint8_t>(password_length);
    std::memcpy(record.ssid,station.sta.ssid,ssid_length);
    std::memcpy(record.password,station.sta.password,password_length);
    nvs_handle_t handle{};
    auto result=nvs_open(credential_namespace,NVS_READWRITE,&handle);
    if (result!=ESP_OK) return result;
    result=nvs_set_blob(handle,credential_key,&record,sizeof(record));
    if (result==ESP_OK) result=nvs_commit(handle);
    nvs_close(handle);
    // Commit the verified record first. A power cut before pending deletion
    // can only re-test an already working candidate; it cannot lose the old
    // verified record before a replacement was tested.
    if (result==ESP_OK) result=clear_pending_unlocked(expected_pending);
    if (result==ESP_OK) ESP_LOGI("oobe","Wi-Fi credentials saved to NVS");
    return result;
}

#ifdef ESPOS_START_KEYBOARD
using espos::keyboard::WifiSetupState;
using espos::keyboard::WifiSetupSnapshot;
using espos::keyboard::WifiSetupNetwork;
constexpr auto maximum_networks = espos::keyboard::wifi_setup_max_networks;
portMUX_TYPE setup_lock = portMUX_INITIALIZER_UNLOCKED;
WifiSetupSnapshot setup_snapshot;
std::atomic<bool> graphical_enabled{false};
bool graphical_running = false, graphical_busy = false;
std::atomic<bool> scan_finished{false};
bool scan_in_progress = false, submitted_connection = false;
TickType_t scan_started = 0;
wifi_config_t submitted_station{};
std::size_t submitted_ssid_length = 0;
wifi_ap_record_t scan_records[maximum_networks]{};
enum class SetupCommand { None, Scan, Connect };
struct Request {
    SetupCommand command = SetupCommand::None;
    std::uint8_t ssid[32]{};
    char password[64]{};
    std::size_t ssid_length = 0, password_length = 0;
} setup_request;
constexpr unsigned setup_stack_bytes = 6144;
alignas(portBYTE_ALIGNMENT) StackType_t setup_stack[setup_stack_bytes / sizeof(StackType_t)];
StaticTask_t setup_control;
TaskHandle_t setup_task = nullptr;

void setup_status_locked(const char* status) {
    const auto length=strnlen(status,sizeof(setup_snapshot.status)-1);
    std::memcpy(setup_snapshot.status,status,length);
    setup_snapshot.status[length]=0;
}
void publish_setup(WifiSetupState state, const char* status, esp_err_t error = ESP_OK) {
    portENTER_CRITICAL(&setup_lock);
    setup_snapshot.state = state;
    setup_snapshot.error = error;
    setup_status_locked(status);
    ++setup_snapshot.revision;
    portEXIT_CRITICAL(&setup_lock);
}
void graphical_snapshot(void*, WifiSetupSnapshot& output) {
    portENTER_CRITICAL(&setup_lock);
    output = setup_snapshot;
    portEXIT_CRITICAL(&setup_lock);
}
esp_err_t graphical_scan(void*) {
    portENTER_CRITICAL(&setup_lock);
    const auto state = setup_snapshot.state;
    const bool allowed = graphical_running && setup_request.command == SetupCommand::None &&
        !setup_snapshot.scanning && (state == WifiSetupState::ChooseNetwork || state == WifiSetupState::Error);
    if (allowed) {
        setup_request.command = SetupCommand::Scan;
        setup_snapshot.scanning = true;
        setup_snapshot.state = WifiSetupState::ChooseNetwork;
        setup_snapshot.error = ESP_OK;
        setup_status_locked("Scanning for networks...");
        ++setup_snapshot.revision;
    }
    portEXIT_CRITICAL(&setup_lock);
    if (allowed && setup_task) xTaskNotifyGive(setup_task);
    return allowed ? ESP_OK : ESP_ERR_INVALID_STATE;
}
esp_err_t graphical_connect(void*, const std::uint8_t* ssid, std::size_t ssid_length,
                            const char* password, std::size_t password_length) {
    if (!valid_credentials(ssid,ssid_length,password,password_length)) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&setup_lock);
    const auto state = setup_snapshot.state;
    bool allowed = graphical_running && setup_request.command == SetupCommand::None &&
        (state == WifiSetupState::ChooseNetwork || state == WifiSetupState::Error);
    bool invalid_password = false;
    if (allowed && password_length == 0) for (std::size_t i=0;i<setup_snapshot.network_count;++i) {
        const auto& network = setup_snapshot.networks[i];
        if (network.ssid_length == ssid_length && !std::memcmp(network.ssid,ssid,ssid_length) && network.secured)
            {allowed = false;invalid_password = true;}
    }
    if (allowed) {
        setup_request.command = SetupCommand::Connect;
        setup_request.ssid_length = ssid_length;
        setup_request.password_length = password_length;
        std::memcpy(setup_request.ssid,ssid,ssid_length);
        if (password_length) std::memcpy(setup_request.password,password,password_length);
        setup_snapshot.state = WifiSetupState::Connecting;
        setup_snapshot.error = ESP_OK;
        setup_status_locked("Checking connection...");
        ++setup_snapshot.revision;
    }
    portEXIT_CRITICAL(&setup_lock);
    if (allowed && setup_task) xTaskNotifyGive(setup_task);
    return allowed ? ESP_OK : invalid_password ? ESP_ERR_INVALID_ARG : ESP_ERR_INVALID_STATE;
}
void process_graphical();
void graphical_worker(void*) {
    for (;;) {
        process_graphical();
        portENTER_CRITICAL(&setup_lock);
        const bool running = graphical_running;
        portEXIT_CRITICAL(&setup_lock);
        ulTaskNotifyTake(pdTRUE, running ? std::max<TickType_t>(1,pdMS_TO_TICKS(20)) : portMAX_DELAY);
    }
}
esp_err_t finish_wifi_start(esp_err_t result) {
    if (result != ESP_OK || !graphical_enabled.load()) return result;
    if (!setup_task) setup_task = xTaskCreateStatic(graphical_worker,"wifi_setup",
        sizeof(setup_stack),nullptr,tskIDLE_PRIORITY+1,setup_stack,&setup_control);
    if (!setup_task) return fail_start(ESP_ERR_NO_MEM);
    portENTER_CRITICAL(&setup_lock);
    graphical_running = true;
    portEXIT_CRITICAL(&setup_lock);
    xTaskNotifyGive(setup_task);
    return ESP_OK;
}
esp_err_t park_graphical_worker() {
    portENTER_CRITICAL(&setup_lock);
    graphical_running = false;
    erase_secret(&setup_request,sizeof(setup_request));
    portEXIT_CRITICAL(&setup_lock);
    if (setup_task) xTaskNotifyGive(setup_task);
    const auto started = xTaskGetTickCount();
    for (;;) {
        portENTER_CRITICAL(&setup_lock);
        const bool busy = graphical_busy;
        portEXIT_CRITICAL(&setup_lock);
        if (!busy) break;
        if (static_cast<TickType_t>(xTaskGetTickCount()-started) >= pdMS_TO_TICKS(5000)) return ESP_ERR_TIMEOUT;
        vTaskDelay(1);
    }
    scan_in_progress = submitted_connection = false;
    scan_finished.store(false);
    erase_secret(&submitted_station,sizeof(submitted_station));
    portENTER_CRITICAL(&setup_lock);
    const auto revision = setup_snapshot.revision+1;
    setup_snapshot = {};
    setup_snapshot.revision = revision;
    portEXIT_CRITICAL(&setup_lock);
    return ESP_OK;
}
#else
esp_err_t finish_wifi_start(esp_err_t result) { return result; }
#endif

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
    const SecretWiper wipe_station{&station,sizeof(station)};
    const SecretWiper wipe_body{body,sizeof(body)};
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
    if (!valid_credentials(station.sta.ssid,ssid_length,station.sta.password,received-1-ssid_length))
        return httpd_resp_send_err(request,HTTPD_400_BAD_REQUEST,"Invalid Wi-Fi credentials");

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

    wifi_ap_record_t association{};
    if (!espos::startup::wifi_station_has_ip() || esp_wifi_sta_get_ap_info(&association)!=ESP_OK ||
        strnlen(reinterpret_cast<const char*>(association.ssid),32)!=ssid_length ||
        std::memcmp(association.ssid,station.sta.ssid,ssid_length))
        return httpd_resp_send_err(request,HTTPD_400_BAD_REQUEST,"The requested network is not connected");
    const esp_err_t saved = save_station_credentials(station);
    if (saved != ESP_OK) {
        esp_wifi_disconnect();
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save Wi-Fi credentials");
    }

    httpd_resp_sendstr(request, "Connected. Credentials saved. ESPOS is restarting.");
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

void set_station_ip(std::uint32_t generation, bool available)
{
    auto current = station_ip_state.load();
    while ((current >> 1) == generation && generation &&
           !station_ip_state.compare_exchange_weak(current, (generation << 1) | (available ? 1u : 0u))) {}
}

void provisioning_event(void *context, esp_event_base_t base, int32_t id, void *data)
{
    // Fixed storage remains alive after unregister, so an already-dispatched
    // callback can finish safely even when cleanup runs on another core.
    const auto generation = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(context));
    if (!generation || (station_ip_state.load() >> 1) != generation) return;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        if (!event || event->esp_netif != station_event_netif.load()) return;
        set_station_ip(generation, event->ip_info.ip.addr != 0);
        xEventGroupClearBits(connection_events, disconnected);
        xEventGroupSetBits(connection_events, connected);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        // ESP-IDF 6.1 posts the same esp_netif-bearing payload for lost IP.
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        if (!event || event->esp_netif != station_event_netif.load()) return;
        set_station_ip(generation, false);
        xEventGroupClearBits(connection_events, connected);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        set_station_ip(generation, false);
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
#ifdef ESPOS_START_KEYBOARD
    const auto generation = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(context));
    if (id == WIFI_EVENT_SCAN_DONE && graphical_enabled.load() && generation &&
        (station_ip_state.load() >> 1) == generation) scan_finished.store(true);
#endif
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
    station_ip_state.store(0);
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
    station_ip_state.fetch_and(~std::uint32_t{1});
    if (reconnect_handler) {
        const auto result = esp_event_handler_instance_unregister(
            WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, reconnect_handler);
        if (result != ESP_OK) return fail_start(result);
        reconnect_handler = nullptr;
    }
#ifdef ESPOS_START_KEYBOARD
    if (graphical_enabled.load()) {
        // The display supplies provisioning; no competing HTTP handler, AP or
        // portal task is needed. Keep the station running for async scans.
        auto result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
        if (result != ESP_OK) return fail_start(result);
        if (wifi_started) (void)esp_wifi_disconnect();
        else {
            result = esp_wifi_start();
            if (result != ESP_OK) return fail_start(result);
            wifi_started = true;
        }
        xEventGroupClearBits(connection_events, connected | disconnected);
        service_state.store(WifiServiceState::ProvisioningReady);
        service_status.store(ESP_ERR_NOT_FINISHED);
        publish_setup(WifiSetupState::ChooseNetwork,"Select your Wi-Fi network");
        return ESP_OK;
    }
#endif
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

esp_err_t reject_pending_and_restore_verified() {
    esp_err_t result;
    {
        const std::lock_guard lock(credential_mutex);
        result=clear_pending_unlocked(&attempted_pending);
    }
    pending_attempt_active=false;
    erase_secret(&attempted_pending,sizeof attempted_pending);
    if (result!=ESP_OK) return fail_start(result);
    automatic_reconnect.store(false);
    station_ip_state.fetch_and(~std::uint32_t{1});
    (void)esp_wifi_disconnect();
    xEventGroupClearBits(connection_events,connected|disconnected);
    wifi_config_t fallback=verified_fallback;
    const SecretWiper wipe{&fallback,sizeof fallback};
    erase_secret(&verified_fallback,sizeof verified_fallback);
    if (!fallback.sta.ssid[0]) return start_setup_ap();
    result=esp_wifi_set_config(WIFI_IF_STA,&fallback);
    if (result!=ESP_OK) return fail_start(result);
    phase_started=xTaskGetTickCount();
    service_state.store(espos::startup::WifiServiceState::Connecting);
    service_status.store(ESP_ERR_NOT_FINISHED);
#ifdef ESPOS_START_KEYBOARD
    if (graphical_enabled.load()) publish_setup(WifiSetupState::ConnectingSaved,"Trying previous saved network...");
#endif
    return esp_wifi_connect()==ESP_OK ? ESP_OK : start_setup_ap();
}

#ifdef ESPOS_START_KEYBOARD
void graphical_error(esp_err_t error, const char* message) {
    automatic_reconnect.store(false);
    submitted_connection = false;
    erase_secret(&submitted_station,sizeof(submitted_station));
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    (void)esp_wifi_disconnect();
    xEventGroupClearBits(connection_events, connected | disconnected);
    service_state.store(espos::startup::WifiServiceState::ProvisioningReady);
    service_status.store(ESP_ERR_NOT_FINISHED);
    publish_setup(WifiSetupState::Error,message,error);
}
void finish_scan() {
    std::uint16_t count = static_cast<std::uint16_t>(maximum_networks);
    auto result = esp_wifi_scan_get_ap_records(&count,scan_records);
    count=std::min<std::uint16_t>(count,static_cast<std::uint16_t>(maximum_networks));
    (void)esp_wifi_clear_ap_list();
    scan_in_progress = false;
    std::sort(scan_records,scan_records + (result == ESP_OK ? count : 0),
        [](const auto& left,const auto& right) {return left.rssi>right.rssi;});
    portENTER_CRITICAL(&setup_lock);
    setup_snapshot.scanning = false;
    if (result == ESP_OK) {
        setup_snapshot.network_count = 0;
        for (std::size_t i=0;i<count;++i) {
            const auto& input = scan_records[i];
            const auto length = strnlen(reinterpret_cast<const char*>(input.ssid),32);
            if (!length) continue;
            bool duplicate = false;
            for (std::size_t p=0;p<setup_snapshot.network_count;++p) {
                const auto& prior = setup_snapshot.networks[p];
                if (prior.ssid_length==length && !std::memcmp(prior.ssid,input.ssid,length)) {duplicate=true;break;}
            }
            if (duplicate) continue;
            auto& output = setup_snapshot.networks[setup_snapshot.network_count++];
            output = {};
            std::memcpy(output.ssid,input.ssid,length);
            output.ssid_length = static_cast<std::uint8_t>(length);
            output.rssi = input.rssi;
            output.secured = input.authmode != WIFI_AUTH_OPEN;
        }
    }
    portEXIT_CRITICAL(&setup_lock);
    publish_setup(result==ESP_OK?WifiSetupState::ChooseNetwork:WifiSetupState::Error,
        result==ESP_OK?(count?"Select your Wi-Fi network":"No networks found. Scan again or enter a network."):
        "Wi-Fi scan failed. Try scanning again.",result);
}
void process_graphical() {
    portENTER_CRITICAL(&setup_lock);
    if (!graphical_running) {portEXIT_CRITICAL(&setup_lock);return;}
    graphical_busy = true;
    Request request = setup_request;
    erase_secret(&setup_request,sizeof(setup_request));
    portEXIT_CRITICAL(&setup_lock);
    if (request.command == SetupCommand::Scan) {
        scan_finished.store(false);
        const auto result = esp_wifi_scan_start(nullptr,false);
        if (result == ESP_OK) {scan_in_progress = true;scan_started=xTaskGetTickCount();}
        else {
            portENTER_CRITICAL(&setup_lock);setup_snapshot.scanning=false;portEXIT_CRITICAL(&setup_lock);
            publish_setup(WifiSetupState::Error,"Wi-Fi scan failed. Try scanning again.",result);
        }
    } else if (request.command == SetupCommand::Connect) {
        if (scan_in_progress) {(void)esp_wifi_scan_stop();scan_in_progress=false;scan_finished.store(false);}
        portENTER_CRITICAL(&setup_lock);setup_snapshot.scanning=false;portEXIT_CRITICAL(&setup_lock);
        automatic_reconnect.store(false);
        (void)esp_wifi_disconnect();
        erase_secret(&submitted_station,sizeof(submitted_station));
        std::memcpy(submitted_station.sta.ssid,request.ssid,request.ssid_length);
        submitted_ssid_length=request.ssid_length;
        if (request.password_length) std::memcpy(submitted_station.sta.password,request.password,request.password_length);
        xEventGroupClearBits(connection_events,connected|disconnected);
        auto result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
        if (result==ESP_OK) result=esp_wifi_set_config(WIFI_IF_STA,&submitted_station);
        phase_started=xTaskGetTickCount();
        if (result==ESP_OK) result=esp_wifi_connect();
        if (result==ESP_OK) submitted_connection=true;
        else graphical_error(result,"Could not start connection. Check the network and try again.");
    }
    erase_secret(&request,sizeof(request));
    if (scan_in_progress && scan_finished.exchange(false)) finish_scan();
    if(scan_in_progress && static_cast<TickType_t>(xTaskGetTickCount()-scan_started)>=pdMS_TO_TICKS(15000)) {
        (void)esp_wifi_scan_stop();scan_in_progress=false;
        portENTER_CRITICAL(&setup_lock);setup_snapshot.scanning=false;portEXIT_CRITICAL(&setup_lock);
        publish_setup(WifiSetupState::Error,"Wi-Fi scan timed out. Try scanning again.",ESP_ERR_TIMEOUT);
    }
    if (submitted_connection) {
        const auto events=xEventGroupGetBits(connection_events);
        wifi_ap_record_t association{};
        const bool matching_network=(events&connected) && !(events&disconnected) &&
            espos::startup::wifi_station_has_ip() && esp_wifi_sta_get_ap_info(&association)==ESP_OK &&
            strnlen(reinterpret_cast<const char*>(association.ssid),32)==submitted_ssid_length &&
            !std::memcmp(association.ssid,submitted_station.sta.ssid,submitted_ssid_length);
        if (matching_network) {
            publish_setup(WifiSetupState::Saving,"Saving Wi-Fi credentials...");
            auto result=ESP_OK;
            if (!reconnect_handler) result=esp_event_handler_instance_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,
                connect_saved_network,nullptr,&reconnect_handler);
            if (result==ESP_OK) result=save_station_credentials(submitted_station);
            if (result!=ESP_OK) graphical_error(result,"Connected, but credentials could not be saved. Try again.");
            else if (!espos::startup::wifi_station_has_ip())
                graphical_error(ESP_FAIL,"Connection was lost while saving. Please try again.");
            else {
                submitted_connection=false;
                erase_secret(&submitted_station,sizeof(submitted_station));
                automatic_reconnect.store(true);
                service_state.store(espos::startup::WifiServiceState::StationReady);
                service_status.store(ESP_OK);
                publish_setup(WifiSetupState::Connected,"Connected. Continuing startup...");
            }
        } else if ((events&disconnected) ||
            static_cast<TickType_t>(xTaskGetTickCount()-phase_started)>=connection_timeout)
            graphical_error(ESP_FAIL,"Could not connect. Check the password and try again.");
    } else {
        const auto state=service_state.load();
        if (state==espos::startup::WifiServiceState::StationReady && !espos::startup::wifi_station_has_ip()) {
            phase_started=xTaskGetTickCount();
            xEventGroupClearBits(connection_events,disconnected);
            service_state.store(espos::startup::WifiServiceState::Connecting);
            service_status.store(ESP_ERR_NOT_FINISHED);
            publish_setup(WifiSetupState::ConnectingSaved,"Reconnecting to saved network...");
        } else if (state==espos::startup::WifiServiceState::Connecting || state==espos::startup::WifiServiceState::StationReady) {
            const auto result=espos::startup::advance_wifi_service();
            if (result==ESP_OK && service_state.load()==espos::startup::WifiServiceState::StationReady) {
                portENTER_CRITICAL(&setup_lock);const bool changed=setup_snapshot.state!=WifiSetupState::Connected;portEXIT_CRITICAL(&setup_lock);
                if(changed) publish_setup(WifiSetupState::Connected,"Connected");
            }
        }
    }
    portENTER_CRITICAL(&setup_lock);graphical_busy=false;portEXIT_CRITICAL(&setup_lock);
}
#endif
} // namespace

namespace espos::startup {

WifiServiceState wifi_service_state() noexcept { return service_state.load(); }
esp_err_t wifi_service_status() noexcept { return service_status.load(); }
bool wifi_station_has_ip() noexcept { return (station_ip_state.load() & 1u) != 0; }

void set_wifi_graphical_provisioning(bool enabled)
{
#ifdef ESPOS_START_KEYBOARD
    if(service_state.load()!=WifiServiceState::NotStarted) return;
    graphical_enabled.store(enabled);
    espos::keyboard::configure_wifi_setup_backend({nullptr,graphical_snapshot,graphical_scan,graphical_connect});
    publish_setup(WifiSetupState::Inactive,"");
#else
    (void)enabled;
#endif
}

#ifdef ESPOS_WIFI_SETUP_TESTING
void process_wifi_setup_once_for_test() {
#ifdef ESPOS_START_KEYBOARD
    process_graphical();
#endif
}
#endif

esp_err_t start_wifi_service()
{
    if (service_state.load() != WifiServiceState::NotStarted) return ESP_ERR_INVALID_STATE;
    if (station_generation == 0x7fffffffu) return ESP_ERR_INVALID_STATE;
    station_ip_state.store(++station_generation << 1);
    service_state.store(WifiServiceState::Starting);
    service_status.store(ESP_ERR_NOT_FINISHED);
#ifdef ESPOS_START_KEYBOARD
    if(graphical_enabled.load()) publish_setup(WifiSetupState::ConnectingSaved,"Connecting to saved network...");
#endif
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
    auto* context = reinterpret_cast<void*>(static_cast<std::uintptr_t>(station_generation));
    result = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                 provisioning_event, context, &ip_handler);
    if (result == ESP_OK) result = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP,
                                                                      provisioning_event, context, &lost_ip_handler);
    if (result == ESP_OK) result = esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                                                      provisioning_event, context, &disconnect_handler);
    // Observe both AP transitions through a wildcard instance. The handler
    // ignores station events already handled by the instance above.
    if (result == ESP_OK) result = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                                      ap_event, context, &ap_handler);
    if (result != ESP_OK) return fail_start(result);
    wifi_config_t station = {};
    const SecretWiper wipe_station{&station,sizeof(station)};
    result = load_station_credentials(station);
    if (result==ESP_ERR_NVS_NOT_FOUND) {
        // Preserve credentials saved by earlier ESP-OS/ESP-IDF firmware.
        result=esp_wifi_get_config(WIFI_IF_STA,&station);
    } else if (result==ESP_ERR_INVALID_RESPONSE) {
        ESP_LOGW("oobe","Saved Wi-Fi credentials are invalid; setup is required");
        station={};
        result=ESP_OK;
    } else if (result==ESP_OK) ESP_LOGI("oobe","Wi-Fi credentials restored from NVS");
    if (result==ESP_OK) {
        wifi_config_t queued{};
        const SecretWiper wipe_queued{&queued,sizeof queued};
        const std::lock_guard lock(credential_mutex);
        const auto pending_result=load_credentials_unlocked(pending_key,queued);
        if (pending_result==ESP_OK) {
            verified_fallback=station;
            attempted_pending=queued;
            station=queued;
            pending_attempt_active=true;
        } else if (pending_result==ESP_ERR_INVALID_RESPONSE) {
            result=clear_pending_unlocked();
        } else if (pending_result!=ESP_ERR_NVS_NOT_FOUND) result=pending_result;
    }
    if (result==ESP_OK) result=esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (result==ESP_OK && station.sta.ssid[0]) result=esp_wifi_set_config(WIFI_IF_STA,&station);
    if (result != ESP_OK) return fail_start(result);
    if (station.sta.ssid[0] == 0) return finish_wifi_start(start_setup_ap());

    service_state.store(WifiServiceState::Connecting);
    phase_started = xTaskGetTickCount();
    result = esp_wifi_start();
    if (result != ESP_OK) return fail_start(result);
    wifi_started = true;
    if (esp_wifi_connect() != ESP_OK)
        return finish_wifi_start(pending_attempt_active ? reject_pending_and_restore_verified() : start_setup_ap());
    return finish_wifi_start(ESP_OK);
}

esp_err_t advance_wifi_service()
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
    bool matching_candidate=true;
    if (pending_attempt_active && (events&connected) && !(events&disconnected) && station_has_ip) {
        wifi_ap_record_t association{};
        const auto expected_length=strnlen(reinterpret_cast<const char*>(attempted_pending.sta.ssid),32);
        matching_candidate=esp_wifi_sta_get_ap_info(&association)==ESP_OK &&
            strnlen(reinterpret_cast<const char*>(association.ssid),32)==expected_length &&
            !std::memcmp(association.ssid,attempted_pending.sta.ssid,expected_length);
    }
    if ((events & connected) && !(events & disconnected) && station_has_ip && matching_candidate) {
        if (pending_attempt_active) {
            const auto saved=save_station_credentials(attempted_pending,&attempted_pending);
            if (saved!=ESP_OK) return fail_start(saved);
            pending_attempt_active=false;
            erase_secret(&attempted_pending,sizeof attempted_pending);
            erase_secret(&verified_fallback,sizeof verified_fallback);
        }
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
        const auto result = pending_attempt_active ? reject_pending_and_restore_verified() : start_setup_ap();
        if (result != ESP_OK) return result;
    }
    return ESP_ERR_NOT_FINISHED;
}

esp_err_t poll_wifi_service()
{
#ifdef ESPOS_START_KEYBOARD
    if(graphical_enabled.load()) {
        const auto status=service_status.load();
        return status==ESP_OK && !wifi_station_has_ip() ? ESP_ERR_NOT_FINISHED : status;
    }
#endif
    return advance_wifi_service();
}

bool wifi_service_ready() { return poll_wifi_service() == ESP_OK; }

esp_err_t queue_wifi_credentials(std::string_view ssid, std::string_view password) noexcept {
    if (!valid_credentials(reinterpret_cast<const std::uint8_t*>(ssid.data()),ssid.size(),
                           password.data(),password.size())) return ESP_ERR_INVALID_ARG;
    StoredWifiCredentials record{};
    const SecretWiper wipe{&record,sizeof record};
    record.ssid_length=static_cast<std::uint8_t>(ssid.size());
    record.password_length=static_cast<std::uint8_t>(password.size());
    std::memcpy(record.ssid,ssid.data(),ssid.size());
    if (!password.empty()) std::memcpy(record.password,password.data(),password.size());
    const std::lock_guard lock(credential_mutex);
    nvs_handle_t handle{};
    auto result=nvs_open(credential_namespace,NVS_READWRITE,&handle);
    if (result!=ESP_OK) return result;
    result=nvs_set_blob(handle,pending_key,&record,sizeof record);
    if (result==ESP_OK) result=nvs_commit(handle);
    nvs_close(handle);
    return result;
}

esp_err_t stop_wifi_service()
{
#ifdef ESPOS_START_KEYBOARD
    const auto parked=park_graphical_worker();
    if(parked!=ESP_OK) return parked; // Retain SDK resources until the worker retires.
#endif
    automatic_reconnect.store(false);
    station_ip_state.store(0);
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
                           {IP_EVENT, IP_EVENT_STA_LOST_IP, &lost_ip_handler},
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
    pending_attempt_active = false;
    erase_secret(&attempted_pending,sizeof attempted_pending);
    erase_secret(&verified_fallback,sizeof verified_fallback);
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

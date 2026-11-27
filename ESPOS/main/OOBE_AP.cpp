#include <cstring>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {
constexpr EventBits_t connected = BIT0;
constexpr EventBits_t disconnected = BIT1;
constexpr TickType_t connection_timeout = pdMS_TO_TICKS(25000);
EventGroupHandle_t connection_events;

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

void provisioning_event(void *, esp_event_base_t base, int32_t id, void *)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(connection_events, connected);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupSetBits(connection_events, disconnected);
    }
}

void start_setup_ap()
{
    constexpr char setup_ssid[] = "ESPOS-Setup";
    wifi_config_t ap = {};
    std::memcpy(ap.ap.ssid, setup_ssid, sizeof(setup_ssid));
    ap.ap.ssid_len = sizeof(setup_ssid) - 1;
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.max_connection = 4;

    esp_netif_create_default_wifi_ap();
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());

    httpd_handle_t server = nullptr;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    const httpd_uri_t routes[] = {
        {"/", HTTP_GET, show_setup, nullptr},
        {"/scan", HTTP_GET, scan_networks, nullptr},
        {"/connect", HTTP_POST, connect_network, nullptr},
    };
    for (const auto &route : routes) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
    }
}

void connect_saved_network(void *, esp_event_base_t, int32_t, void *)
{
    esp_wifi_connect();
}
}  // namespace

void start_wifi()
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    const auto status = esp_wifi_init(&config);
#ifdef CONFIG_IDF_TARGET_ESP32P4
    if (status == ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW("oobe", "No remote Wi-Fi backend available. Skipping Wi-Fi setup");
        return;
    }
#endif
    ESP_ERROR_CHECK(status);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    esp_netif_create_default_wifi_sta();

    connection_events = xEventGroupCreate();
    ESP_ERROR_CHECK(connection_events ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, provisioning_event, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, provisioning_event, nullptr));

    wifi_config_t station = {};
    ESP_ERROR_CHECK(esp_wifi_get_config(WIFI_IF_STA, &station));
    if (station.sta.ssid[0] == 0) {
        start_setup_ap();
        return;
    }

    ESP_ERROR_CHECK(esp_wifi_start());
    if (esp_wifi_connect() == ESP_OK) {
        const EventBits_t outcome = xEventGroupWaitBits(connection_events, connected | disconnected,
                                                       pdTRUE, pdFALSE, connection_timeout);
        if ((outcome & connected) && !(outcome & disconnected)) {
            ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                                       connect_saved_network, nullptr));
            return;
        }
    }

    ESP_ERROR_CHECK(esp_wifi_stop());
    start_setup_ap();
}

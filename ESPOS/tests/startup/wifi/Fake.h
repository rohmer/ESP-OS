#pragma once
#include "FakeSdk.h"
#include <map>
#include <string>
#include <vector>
namespace fake {
extern std::map<std::string,unsigned> calls;
extern std::string failure;
extern esp_err_t failure_code;
extern bool saved_network,ap_event_immediate,connection_immediate,loop_created,driver_initialized,driver_started,server_running;
extern TickType_t now;
extern int mode;
extern unsigned registrations,netifs;
extern esp_netif_t sta,ap;
extern std::vector<httpd_uri_t> routes;
extern std::vector<wifi_ap_record_t> scan_results;
extern wifi_config_t last_station;
extern unsigned flash_writes;
extern int storage;
extern std::string associated_ssid;
extern std::vector<unsigned char> persisted_credentials,pending_credentials,queued_credentials,http_body;
extern unsigned nvs_handles,driver_flash_writes;
extern std::size_t http_cursor;
extern bool restart_throws;
struct Reboot {};
void reset();
void emit(esp_event_base_t,int,void* =nullptr);
void got_ip();
struct SavedHandler {esp_event_handler_t function=nullptr;void* argument=nullptr;};
SavedHandler capture(esp_event_base_t,int);
void dispatch(const SavedHandler&,esp_event_base_t,int,void* =nullptr);
esp_err_t call(const char*);
}

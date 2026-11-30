#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
using esp_err_t=int;
constexpr esp_err_t ESP_OK=0, ESP_FAIL=-1, ESP_ERR_NO_MEM=0x101, ESP_ERR_INVALID_ARG=0x102,
 ESP_ERR_INVALID_STATE=0x103, ESP_ERR_NOT_FOUND=0x105, ESP_ERR_NOT_SUPPORTED=0x106,
 ESP_ERR_TIMEOUT=0x107, ESP_ERR_INVALID_RESPONSE=0x108, ESP_ERR_NOT_FINISHED=0x10C, ESP_ERR_WIFI_NOT_STARTED=0x3002;
constexpr esp_err_t ESP_ERR_NVS_NOT_FOUND=0x1102,ESP_ERR_NVS_TYPE_MISMATCH=0x1103,ESP_ERR_NVS_INVALID_LENGTH=0x110c;
using nvs_handle_t=std::uint32_t;
enum nvs_open_mode_t { NVS_READONLY,NVS_READWRITE };
esp_err_t nvs_open(const char*,nvs_open_mode_t,nvs_handle_t*);
esp_err_t nvs_get_blob(nvs_handle_t,const char*,void*,std::size_t*);
esp_err_t nvs_set_blob(nvs_handle_t,const char*,const void*,std::size_t);
esp_err_t nvs_erase_key(nvs_handle_t,const char*);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
using TickType_t=std::uint32_t; using EventBits_t=std::uint32_t;
constexpr int pdTRUE=1,pdFALSE=0;
constexpr EventBits_t BIT0=1,BIT1=2,BIT2=4;
#define pdMS_TO_TICKS(ms) static_cast<TickType_t>(ms)
struct StaticEventGroup_t{EventBits_t bits=0;};
using EventGroupHandle_t=StaticEventGroup_t*;
EventGroupHandle_t xEventGroupCreateStatic(StaticEventGroup_t*);
EventBits_t xEventGroupClearBits(EventGroupHandle_t,EventBits_t);
EventBits_t xEventGroupSetBits(EventGroupHandle_t,EventBits_t);
EventBits_t xEventGroupGetBits(EventGroupHandle_t);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t,EventBits_t,int,int,TickType_t);
TickType_t xTaskGetTickCount(); void vTaskDelay(TickType_t);
using portMUX_TYPE=std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(mux) (mux)->lock()
#define portEXIT_CRITICAL(mux) (mux)->unlock()
using StackType_t=std::uint32_t;
struct StaticTask_t {int unused=0;};
using TaskHandle_t=StaticTask_t*;
constexpr int portBYTE_ALIGNMENT=8,tskIDLE_PRIORITY=0;
constexpr TickType_t portMAX_DELAY=0xffffffffu;
TaskHandle_t xTaskCreateStatic(void(*)(void*),const char*,std::size_t,void*,unsigned,StackType_t*,StaticTask_t*);
void xTaskNotifyGive(TaskHandle_t);
std::uint32_t ulTaskNotifyTake(int,TickType_t);
using esp_event_base_t=const char*;
extern const char* IP_EVENT; extern const char* WIFI_EVENT;
constexpr int IP_EVENT_STA_GOT_IP=1, WIFI_EVENT_STA_DISCONNECTED=2,WIFI_EVENT_AP_START=3,WIFI_EVENT_AP_STOP=4;
constexpr int IP_EVENT_STA_LOST_IP=5;
constexpr int WIFI_EVENT_SCAN_DONE=6;
constexpr int ESP_EVENT_ANY_ID=-1;
using esp_event_handler_t=void(*)(void*,esp_event_base_t,int32_t,void*);
using esp_event_handler_instance_t=void*;
esp_err_t esp_event_loop_create_default();
esp_err_t esp_event_handler_instance_register(esp_event_base_t,int32_t,esp_event_handler_t,void*,esp_event_handler_instance_t*);
esp_err_t esp_event_handler_instance_unregister(esp_event_base_t,int32_t,esp_event_handler_instance_t);
struct esp_netif_t{bool ap=false;bool live=false;std::uint32_t ip=0;};
struct esp_netif_config_t{bool ap;};
#define ESP_NETIF_DEFAULT_WIFI_STA() esp_netif_config_t{false}
#define ESP_NETIF_DEFAULT_WIFI_AP() esp_netif_config_t{true}
struct esp_netif_ip_info_t{struct{std::uint32_t addr;}ip;};
struct ip_event_got_ip_t{esp_netif_t* esp_netif;esp_netif_ip_info_t ip_info{};};
esp_err_t esp_netif_init();esp_netif_t* esp_netif_new(const esp_netif_config_t*);
esp_err_t esp_netif_attach_wifi_ap(esp_netif_t*);esp_err_t esp_netif_attach_wifi_station(esp_netif_t*);
esp_err_t esp_wifi_set_default_wifi_ap_handlers();esp_err_t esp_wifi_set_default_wifi_sta_handlers();
void esp_netif_destroy_default_wifi(void*);
esp_err_t esp_netif_get_ip_info(esp_netif_t*,esp_netif_ip_info_t*);
struct wifi_init_config_t{int reserved=0;};
#define WIFI_INIT_CONFIG_DEFAULT() wifi_init_config_t{}
struct wifi_config_t{struct{unsigned char ssid[32];unsigned char password[64];}sta;struct{unsigned char ssid[32];unsigned char ssid_len;unsigned char channel;int authmode;unsigned char max_connection;}ap;};
struct wifi_ap_record_t{unsigned char ssid[33]{};std::int8_t rssi=-127;int authmode=0;};
constexpr int WIFI_AUTH_OPEN=0,WIFI_STORAGE_RAM=0,WIFI_STORAGE_FLASH=1,WIFI_MODE_STA=1,WIFI_MODE_APSTA=2,WIFI_IF_STA=0,WIFI_IF_AP=1;
esp_err_t esp_wifi_init(const wifi_init_config_t*);esp_err_t esp_wifi_deinit();
esp_err_t esp_wifi_start();esp_err_t esp_wifi_stop();esp_err_t esp_wifi_connect();esp_err_t esp_wifi_disconnect();
esp_err_t esp_wifi_set_mode(int);esp_err_t esp_wifi_set_storage(int);
esp_err_t esp_wifi_set_config(int,const wifi_config_t*);esp_err_t esp_wifi_get_config(int,wifi_config_t*);
esp_err_t esp_wifi_scan_start(void*,bool);esp_err_t esp_wifi_scan_get_ap_num(std::uint16_t*);esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t*);esp_err_t esp_wifi_clear_ap_list();
esp_err_t esp_wifi_scan_get_ap_records(std::uint16_t*,wifi_ap_record_t*);esp_err_t esp_wifi_scan_stop();
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*);
esp_err_t nvs_flash_init();
using httpd_handle_t=void*;
struct httpd_req_t{std::size_t content_len;};
using httpd_uri_func=esp_err_t(*)(httpd_req_t*);
struct httpd_uri_t{const char* uri;int method;httpd_uri_func handler;void* user_ctx;};
struct httpd_config_t{int unused=0;};
#define HTTPD_DEFAULT_CONFIG() httpd_config_t{}
constexpr int HTTP_GET=0,HTTP_POST=1,HTTPD_500_INTERNAL_SERVER_ERROR=500,HTTPD_400_BAD_REQUEST=400,HTTPD_RESP_USE_STRLEN=-1;
esp_err_t httpd_start(httpd_handle_t*,const httpd_config_t*);esp_err_t httpd_stop(httpd_handle_t);
esp_err_t httpd_register_uri_handler(httpd_handle_t,const httpd_uri_t*);
esp_err_t httpd_resp_set_type(httpd_req_t*,const char*);esp_err_t httpd_resp_send(httpd_req_t*,const char*,int);
esp_err_t httpd_resp_send_err(httpd_req_t*,int,const char*);esp_err_t httpd_resp_send_chunk(httpd_req_t*,const char*,std::size_t);esp_err_t httpd_resp_sendstr(httpd_req_t*,const char*);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t*,const char*,char*,std::size_t);int httpd_req_recv(httpd_req_t*,char*,std::size_t);
[[noreturn]]void esp_restart();const char* esp_err_to_name(esp_err_t);
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)

#include "Fake.h"
#include <cassert>
#include <cstring>
#include <algorithm>
const char* IP_EVENT="ip";const char* WIFI_EVENT="wifi";
namespace {void require(bool condition){if(!condition)std::abort();}std::string staged_key;bool staged_erase{};}
namespace fake{
std::vector<unsigned char> persisted_credentials,pending_credentials,queued_credentials,http_body;
unsigned nvs_handles=0,driver_flash_writes=0;
std::size_t http_cursor=0;
bool restart_throws=false;
std::map<std::string,unsigned> calls;
std::string failure;esp_err_t failure_code=ESP_FAIL;
bool saved_network=true,ap_event_immediate=false,connection_immediate=false,loop_created=false,driver_initialized=false,driver_started=false,server_running=false;
TickType_t now=0;int mode=WIFI_MODE_STA;unsigned registrations=0,netifs=0;
esp_netif_t sta,ap;std::vector<httpd_uri_t> routes;
std::vector<wifi_ap_record_t> scan_results;
wifi_config_t last_station{};unsigned flash_writes=0;int storage=WIFI_STORAGE_RAM;
std::string associated_ssid;
struct Handler{esp_event_base_t base;int id;esp_event_handler_t fn;void*arg;bool live;};
Handler handlers[12]{};
void reset(){assert(registrations==0&&netifs==0&&!driver_initialized&&!server_running&&nvs_handles==0);calls.clear();failure.clear();failure_code=ESP_FAIL;saved_network=true;ap_event_immediate=false;connection_immediate=false;now=0;mode=WIFI_MODE_STA;routes.clear();scan_results.clear();last_station={};flash_writes=0;storage=WIFI_STORAGE_RAM;associated_ssid.clear();persisted_credentials.clear();pending_credentials.clear();queued_credentials.clear();staged_key.clear();staged_erase=false;http_body.clear();http_cursor=0;driver_flash_writes=0;restart_throws=false;sta={};ap={};for(auto&h:handlers)h={};}
esp_err_t call(const char*name){++calls[name];if(failure==name){failure.clear();return failure_code;}return ESP_OK;}
void emit(esp_event_base_t base,int id,void*data){for(auto&h:handlers)if(h.live&&h.base==base&&(h.id==id||h.id==ESP_EVENT_ANY_ID))h.fn(h.arg,base,id,data);}
void got_ip(){sta.ip=0x01020304;ip_event_got_ip_t data{&sta,{{sta.ip}}};emit(IP_EVENT,IP_EVENT_STA_GOT_IP,&data);}
SavedHandler capture(esp_event_base_t base,int id){for(const auto&h:handlers)if(h.live&&h.base==base&&h.id==id)return {h.fn,h.arg};return {};}
void dispatch(const SavedHandler&handler,esp_event_base_t base,int id,void*data){if(handler.function)handler.function(handler.argument,base,id,data);}
}
EventGroupHandle_t xEventGroupCreateStatic(StaticEventGroup_t*s){if(fake::call("event_group")!=ESP_OK)return nullptr;s->bits=0;return s;}
EventBits_t xEventGroupClearBits(EventGroupHandle_t s,EventBits_t b){assert(s);auto old=s->bits;s->bits&=~b;return old;}
EventBits_t xEventGroupSetBits(EventGroupHandle_t s,EventBits_t b){assert(s);return s->bits|=b;}
EventBits_t xEventGroupGetBits(EventGroupHandle_t s){assert(s);return s->bits;}
EventBits_t xEventGroupWaitBits(EventGroupHandle_t s,EventBits_t b,int clear,int,TickType_t t){auto result=s->bits&b;if(!result)fake::now+=t;if(clear)s->bits&=~result;return result;}
TickType_t xTaskGetTickCount(){return fake::now;}void vTaskDelay(TickType_t t){fake::now+=t;}
TaskHandle_t xTaskCreateStatic(void(*)(void*),const char*,std::size_t,void*,unsigned,StackType_t*,StaticTask_t*c){return fake::call("create_task")==ESP_OK?c:nullptr;}
void xTaskNotifyGive(TaskHandle_t){}std::uint32_t ulTaskNotifyTake(int,TickType_t){return 0;}
esp_err_t esp_event_loop_create_default(){auto e=fake::call("event_loop");if(e!=ESP_OK)return e;if(fake::loop_created)return ESP_ERR_INVALID_STATE;fake::loop_created=true;return ESP_OK;}
esp_err_t esp_event_handler_instance_register(esp_event_base_t b,int32_t id,esp_event_handler_t fn,void*arg,esp_event_handler_instance_t*out){auto e=fake::call("register");if(e==ESP_OK&&b==IP_EVENT&&id==IP_EVENT_STA_LOST_IP)e=fake::call("register_lost");if(e!=ESP_OK)return e;for(auto&h:fake::handlers)if(!h.live){h={b,id,fn,arg,true};*out=&h;++fake::registrations;return ESP_OK;}return ESP_ERR_NO_MEM;}
esp_err_t esp_event_handler_instance_unregister(esp_event_base_t,int32_t,esp_event_handler_instance_t instance){auto e=fake::call("unregister");if(e!=ESP_OK)return e;auto*h=static_cast<fake::Handler*>(instance);assert(h&&h->live);h->live=false;--fake::registrations;return ESP_OK;}
esp_err_t nvs_flash_init(){return fake::call("nvs");}esp_err_t esp_netif_init(){return fake::call("netif_init");}
esp_netif_t* esp_netif_new(const esp_netif_config_t*c){if(fake::call("netif_new")!=ESP_OK)return nullptr;auto*p=c->ap?&fake::ap:&fake::sta;assert(!p->live);*p={c->ap,true,0};++fake::netifs;return p;}
esp_err_t esp_netif_attach_wifi_ap(esp_netif_t*){return fake::call("attach_ap");}esp_err_t esp_netif_attach_wifi_station(esp_netif_t*){return fake::call("attach_sta");}
esp_err_t esp_wifi_set_default_wifi_ap_handlers(){return fake::call("default_ap_handlers");}esp_err_t esp_wifi_set_default_wifi_sta_handlers(){return fake::call("default_sta_handlers");}
void esp_netif_destroy_default_wifi(void*vp){auto*p=static_cast<esp_netif_t*>(vp);assert(p&&p->live);p->live=false;--fake::netifs;(void)fake::call("netif_destroy");}
esp_err_t esp_netif_get_ip_info(esp_netif_t*p,esp_netif_ip_info_t*out){auto e=fake::call("ip_info");if(e!=ESP_OK)return e;assert(p&&p->live);out->ip.addr=p->ip;return ESP_OK;}
esp_err_t esp_wifi_init(const wifi_init_config_t*){auto e=fake::call("wifi_init");if(e==ESP_OK){assert(!fake::driver_initialized);fake::driver_initialized=true;}return e;}
esp_err_t esp_wifi_deinit(){auto e=fake::call("wifi_deinit");if(e==ESP_OK){assert(fake::driver_initialized&&!fake::driver_started);fake::driver_initialized=false;}return e;}
esp_err_t esp_wifi_set_mode(int m){auto e=fake::call("mode");if(e==ESP_OK)fake::mode=m;return e;}
esp_err_t esp_wifi_start(){auto e=fake::call("wifi_start");if(e==ESP_OK){fake::driver_started=true;if(fake::mode==WIFI_MODE_APSTA&&fake::ap_event_immediate)fake::emit(WIFI_EVENT,WIFI_EVENT_AP_START);}return e;}
esp_err_t esp_wifi_stop(){auto e=fake::call("wifi_stop");if(e==ESP_OK){assert(fake::driver_started);fake::driver_started=false;if(fake::mode==WIFI_MODE_APSTA)fake::emit(WIFI_EVENT,WIFI_EVENT_AP_STOP);}return e;}
esp_err_t esp_wifi_connect(){auto e=fake::call("connect");if(e==ESP_OK&&fake::connection_immediate)fake::got_ip();return e;}
esp_err_t esp_wifi_disconnect(){fake::sta.ip=0;fake::emit(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);return fake::call("disconnect");}
esp_err_t esp_wifi_set_storage(int value){auto e=fake::call("storage");if(e==ESP_OK)fake::storage=value;return e;}
esp_err_t esp_wifi_set_config(int interface,const wifi_config_t*value){auto e=fake::call("set_config");if(e==ESP_OK&&interface==WIFI_IF_STA){fake::last_station=*value;if(fake::storage==WIFI_STORAGE_FLASH){++fake::driver_flash_writes;++fake::flash_writes;}}return e;}
esp_err_t esp_wifi_get_config(int,wifi_config_t*c){auto e=fake::call("get_config");if(e==ESP_OK&&fake::saved_network)c->sta.ssid[0]='x';return e;}
esp_err_t httpd_start(httpd_handle_t*out,const httpd_config_t*){auto e=fake::call("http_start");if(e==ESP_OK){fake::server_running=true;*out=&fake::server_running;}return e;}
esp_err_t httpd_stop(httpd_handle_t){auto e=fake::call("http_stop");if(e==ESP_OK){assert(fake::server_running);fake::server_running=false;}return e;}
esp_err_t httpd_register_uri_handler(httpd_handle_t,const httpd_uri_t*r){auto e=fake::call("route");if(e==ESP_OK)fake::routes.push_back(*r);return e;}
esp_err_t esp_wifi_scan_start(void*,bool blocking){return blocking?ESP_FAIL:fake::call("scan_start");}esp_err_t esp_wifi_scan_get_ap_num(std::uint16_t*out){*out=0;return ESP_OK;}esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t*){return ESP_FAIL;}esp_err_t esp_wifi_clear_ap_list(){return ESP_OK;}
esp_err_t esp_wifi_scan_get_ap_records(std::uint16_t*count,wifi_ap_record_t*records){auto e=fake::call("scan_records");if(e==ESP_OK){*count=static_cast<std::uint16_t>(std::min<std::size_t>(*count,fake::scan_results.size()));std::copy_n(fake::scan_results.begin(),*count,records);}return e;}
esp_err_t esp_wifi_scan_stop(){return fake::call("scan_stop");}
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*record){auto result=fake::call("ap_info");if(result!=ESP_OK)return result;*record={};if(fake::associated_ssid.empty())std::memcpy(record->ssid,fake::last_station.sta.ssid,32);else std::memcpy(record->ssid,fake::associated_ssid.data(),std::min<std::size_t>(32,fake::associated_ssid.size()));return ESP_OK;}
esp_err_t httpd_resp_set_type(httpd_req_t*,const char*){return ESP_OK;}esp_err_t httpd_resp_send(httpd_req_t*,const char*,int){return ESP_OK;}esp_err_t httpd_resp_send_err(httpd_req_t*,int,const char*){return ESP_FAIL;}esp_err_t httpd_resp_send_chunk(httpd_req_t*,const char*,std::size_t){return ESP_OK;}esp_err_t httpd_resp_sendstr(httpd_req_t*,const char*){return ESP_OK;}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t*,const char*,char* out,std::size_t capacity){constexpr char value[]="application/octet-stream";if(capacity<sizeof(value))return ESP_FAIL;std::memcpy(out,value,sizeof(value));return ESP_OK;}
int httpd_req_recv(httpd_req_t*,char* out,std::size_t capacity){auto count=std::min(capacity,fake::http_body.size()-fake::http_cursor);if(!count)return -1;std::memcpy(out,fake::http_body.data()+fake::http_cursor,count);fake::http_cursor+=count;return static_cast<int>(count);}
[[noreturn]]void esp_restart(){if(fake::restart_throws)throw fake::Reboot{};std::abort();}const char* esp_err_to_name(esp_err_t){return "fake-error";}

esp_err_t nvs_open(const char* name,nvs_open_mode_t mode,nvs_handle_t* out){
 require(std::strcmp(name,"espos_wifi")==0&&fake::nvs_handles==0);
 auto status=fake::call(mode==NVS_READONLY?"nvs_open_read":"nvs_open_write");
 if(status!=ESP_OK)return status;
 if(mode==NVS_READONLY&&fake::persisted_credentials.empty()&&fake::queued_credentials.empty())return ESP_ERR_NVS_NOT_FOUND;
 *out=1;++fake::nvs_handles;return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t handle,const char* key,void* out,std::size_t* length){
 require(handle==1&&fake::nvs_handles==1&&(std::strcmp(key,"credentials")==0||std::strcmp(key,"pending")==0));
 auto status=fake::call("nvs_get_blob");if(status!=ESP_OK)return status;
 const auto& record=std::strcmp(key,"pending")==0?fake::queued_credentials:fake::persisted_credentials;
 if(record.empty())return ESP_ERR_NVS_NOT_FOUND;
 auto capacity=*length;*length=record.size();
 if(!out)return ESP_OK;if(capacity<*length)return ESP_ERR_NVS_INVALID_LENGTH;
 std::memcpy(out,record.data(),*length);return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle,const char* key,const void* data,std::size_t length){
 require(handle==1&&fake::nvs_handles==1&&(std::strcmp(key,"credentials")==0||std::strcmp(key,"pending")==0));
 auto status=fake::call(std::strcmp(key,"pending")==0?"queue_credentials":"save_credentials");if(status==ESP_OK)status=fake::call("nvs_set_blob");
 if(status==ESP_OK){auto* bytes=static_cast<const unsigned char*>(data);fake::pending_credentials.assign(bytes,bytes+length);staged_key=key;staged_erase=false;}
 return status;
}
esp_err_t nvs_erase_key(nvs_handle_t handle,const char* key){
 require(handle==1&&fake::nvs_handles==1&&std::strcmp(key,"pending")==0);
 auto status=fake::call("erase_pending");if(status!=ESP_OK)return status;
 if(fake::queued_credentials.empty())return ESP_ERR_NVS_NOT_FOUND;
 staged_key=key;staged_erase=true;return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle){
 require(handle==1&&fake::nvs_handles==1);auto status=fake::call("nvs_commit");
 if(status==ESP_OK){auto& record=staged_key=="pending"?fake::queued_credentials:fake::persisted_credentials;if(staged_erase)record.clear();else record=fake::pending_credentials;++fake::flash_writes;}return status;
}
void nvs_close(nvs_handle_t handle){require(handle==1&&fake::nvs_handles==1);--fake::nvs_handles;fake::pending_credentials.clear();staged_key.clear();staged_erase=false;}

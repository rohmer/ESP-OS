#include "WifiStartup.h"
#include "Fake.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <atomic>
#include <thread>
using namespace espos::startup;
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"WiFi check failed line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
void clean(){CHECK(stop_wifi_service()==ESP_OK);CHECK(wifi_service_state()==WifiServiceState::NotStarted);CHECK(!wifi_station_has_ip());CHECK(fake::registrations==0&&fake::netifs==0&&!fake::driver_initialized&&!fake::driver_started&&!fake::server_running);}
void station(){fake::reset();CHECK(start_wifi_service()==ESP_OK);CHECK(start_wifi_service()==ESP_ERR_INVALID_STATE);CHECK(wifi_service_state()==WifiServiceState::Connecting);CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED&&!wifi_service_ready());
 esp_netif_t other;ip_event_got_ip_t wrong{&other};fake::emit(IP_EVENT,IP_EVENT_STA_GOT_IP,&wrong);CHECK(!wifi_service_ready());
 ip_event_got_ip_t no_address{&fake::sta};fake::emit(IP_EVENT,IP_EVENT_STA_GOT_IP,&no_address);CHECK(!wifi_service_ready());
 fake::got_ip();CHECK(wifi_service_ready());CHECK(wifi_station_has_ip());CHECK(wifi_service_state()==WifiServiceState::StationReady&&wifi_service_status()==ESP_OK);CHECK(fake::calls["http_start"]==0);CHECK(fake::registrations==5);clean();}
void ap(){fake::reset();fake::saved_network=false;CHECK(start_wifi_service()==ESP_OK);CHECK(fake::server_running&&fake::routes.size()==3);CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);CHECK(wifi_service_state()==WifiServiceState::StartingProvisioning);
 CHECK(std::strcmp(fake::routes[0].uri,"/")==0&&std::strcmp(fake::routes[1].uri,"/scan")==0&&std::strcmp(fake::routes[2].uri,"/connect")==0);
 fake::emit(WIFI_EVENT,WIFI_EVENT_AP_START);CHECK(poll_wifi_service()==ESP_OK&&wifi_service_ready());CHECK(wifi_service_state()==WifiServiceState::ProvisioningReady);
 fake::emit(WIFI_EVENT,WIFI_EVENT_AP_STOP);CHECK(poll_wifi_service()==ESP_ERR_INVALID_STATE);CHECK(!wifi_service_ready());clean();}
void timeout(){fake::reset();fake::now=std::numeric_limits<TickType_t>::max()-10000;fake::ap_event_immediate=true;CHECK(start_wifi_service()==ESP_OK);fake::now+=24999;CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);fake::now+=1;CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);CHECK(fake::calls["wifi_stop"]==1&&fake::calls["http_start"]==1);CHECK(wifi_service_ready());clean();
 fake::reset();fake::saved_network=false;CHECK(start_wifi_service()==ESP_OK);fake::now+=5000;CHECK(poll_wifi_service()==ESP_ERR_TIMEOUT&&poll_wifi_service()==ESP_ERR_TIMEOUT);CHECK(!wifi_service_ready());clean();
 fake::reset();CHECK(start_wifi_service()==ESP_OK);fake::emit(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED&&fake::server_running);clean();}
void errors(){for(const char*op:{"nvs","netif_init","event_loop","wifi_init","mode","netif_new","attach_sta","default_sta_handlers","register","register_lost","get_config","wifi_start"}){fake::reset();fake::failure=op;auto status=start_wifi_service();CHECK(status!=ESP_OK);CHECK(poll_wifi_service()==status&&poll_wifi_service()==status);CHECK(!wifi_service_ready());clean();}
 for(const char*op:{"attach_ap","default_ap_handlers","storage","set_config","http_start","route"}){fake::reset();fake::saved_network=false;fake::failure=op;CHECK(start_wifi_service()!=ESP_OK);CHECK(!wifi_service_ready());clean();}}
void rollback(){for(const char*op:{"http_stop","wifi_stop","unregister","wifi_deinit"}){fake::reset();fake::saved_network=false;fake::ap_event_immediate=true;CHECK(start_wifi_service()==ESP_OK&&wifi_service_ready());fake::failure=op;CHECK(stop_wifi_service()==ESP_FAIL);CHECK(wifi_service_state()==WifiServiceState::Failed);CHECK(poll_wifi_service()==ESP_FAIL);clean();}}
void restart(){fake::reset();fake::connection_immediate=true;CHECK(start_wifi_service()==ESP_OK&&wifi_service_ready());clean();CHECK(start_wifi_service()==ESP_OK&&wifi_service_ready());clean();CHECK(stop_wifi_service()==ESP_OK);CHECK(fake::loop_created);}
void unsupported(){fake::reset();fake::failure="wifi_init";fake::failure_code=ESP_ERR_NOT_SUPPORTED;CHECK(start_wifi_service()==ESP_ERR_NOT_SUPPORTED);CHECK(wifi_service_state()==WifiServiceState::Unavailable);CHECK(poll_wifi_service()==ESP_ERR_NOT_SUPPORTED&&!wifi_service_ready());clean();}
void live_ip(){
 fake::reset();CHECK(!wifi_station_has_ip());CHECK(start_wifi_service()==ESP_OK);CHECK(!wifi_station_has_ip());
 esp_netif_t other;ip_event_got_ip_t foreign{&other,{{42}}};fake::emit(IP_EVENT,IP_EVENT_STA_GOT_IP,&foreign);CHECK(!wifi_station_has_ip());
 ip_event_got_ip_t zero{&fake::sta};fake::emit(IP_EVENT,IP_EVENT_STA_GOT_IP,&zero);CHECK(!wifi_station_has_ip());
 fake::got_ip();CHECK(wifi_service_ready()&&wifi_station_has_ip());
 const auto queries=fake::calls["ip_info"];for(unsigned i=0;i<1000;++i)CHECK(wifi_station_has_ip());CHECK(fake::calls["ip_info"]==queries);
 fake::emit(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);CHECK(!wifi_station_has_ip());CHECK(wifi_service_state()==WifiServiceState::StationReady);
 fake::got_ip();CHECK(wifi_station_has_ip()); // No readiness polling after startup.
 fake::emit(IP_EVENT,IP_EVENT_STA_LOST_IP,&foreign);CHECK(wifi_station_has_ip());
 fake::emit(IP_EVENT,IP_EVENT_STA_LOST_IP,&zero);CHECK(!wifi_station_has_ip());
 fake::got_ip();CHECK(wifi_station_has_ip());clean();
}
void retired_events(){
 fake::reset();fake::connection_immediate=true;CHECK(start_wifi_service()==ESP_OK&&wifi_service_ready()&&wifi_station_has_ip());
 const auto got=fake::capture(IP_EVENT,IP_EVENT_STA_GOT_IP),lost=fake::capture(IP_EVENT,IP_EVENT_STA_LOST_IP),
  disconnected=fake::capture(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);
 CHECK(got.function&&lost.function&&disconnected.function);ip_event_got_ip_t event{&fake::sta,{{42}}};
 clean();fake::dispatch(got,IP_EVENT,IP_EVENT_STA_GOT_IP,&event);CHECK(!wifi_station_has_ip());
 fake::connection_immediate=false;CHECK(start_wifi_service()==ESP_OK);fake::dispatch(got,IP_EVENT,IP_EVENT_STA_GOT_IP,&event);CHECK(!wifi_station_has_ip());
 fake::got_ip();CHECK(wifi_station_has_ip());fake::dispatch(lost,IP_EVENT,IP_EVENT_STA_LOST_IP,&event);CHECK(wifi_station_has_ip());
 fake::dispatch(disconnected,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);CHECK(wifi_station_has_ip());
 std::atomic<bool> running{true};std::atomic<unsigned> reads{0};std::thread reader([&]{while(running){(void)wifi_station_has_ip();++reads;}});
 clean();running=false;reader.join();CHECK(!wifi_station_has_ip());
}
void portal_persistent() {
 fake::reset();fake::saved_network=false;fake::ap_event_immediate=true;
 CHECK(start_wifi_service()==ESP_OK&&wifi_service_ready());
 const char* ssid="portal-network";const char* password="portal-password";
 fake::http_body.push_back(static_cast<unsigned char>(std::strlen(ssid)));
 fake::http_body.insert(fake::http_body.end(),ssid,ssid+std::strlen(ssid));
 fake::http_body.insert(fake::http_body.end(),password,password+std::strlen(password));
 httpd_req_t request{fake::http_body.size()};
 fake::connection_immediate=true;fake::restart_throws=true;
 bool restarted=false;
 try {fake::routes.at(2).handler(&request);}catch(const fake::Reboot&){restarted=true;}
 CHECK(restarted&&fake::flash_writes==1&&fake::driver_flash_writes==0&&fake::nvs_handles==0);
 const auto stored=fake::persisted_credentials;CHECK(!stored.empty());clean();
 fake::reset();fake::saved_network=false;fake::persisted_credentials=stored;fake::connection_immediate=true;
 CHECK(start_wifi_service()==ESP_OK&&wifi_service_ready());
 CHECK(std::memcmp(fake::last_station.sta.ssid,ssid,std::strlen(ssid))==0);
 CHECK(std::memcmp(fake::last_station.sta.password,password,std::strlen(password))==0);
 CHECK(fake::calls["get_config"]==0&&fake::calls["http_start"]==0&&fake::flash_writes==0);clean();
}
void storage_errors() {
 for(const char* operation:{"nvs_open_read","nvs_get_blob"}) {
  fake::reset();fake::persisted_credentials.assign(104,0);fake::failure=operation;
  CHECK(start_wifi_service()==ESP_FAIL&&wifi_service_status()==ESP_FAIL);
  CHECK(fake::nvs_handles==0&&fake::calls["connect"]==0);clean();
 }
}
int main(int argc,char**argv){CHECK(argc==2);if(!std::strcmp(argv[1],"station"))station();else if(!std::strcmp(argv[1],"ap"))ap();else if(!std::strcmp(argv[1],"timeout"))timeout();else if(!std::strcmp(argv[1],"errors"))errors();else if(!std::strcmp(argv[1],"rollback"))rollback();else if(!std::strcmp(argv[1],"restart"))restart();else if(!std::strcmp(argv[1],"unsupported"))unsupported();else if(!std::strcmp(argv[1],"live_ip"))live_ip();else if(!std::strcmp(argv[1],"retired_events"))retired_events();else if(!std::strcmp(argv[1],"portal_persistent"))portal_persistent();else if(!std::strcmp(argv[1],"storage_errors"))storage_errors();else CHECK(false);std::printf("WiFi startup: %u checks passed\n",checks);}

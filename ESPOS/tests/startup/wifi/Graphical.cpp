#include "WifiStartup.h"
#include "espos_keyboard/WifiSetup.h"
#include "Fake.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

using namespace espos::startup;
using namespace espos::keyboard;
namespace { WifiSetupBackend backend; unsigned checks=0; }
namespace espos::keyboard {
void configure_wifi_setup_backend(const WifiSetupBackend& value) {backend=value;}
}
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"Graphical Wi-Fi check failed line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
WifiSetupSnapshot snapshot(){WifiSetupSnapshot result;backend.snapshot(backend.context,result);return result;}
void pump(){process_wifi_setup_once_for_test();}
void begin(bool saved=false){fake::reset();fake::saved_network=saved;set_wifi_graphical_provisioning(true);CHECK(start_wifi_service()==ESP_OK);CHECK(backend.snapshot&&backend.scan&&backend.connect);CHECK(!fake::server_running&&fake::netifs==1);}
void finish(){CHECK(stop_wifi_service()==ESP_OK);CHECK(snapshot().state==WifiSetupState::Inactive);CHECK(fake::netifs==0&&fake::registrations==0&&!fake::driver_initialized);}
esp_err_t connect(const char* ssid="network",const char* password="password"){return backend.connect(nullptr,reinterpret_cast<const std::uint8_t*>(ssid),std::strlen(ssid),password,std::strlen(password));}
void saved(){begin(true);CHECK(snapshot().state==WifiSetupState::ConnectingSaved);CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);fake::got_ip();CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);pump();CHECK(snapshot().state==WifiSetupState::Connected);CHECK(poll_wifi_service()==ESP_OK&&wifi_station_has_ip());CHECK(fake::flash_writes==0);finish();}
wifi_ap_record_t network(const char* name,int rssi,int authentication=1){wifi_ap_record_t record{};std::memcpy(record.ssid,name,std::min<std::size_t>(std::strlen(name),32));record.rssi=static_cast<std::int8_t>(rssi);record.authmode=authentication;return record;}
void networks(){begin();CHECK(snapshot().state==WifiSetupState::ChooseNetwork);CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);CHECK(backend.scan(nullptr)==ESP_OK);CHECK(fake::calls["scan_start"]==0);pump();CHECK(fake::calls["scan_start"]==1&&snapshot().scanning);CHECK(backend.scan(nullptr)==ESP_ERR_INVALID_STATE);
 fake::scan_results={network("weak",-80),network("network",-20),network("network",-40),network("open",-10,0),network("",-1)};fake::emit(WIFI_EVENT,WIFI_EVENT_SCAN_DONE);pump();const auto result=snapshot();CHECK(result.network_count==3&&!result.scanning);CHECK(result.networks[0].rssi==-10&&!result.networks[0].secured);CHECK(result.networks[1].rssi==-20&&result.networks[1].secured);CHECK(connect("network","")==ESP_ERR_INVALID_ARG);CHECK(connect("open","")==ESP_OK);pump();CHECK(fake::flash_writes==0);finish();}
void retry(){begin();CHECK(connect()==ESP_OK);CHECK(fake::calls["connect"]==0);pump();CHECK(snapshot().state==WifiSetupState::Connecting&&poll_wifi_service()==ESP_ERR_NOT_FINISHED);CHECK(fake::flash_writes==0);fake::emit(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);pump();CHECK(snapshot().state==WifiSetupState::Error&&!wifi_station_has_ip());CHECK(fake::flash_writes==0&&poll_wifi_service()==ESP_ERR_NOT_FINISHED);fake::connection_immediate=true;CHECK(connect()==ESP_OK);pump();CHECK(snapshot().state==WifiSetupState::Connected&&poll_wifi_service()==ESP_OK);CHECK(fake::flash_writes==1);finish();}
void storage(){begin();CHECK(connect()==ESP_OK);pump();fake::got_ip();CHECK(wifi_station_has_ip()&&poll_wifi_service()==ESP_ERR_NOT_FINISHED);fake::failure="save_credentials";pump();CHECK(snapshot().state==WifiSetupState::Error&&poll_wifi_service()==ESP_ERR_NOT_FINISHED);CHECK(fake::flash_writes==0&&!wifi_station_has_ip());CHECK(snapshot().error==ESP_FAIL);fake::connection_immediate=true;CHECK(connect()==ESP_OK);pump();CHECK(snapshot().state==WifiSetupState::Connected&&fake::flash_writes==1);finish();}
void timeout(){begin();CHECK(connect()==ESP_OK);pump();fake::now+=24999;pump();CHECK(snapshot().state==WifiSetupState::Connecting);fake::now+=1;pump();CHECK(snapshot().state==WifiSetupState::Error&&fake::flash_writes==0);finish();}
void scan_timeout(){begin();CHECK(backend.scan(nullptr)==ESP_OK);pump();fake::now+=15000;pump();CHECK(snapshot().state==WifiSetupState::Error&&!snapshot().scanning);CHECK(backend.scan(nullptr)==ESP_OK);pump();fake::emit(WIFI_EVENT,WIFI_EVENT_SCAN_DONE);pump();CHECK(snapshot().state==WifiSetupState::ChooseNetwork);finish();}
void validation(){begin();CHECK(connect("network","short")==ESP_ERR_INVALID_ARG);char bytes[65];std::memset(bytes,'g',64);bytes[64]=0;CHECK(connect("network",bytes)==ESP_ERR_INVALID_ARG);std::memset(bytes,'a',64);CHECK(connect("12345678901234567890123456789012",bytes)==ESP_OK);pump();CHECK(std::memcmp(fake::last_station.sta.password,bytes,64)==0);CHECK(std::memcmp(fake::last_station.sta.ssid,"12345678901234567890123456789012",32)==0);CHECK(fake::flash_writes==0);finish();}
void disconnect(){begin();fake::connection_immediate=true;CHECK(connect()==ESP_OK);pump();CHECK(poll_wifi_service()==ESP_OK);fake::connection_immediate=false;fake::emit(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);pump();CHECK(snapshot().state==WifiSetupState::ConnectingSaved&&poll_wifi_service()==ESP_ERR_NOT_FINISHED);fake::now+=25000;pump();CHECK(snapshot().state==WifiSetupState::ChooseNetwork);CHECK(fake::flash_writes==1&&!fake::server_running);finish();}
void stop(){begin();CHECK(connect()==ESP_OK);pump();const auto old=fake::capture(IP_EVENT,IP_EVENT_STA_GOT_IP);finish();ip_event_got_ip_t ip{&fake::sta,{{42}}};fake::dispatch(old,IP_EVENT,IP_EVENT_STA_GOT_IP,&ip);pump();CHECK(!wifi_station_has_ip()&&snapshot().state==WifiSetupState::Inactive);CHECK(connect()==ESP_ERR_INVALID_STATE&&backend.scan(nullptr)==ESP_ERR_INVALID_STATE);CHECK(fake::flash_writes==0);}
void stale_ip(){begin();CHECK(connect()==ESP_OK);pump();fake::associated_ssid="other-network";fake::got_ip();pump();CHECK(snapshot().state==WifiSetupState::Connecting&&fake::flash_writes==0);CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);fake::associated_ssid="network";pump();CHECK(snapshot().state==WifiSetupState::Connected&&fake::flash_writes==1);finish();}
void persistent() {
 const char* names[]={"network","open","12345678901234567890123456789012"};
 const char* passwords[]={"password","","0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"};
 for(unsigned i=0;i<3;++i) {
  begin();fake::connection_immediate=true;CHECK(connect(names[i],passwords[i])==ESP_OK);pump();
  CHECK(snapshot().state==WifiSetupState::Connected&&fake::flash_writes==1);
  CHECK(fake::nvs_handles==0&&fake::driver_flash_writes==0&&fake::storage==WIFI_STORAGE_RAM);
  const auto stored=fake::persisted_credentials;CHECK(!stored.empty());finish();
  // Simulate loss of every RAM object and Wi-Fi driver config while retaining
  // only the committed NVS value. This must not fall back to an SDK saved SSID.
  fake::reset();fake::saved_network=false;fake::persisted_credentials=stored;
  set_wifi_graphical_provisioning(true);CHECK(start_wifi_service()==ESP_OK);
  CHECK(snapshot().state==WifiSetupState::ConnectingSaved);
  CHECK(std::memcmp(fake::last_station.sta.ssid,names[i],std::strlen(names[i]))==0);
  CHECK(std::memcmp(fake::last_station.sta.password,passwords[i],std::strlen(passwords[i]))==0);
  CHECK(fake::calls["get_config"]==0&&fake::calls["nvs_commit"]==0&&fake::flash_writes==0);
  fake::got_ip();pump();CHECK(poll_wifi_service()==ESP_OK&&snapshot().state==WifiSetupState::Connected);
  CHECK(fake::persisted_credentials==stored&&fake::nvs_handles==0);finish();
 }
}
void commit_failure() {
 for(const char* operation:{"nvs_open_write","nvs_set_blob","nvs_commit"}) {
  begin();fake::connection_immediate=true;fake::failure=operation;
  CHECK(connect()==ESP_OK);pump();CHECK(snapshot().state==WifiSetupState::Error);
  CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED&&fake::persisted_credentials.empty());
  CHECK(fake::nvs_handles==0&&fake::flash_writes==0&&fake::driver_flash_writes==0);
  CHECK(connect()==ESP_OK);pump();CHECK(snapshot().state==WifiSetupState::Connected);
  CHECK(fake::flash_writes==1&&!fake::persisted_credentials.empty());finish();
 }
}
void corrupt_record() {
 begin();fake::connection_immediate=true;CHECK(connect()==ESP_OK);pump();
 const auto good=fake::persisted_credentials;finish();CHECK(good.size()==104);
 for(unsigned kind=0;kind<8;++kind) {
  auto broken=good;
  if(kind==0)broken.resize(10);else if(kind==1)broken.push_back(0);
  else if(kind==2)broken[0]=0;else if(kind==3)broken[4]=2;
  else if(kind==4)broken[5]=0;else if(kind==5)broken[6]=65;
  else if(kind==6)broken[8]=0;else broken[7]=1;
  fake::reset();fake::persisted_credentials=broken;set_wifi_graphical_provisioning(true);
  CHECK(start_wifi_service()==ESP_OK&&snapshot().state==WifiSetupState::ChooseNetwork);
  CHECK(fake::calls["get_config"]==0&&fake::calls["connect"]==0);
  CHECK(fake::persisted_credentials==broken&&fake::nvs_handles==0);
  fake::connection_immediate=true;CHECK(connect()==ESP_OK);pump();
  CHECK(snapshot().state==WifiSetupState::Connected&&fake::persisted_credentials==good);finish();
 }
}
void pending_boot() {
 fake::reset();fake::saved_network=false;CHECK(queue_wifi_credentials("candidate","password")==ESP_OK);
 set_wifi_graphical_provisioning(true);fake::connection_immediate=true;CHECK(start_wifi_service()==ESP_OK);
 CHECK(snapshot().state==WifiSetupState::ConnectingSaved&&poll_wifi_service()==ESP_ERR_NOT_FINISHED);
 pump();CHECK(poll_wifi_service()==ESP_OK&&snapshot().state==WifiSetupState::Connected);
 CHECK(fake::persisted_credentials.size()==104&&fake::queued_credentials.empty());finish();
}
void pending_fallback() {
 fake::reset();fake::saved_network=false;CHECK(queue_wifi_credentials("old-network","old-password")==ESP_OK);
 fake::persisted_credentials=fake::queued_credentials;
 CHECK(queue_wifi_credentials("bad-network","bad-password")==ESP_OK);const auto old=fake::persisted_credentials;
 set_wifi_graphical_provisioning(true);CHECK(start_wifi_service()==ESP_OK);
 fake::now+=25000;pump();CHECK(snapshot().state==WifiSetupState::ConnectingSaved);
 CHECK(!std::memcmp(fake::last_station.sta.ssid,"old-network",11)&&fake::queued_credentials.empty());
 fake::got_ip();pump();CHECK(poll_wifi_service()==ESP_OK&&snapshot().state==WifiSetupState::Connected);
 CHECK(fake::persisted_credentials==old);finish();
}
void pending_ui() {
 begin();CHECK(queue_wifi_credentials("later-network","later-password")==ESP_OK);
 fake::connection_immediate=true;CHECK(connect("tested-network","tested-password")==ESP_OK);pump();
 CHECK(poll_wifi_service()==ESP_OK&&fake::queued_credentials.empty());finish();
}
int main(int argc,char**argv){CHECK(argc==2);if(!std::strcmp(argv[1],"saved"))saved();else if(!std::strcmp(argv[1],"networks"))networks();else if(!std::strcmp(argv[1],"retry"))retry();else if(!std::strcmp(argv[1],"storage"))storage();else if(!std::strcmp(argv[1],"timeout"))timeout();else if(!std::strcmp(argv[1],"scan_timeout"))scan_timeout();else if(!std::strcmp(argv[1],"validation"))validation();else if(!std::strcmp(argv[1],"disconnect"))disconnect();else if(!std::strcmp(argv[1],"stop"))stop();else if(!std::strcmp(argv[1],"stale_ip"))stale_ip();else if(!std::strcmp(argv[1],"persistent"))persistent();else if(!std::strcmp(argv[1],"commit_failure"))commit_failure();else if(!std::strcmp(argv[1],"corrupt_record"))corrupt_record();else if(!std::strcmp(argv[1],"pending_boot"))pending_boot();else if(!std::strcmp(argv[1],"pending_fallback"))pending_fallback();else if(!std::strcmp(argv[1],"pending_ui"))pending_ui();else CHECK(false);std::printf("Graphical Wi-Fi: %u checks passed\n",checks);}

#include "WifiStartup.h"
#include "Fake.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
using namespace espos::startup;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"Pending WiFi line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
void stop(){CHECK(stop_wifi_service()==ESP_OK);CHECK(!wifi_station_has_ip());CHECK(!fake::nvs_handles);}
std::vector<unsigned char> verified(){
    fake::reset();fake::saved_network=false;
    CHECK(queue_wifi_credentials("old-network","old-password")==ESP_OK);
    fake::connection_immediate=true;
    CHECK(start_wifi_service()==ESP_OK&&poll_wifi_service()==ESP_OK);
    CHECK(fake::queued_credentials.empty()&&fake::persisted_credentials.size()==104);
    const auto result=fake::persisted_credentials;stop();return result;
}
void prepare(){const auto old=verified();fake::reset();fake::saved_network=false;fake::persisted_credentials=old;}
bool station(const char* ssid){return !std::memcmp(fake::last_station.sta.ssid,ssid,std::strlen(ssid));}
void deferred(){
    prepare();fake::connection_immediate=true;CHECK(start_wifi_service()==ESP_OK&&poll_wifi_service()==ESP_OK);
    const auto old=fake::persisted_credentials;const auto connects=fake::calls["connect"],configs=fake::calls["set_config"];
    CHECK(queue_wifi_credentials("new-network","new-password")==ESP_OK);
    CHECK(fake::queued_credentials.size()==104&&fake::persisted_credentials==old);
    CHECK(fake::calls["connect"]==connects&&fake::calls["set_config"]==configs&&fake::calls["disconnect"]==0);
    CHECK(station("old-network")&&wifi_station_has_ip());stop();CHECK(!fake::queued_credentials.empty());
}
void promote(){
    prepare();const auto old=fake::persisted_credentials;
    CHECK(queue_wifi_credentials("new-network","new-password")==ESP_OK);
    CHECK(start_wifi_service()==ESP_OK&&station("new-network"));
    fake::associated_ssid="different-network";fake::got_ip();
    CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED&&fake::persisted_credentials==old&&!fake::queued_credentials.empty());
    fake::associated_ssid="new-network";
    CHECK(poll_wifi_service()==ESP_OK&&fake::queued_credentials.empty()&&fake::persisted_credentials!=old);
    const auto promoted=fake::persisted_credentials;stop();
    fake::reset();fake::saved_network=false;fake::persisted_credentials=promoted;fake::connection_immediate=true;
    CHECK(start_wifi_service()==ESP_OK&&poll_wifi_service()==ESP_OK&&station("new-network"));
    CHECK(fake::flash_writes==0);stop();
}
void fallback(){
    prepare();const auto old=fake::persisted_credentials;CHECK(queue_wifi_credentials("bad-network","bad-password")==ESP_OK);
    CHECK(start_wifi_service()==ESP_OK&&station("bad-network"));
    fake::now+=24999;CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED&&station("bad-network"));
    ++fake::now;CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED&&station("old-network"));
    CHECK(fake::queued_credentials.empty()&&fake::persisted_credentials==old&&fake::calls["http_start"]==0);
    fake::got_ip();CHECK(poll_wifi_service()==ESP_OK);stop();
    prepare();CHECK(queue_wifi_credentials("bad-network","bad-password")==ESP_OK);fake::failure="connect";
    CHECK(start_wifi_service()==ESP_OK&&station("old-network")&&fake::queued_credentials.empty());
    CHECK(fake::calls["connect"]==2);stop();
}
void empty_fallback(){
    fake::reset();fake::saved_network=false;fake::ap_event_immediate=true;
    CHECK(queue_wifi_credentials("bad-network","bad-password")==ESP_OK);CHECK(start_wifi_service()==ESP_OK);
    fake::emit(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED);
    CHECK(poll_wifi_service()==ESP_ERR_NOT_FINISHED);CHECK(poll_wifi_service()==ESP_OK);
    CHECK(fake::server_running&&fake::queued_credentials.empty()&&fake::persisted_credentials.empty());stop();
}
void commit_failure(){
    prepare();const auto old=fake::persisted_credentials;fake::failure="nvs_commit";
    CHECK(queue_wifi_credentials("new-network","new-password")==ESP_FAIL);
    CHECK(fake::queued_credentials.empty()&&fake::persisted_credentials==old);
    CHECK(queue_wifi_credentials("new-network","new-password")==ESP_OK);const auto pending=fake::queued_credentials;
    CHECK(start_wifi_service()==ESP_OK);fake::got_ip();fake::failure="nvs_commit";
    CHECK(poll_wifi_service()==ESP_FAIL&&fake::persisted_credentials==old&&fake::queued_credentials==pending);stop();
    fake::reset();fake::saved_network=false;fake::persisted_credentials=old;fake::queued_credentials=pending;fake::connection_immediate=true;
    CHECK(start_wifi_service()==ESP_OK&&poll_wifi_service()==ESP_OK&&fake::queued_credentials.empty());stop();
}
void newer_pending(){
    prepare();CHECK(queue_wifi_credentials("first-network","first-password")==ESP_OK);
    CHECK(start_wifi_service()==ESP_OK&&station("first-network"));
    CHECK(queue_wifi_credentials("second-network","second-password")==ESP_OK);const auto newer=fake::queued_credentials;
    fake::got_ip();CHECK(poll_wifi_service()==ESP_OK&&fake::queued_credentials==newer);
    const auto promoted=fake::persisted_credentials;stop();
    fake::reset();fake::saved_network=false;fake::persisted_credentials=promoted;fake::queued_credentials=newer;fake::connection_immediate=true;
    CHECK(start_wifi_service()==ESP_OK&&station("second-network")&&poll_wifi_service()==ESP_OK);stop();
}
void corrupt_pending(){
    prepare();const auto old=fake::persisted_credentials;fake::queued_credentials.assign(104,0);
    fake::connection_immediate=true;CHECK(start_wifi_service()==ESP_OK&&station("old-network")&&poll_wifi_service()==ESP_OK);
    CHECK(fake::queued_credentials.empty()&&fake::persisted_credentials==old);stop();
    prepare();fake::queued_credentials.assign(104,0);fake::failure="erase_pending";
    CHECK(start_wifi_service()==ESP_FAIL&&fake::queued_credentials.size()==104);stop();
}
void validation(){
    fake::reset();
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"","password"},{std::string(33,'s'),"password"},{"network","short"},{"network",std::string(65,'a')},{"network",std::string(64,'g')},{std::string("a\0b",3),"password"},{"network",std::string("password\0",9)}})
        CHECK(queue_wifi_credentials(item.first,item.second)==ESP_ERR_INVALID_ARG);
    CHECK(fake::calls["nvs_set_blob"]==0);
    CHECK(queue_wifi_credentials(std::string(32,'s'),std::string(64,'a'))==ESP_OK);
    CHECK(queue_wifi_credentials("open-network","")==ESP_OK);
    std::thread first([]{CHECK(queue_wifi_credentials("first-network","first-password")==ESP_OK);});
    std::thread second([]{CHECK(queue_wifi_credentials("second-network","second-password")==ESP_OK);});
    first.join();second.join();CHECK(fake::queued_credentials.size()==104&&!fake::nvs_handles);
    CHECK(fake::calls["connect"]==0&&fake::calls["set_config"]==0);
}
void portal_replaces(){
    fake::reset();fake::saved_network=false;fake::ap_event_immediate=true;
    CHECK(start_wifi_service()==ESP_OK&&poll_wifi_service()==ESP_OK);
    CHECK(queue_wifi_credentials("queued-network","queued-password")==ESP_OK);
    const char* ssid="tested-network";const char* password="tested-password";
    fake::http_body.push_back(static_cast<unsigned char>(std::strlen(ssid)));
    fake::http_body.insert(fake::http_body.end(),ssid,ssid+std::strlen(ssid));
    fake::http_body.insert(fake::http_body.end(),password,password+std::strlen(password));
    httpd_req_t request{fake::http_body.size()};fake::connection_immediate=true;fake::restart_throws=true;
    bool reboot=false;try{fake::routes.at(2).handler(&request);}catch(const fake::Reboot&){reboot=true;}
    CHECK(reboot&&fake::queued_credentials.empty()&&fake::persisted_credentials.size()==104);stop();
}
int main(int argc,char** argv){CHECK(argc==2);const std::string name=argv[1];
    if(name=="deferred")deferred();else if(name=="promote")promote();else if(name=="fallback")fallback();
    else if(name=="empty_fallback")empty_fallback();else if(name=="commit_failure")commit_failure();
    else if(name=="newer_pending")newer_pending();else if(name=="corrupt_pending")corrupt_pending();
    else if(name=="validation")validation();else if(name=="portal_replaces")portal_replaces();else CHECK(false);
    std::puts("Pending WiFi credentials: deferred update, verified promotion and fallback passed");
}

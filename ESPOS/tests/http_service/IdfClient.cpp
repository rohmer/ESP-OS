#include <http_service/Service.h>
#include "esp_http_client.h"
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace espos::http;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
namespace {struct Fixture {std::string body,uploaded,ca,url;std::size_t offset{};std::int64_t length{},now{},step{1000};int cleanups{},reads{};bool redirect{},skip{},rejectSink{};};Fixture fixture;}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t* c){fixture.url=c->url;fixture.ca=c->cert_pem?c->cert_pem:"";fixture.redirect=c->disable_auto_redirect;fixture.skip=c->skip_cert_common_name_check;CHECK(c->buffer_size==1024);return &fixture;}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t){fixture.cleanups++;return ESP_OK;}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t,const char*,const char*){return ESP_OK;}
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t,int n){CHECK(n>0&&n<=5000);return ESP_OK;}
esp_err_t esp_http_client_open(esp_http_client_handle_t,int){return ESP_OK;}
int esp_http_client_write(esp_http_client_handle_t,const char* s,int n){fixture.uploaded.append(s,static_cast<std::size_t>(n));return n;}
std::int64_t esp_http_client_fetch_headers(esp_http_client_handle_t){return fixture.length;}
int esp_http_client_get_status_code(esp_http_client_handle_t){return 200;}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t){return fixture.offset==fixture.body.size();}
int esp_http_client_read(esp_http_client_handle_t,char* out,int n){fixture.reads++;const auto left=fixture.body.size()-fixture.offset;const auto count=left<static_cast<std::size_t>(n)?left:static_cast<std::size_t>(n);std::memcpy(out,fixture.body.data()+fixture.offset,count);fixture.offset+=count;return static_cast<int>(count);}
std::int64_t esp_timer_get_time(){fixture.now+=fixture.step;return fixture.now;}
bool collect(void* context,Bytes b) noexcept {if(fixture.rejectSink)return false;static_cast<std::string*>(context)->append(reinterpret_cast<const char*>(b.data()),b.size());return true;}
int main(){
    Client client;Request request;request.url="https://fixture.invalid/api";request.caPem="-----BEGIN CERTIFICATE-----\nfixture\n-----END CERTIFICATE-----";request.maximumResponseBytes=5000;
    fixture={};fixture.body.assign(3000,'x');fixture.length=3000;std::string collected;auto result=client.perform(request,collect,&collected);CHECK(result&&result.bytes==3000&&collected==fixture.body&&fixture.reads==3&&fixture.cleanups==1&&fixture.redirect&&!fixture.skip&&fixture.ca==request.caPem);
    fixture={};fixture.body.assign(5001,'x');fixture.length=5001;CHECK(client.perform(request,collect,&collected).error==Error::TooLarge);CHECK(fixture.reads==0&&fixture.cleanups==1);
    fixture={};fixture.body.assign(5001,'x');fixture.length=0;CHECK(client.perform(request,collect,&collected).error==Error::TooLarge);CHECK(fixture.cleanups==1);
    fixture={};fixture.body="body";fixture.length=4;fixture.rejectSink=true;CHECK(client.perform(request,collect,&collected).error==Error::Callback);CHECK(fixture.cleanups==1);
    fixture={};fixture.body="body";fixture.length=4;fixture.step=3000000;CHECK(client.perform(request,collect,&collected).error==Error::Timeout);CHECK(fixture.cleanups==1);
    fixture={};fixture.body="done";fixture.length=4;request.method=Method::Put;const std::uint8_t bytes[]={0,1,2};request.body=bytes;CHECK(client.perform(request,collect,&collected));CHECK(fixture.uploaded.size()==3&&fixture.uploaded[0]==0);
    std::puts("IDF HTTP streaming, trust/hostname settings, deadlines, bounds, cleanup passed");
}

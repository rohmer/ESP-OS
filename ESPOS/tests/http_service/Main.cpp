#include <http_service/Service.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
using namespace espos::http;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
struct Fake final:Exchange {
    std::string input,output,type;std::size_t readCount{};int code{},finishes{};bool failRead{},failWrite{};
    std::ptrdiff_t read(std::span<std::uint8_t> b) noexcept override {readCount++;if(failRead)return -1;const auto n=b.size()<input.size()?b.size():input.size();std::memcpy(b.data(),input.data(),n);input.erase(0,n);return static_cast<std::ptrdiff_t>(n);}
    bool begin(int c,std::string_view t) noexcept override {code=c;type=t;return true;}
    bool write(Bytes b) noexcept override {if(failWrite)return false;output.append(reinterpret_cast<const char*>(b.data()),b.size());return true;}
    bool finish() noexcept override {finishes++;return true;}
};
struct HandlerState {int calls{};std::string path,query,body;};
Result handler(void* context,const RequestView& r,Responder& response) noexcept {auto& s=*static_cast<HandlerState*>(context);s.calls++;s.path=r.path;s.query=r.query;s.body.assign(reinterpret_cast<const char*>(r.body.data()),r.body.size());return response.write("{\"ok\":true}");}
bool sink(void*,Bytes) noexcept {return true;}
int main(){
    ServerConfig config;config.tls=false;config.port=8080;config.adminToken="0123456789abcdef0123456789abcdef";config.maximumRequestBytes=4;config.maximumResponseBytes=16;
    HandlerState state;Route routes[]={{"/api/settings",Method::Put,handler,&state}};Server server;
    auto invalid=config;invalid.adminToken="short";CHECK(server.configure(invalid,routes).error==Error::InvalidArgument);
    CHECK(server.configure(config,routes));Fake unauth;unauth.input="data";
    CHECK(server.dispatch(Method::Put,"/api/settings","",4,unauth).error==Error::Unauthorized);CHECK(unauth.code==401&&unauth.readCount==0&&state.calls==0);
    const std::string auth="Bearer "+std::string(config.adminToken);Fake wrong;CHECK(server.dispatch(Method::Put,"/api/settings",auth+"x",0,wrong).error==Error::Unauthorized);
    Fake large;CHECK(server.dispatch(Method::Put,"/api/settings",auth,5,large).error==Error::TooLarge);CHECK(large.code==413&&large.readCount==0);
    Fake missing;CHECK(server.dispatch(Method::Delete,"/api/settings",auth,0,missing).error==Error::NotFound);
    Fake request;request.input="abcd";CHECK(server.dispatch(Method::Put,"/api/settings?key=screen",auth,4,request));CHECK(request.code==200&&request.finishes==1&&request.output=="{\"ok\":true}"&&state.calls==1&&state.body=="abcd"&&state.query=="key=screen");
    Fake broken;broken.failRead=true;CHECK(server.dispatch(Method::Put,"/api/settings",auth,1,broken).error==Error::Backend);CHECK(state.calls==1);
    Fake bounded;Responder response(bounded,2);CHECK(response.write("abc").error==Error::TooLarge);CHECK(bounded.code==0);
    Fake headers;Responder writer(headers,8);CHECK(writer.contentType("text/plain\r\nBad:x").error==Error::InvalidArgument);CHECK(writer.status(204));CHECK(writer.finish());CHECK(headers.code==204);
    CHECK(server.status().requests==6&&server.status().rejected==4);CHECK(server.stop());
    Client client;Request clientRequest;clientRequest.url="https://example.org";CHECK(client.perform(clientRequest,sink).error==Error::InvalidArgument);
    clientRequest.caPem="CA";CHECK(client.perform(clientRequest,sink).error==Error::Unsupported);clientRequest.url="http://example.org";CHECK(client.perform(clientRequest,sink).error==Error::InvalidArgument);
    clientRequest.allowPlainHttp=true;clientRequest.url="http://user:password@example.org";CHECK(client.perform(clientRequest,sink).error==Error::InvalidArgument);
    std::puts("HTTP authentication, request/response bounds, route/body ownership passed");
}

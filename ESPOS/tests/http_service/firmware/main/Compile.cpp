#include <mdns_service/Service.h>
#include <http_service/Service.h>
#include <mqtt_outbox/Outbox.h>
namespace {
volatile bool exercise=false; // Retain all production branches; never start at boot.
bool sink(void*,espos::http::Bytes) noexcept {return true;}
espos::http::Result status(void*,const espos::http::RequestView&,espos::http::Responder& response) noexcept {return response.write("{}");}
}
extern "C" void app_main() {
    if(!exercise)return;
    espos::mdns::Service discovery;
    const espos::mdns::Advertisement advertisements[]={{"_https","_tcp",443,{}}};
    (void)discovery.start({"network-compile","Network compile"},advertisements);
    (void)discovery.networkChanged(1);(void)discovery.status();discovery.stop();
    espos::http::Client client;espos::http::Request request;request.url="https://example.org";request.useCertificateBundle=true;
    (void)client.perform(request,sink);
    espos::http::Server server;espos::http::ServerConfig config;
    config.adminToken="0123456789abcdef0123456789abcdef";config.certificatePem="fixture";config.privateKeyPem="fixture";
    (void)server.startRest(config,{.status=status});(void)server.status();(void)server.stop();
    config.tls=false;config.certificatePem={};config.privateKeyPem={};
    const espos::http::Route routes[]={{"/api/status",espos::http::Method::Get,status}};
    (void)server.start(config,routes);(void)server.stop();
    espos::mqtt_outbox::Outbox outbox;mqtt_agent::Agent agent;mqtt::Client mqtt;
    (void)agent.start(mqtt);(void)outbox.open({.directory="/fat/compile-outbox"});
    (void)outbox.enqueue("compile/test",{});(void)outbox.pump(agent);
    mqtt_agent::Completion completion;outbox.observeCompletion(completion);
    (void)agent.stop();outbox.resetAgent();(void)outbox.status();outbox.close();
}

#include <http_service/Service.h>
static espos::http::Result status(void*,const espos::http::RequestView&,espos::http::Responder& response) noexcept {
    return response.write("{\"ready\":true}");
}
static bool stream(void*,espos::http::Bytes chunk) noexcept {
    // Consume/copy this bounded chunk now; its view expires on callback return.
    return !chunk.empty();
}
void startAdministration(espos::http::Server& server,std::string_view cert,std::string_view key,std::string_view token) {
    espos::http::ServerConfig config;config.certificatePem=cert;config.privateKeyPem=key;config.adminToken=token;
    const auto result=server.startRest(config,{.status=status});
    if(!result){/* Handle startup failure without printing credentials. */}
}
void fetchOnWorker(std::string_view trustedCa) {
    espos::http::Client client;espos::http::Request request;request.url="https://example.org/";request.caPem=trustedCa;
    const auto result=client.perform(request,stream);
    if(!result||result.status!=200){/* Handle transport and HTTP status. */}
}

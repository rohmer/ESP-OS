#include <mdns_service/Service.h>
// Initialize Wi-Fi/default event loop first. This object outlives the SDK events.
static espos::mdns::Service discovery;
void advertiseListeningHttpsServer() {
    const espos::mdns::Txt txt[]={{"path","/api/status"}};
    const espos::mdns::Advertisement servers[]={{"_https","_tcp",443,txt}};
    const auto result=discovery.start({"esp-os","ESP-OS"},servers);
    if(!result){/* Application handles result.error/nativeError. */}
    // Only use this advertisement after starting a real HTTPS listener.
}

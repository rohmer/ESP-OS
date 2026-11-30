#include "RegisterDevice.h"
namespace example {
espos::ddns::Result register_device_ipv4(esp_netif_t* interface,std::string_view server,
    std::string_view zone,std::string_view hostname) noexcept {
    using namespace espos::ddns;
    esp_netif_ip_info_t info{};
    if(!interface || esp_netif_get_ip_info(interface,&info)!=ESP_OK)return {Error::InvalidAddress};
    char text[16]{};
    if(!esp_ip4addr_ntoa(&info.ip,text,sizeof text))return {Error::InvalidAddress};
    Config config;config.zone=zone;config.allowUnsignedUpdates=true;
    if(!parseAddress(server,config.server.address))return {Error::InvalidAddress};
    Update update;update.hostname=hostname;update.ipv4.action=Action::Replace;
    if(!parseAddress(text,update.ipv4.address))return {Error::InvalidAddress};
    static SocketTransport transport;
    static Client client(transport); // Application serializes calls after IP acquisition.
    return client.publish(config,update);
}
}

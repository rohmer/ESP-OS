#pragma once
#include <ddns/Ddns.h>
#include <esp_netif.h>
namespace example {
[[nodiscard]] espos::ddns::Result register_device_ipv4(esp_netif_t* interface,
    std::string_view server, std::string_view zone, std::string_view hostname) noexcept;
}

#pragma once
#include "esp_http_server.h"
struct httpd_ssl_config_t {httpd_config_t httpd{};std::uint16_t port_secure{};std::uint32_t tls_handshake_timeout_ms{};const std::uint8_t* servercert{};std::size_t servercert_len{};const std::uint8_t* prvtkey_pem{};std::size_t prvtkey_len{};};
#define HTTPD_SSL_CONFIG_DEFAULT() httpd_ssl_config_t{}
inline esp_err_t httpd_ssl_start(httpd_handle_t* p,const httpd_ssl_config_t*){*p=reinterpret_cast<void*>(1);return ESP_OK;}
inline esp_err_t httpd_ssl_stop(httpd_handle_t){return ESP_OK;}

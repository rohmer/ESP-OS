#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int;
inline constexpr esp_err_t ESP_OK=0,ESP_FAIL=-1;
enum esp_http_client_method_t {HTTP_METHOD_GET,HTTP_METHOD_POST,HTTP_METHOD_PUT,HTTP_METHOD_DELETE};
struct esp_http_client_config_t {
    const char* url{};int timeout_ms{};esp_http_client_method_t method{};bool disable_auto_redirect{};
    int buffer_size{},buffer_size_tx{};bool skip_cert_common_name_check{};const char* cert_pem{};
    std::size_t cert_len{};esp_err_t(*crt_bundle_attach)(void*){};
};
using esp_http_client_handle_t=void*;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t,const char*,const char*);
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t,int);
esp_err_t esp_http_client_open(esp_http_client_handle_t,int);
int esp_http_client_write(esp_http_client_handle_t,const char*,int);
std::int64_t esp_http_client_fetch_headers(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t);
int esp_http_client_read(esp_http_client_handle_t,char*,int);

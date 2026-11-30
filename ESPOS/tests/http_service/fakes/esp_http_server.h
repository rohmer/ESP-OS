#pragma once
#include "esp_http_client.h"
#include <cstddef>
#ifdef _WIN32
using ssize_t=std::ptrdiff_t;
#endif
enum httpd_method_t {HTTP_GET,HTTP_POST,HTTP_PUT,HTTP_DELETE};
using httpd_handle_t=void*;
struct httpd_req_t {void* user_ctx{};int method{};const char* uri{};std::size_t content_len{};};
struct httpd_config_t {std::uint16_t server_port{},max_open_sockets{},max_uri_handlers{};std::uint32_t stack_size{},recv_wait_timeout{},send_wait_timeout{};bool lru_purge_enable{};};
#define HTTPD_DEFAULT_CONFIG() httpd_config_t{}
struct httpd_uri_t {const char* uri{};httpd_method_t method{};esp_err_t(*handler)(httpd_req_t*){};void* user_ctx{};};
inline int httpd_req_recv(httpd_req_t*,char*,std::size_t){return -1;}
inline esp_err_t httpd_resp_set_status(httpd_req_t*,const char*){return ESP_OK;}
inline esp_err_t httpd_resp_set_type(httpd_req_t*,const char*){return ESP_OK;}
inline esp_err_t httpd_resp_set_hdr(httpd_req_t*,const char*,const char*){return ESP_OK;}
inline esp_err_t httpd_resp_send_chunk(httpd_req_t*,const char*,ssize_t){return ESP_OK;}
inline std::size_t httpd_req_get_hdr_value_len(httpd_req_t*,const char*){return 0;}
inline esp_err_t httpd_req_get_hdr_value_str(httpd_req_t*,const char*,char*,std::size_t){return ESP_FAIL;}
inline esp_err_t httpd_start(httpd_handle_t* p,const httpd_config_t*){*p=reinterpret_cast<void*>(1);return ESP_OK;}
inline esp_err_t httpd_stop(httpd_handle_t){return ESP_OK;}
inline esp_err_t httpd_register_uri_handler(httpd_handle_t,const httpd_uri_t*){return ESP_OK;}

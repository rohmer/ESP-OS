#pragma once
using esp_err_t = int;
inline constexpr esp_err_t ESP_OK = 0;
inline constexpr esp_err_t ESP_FAIL = -1;
inline constexpr esp_err_t ESP_ERR_NO_MEM = 0x101;
inline constexpr esp_err_t ESP_ERR_INVALID_STATE = 0x103;
inline constexpr esp_err_t ESP_ERR_TIMEOUT = 0x107;
inline constexpr esp_err_t ESP_ERR_INVALID_RESPONSE = 0x108;
inline constexpr esp_err_t ESP_ERR_NOT_FINISHED = 0x109;
inline const char* esp_err_to_name(esp_err_t) { return "fake SDK result"; }

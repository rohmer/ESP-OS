#pragma once
#include <cstdint>
using esp_err_t=int;
inline constexpr esp_err_t ESP_OK=0;
inline constexpr esp_err_t ESP_FAIL=-1;
inline constexpr esp_err_t ESP_ERR_NO_MEM=0x101;
inline constexpr esp_err_t ESP_ERR_INVALID_ARG=0x102;
inline constexpr esp_err_t ESP_ERR_INVALID_STATE=0x103;
inline constexpr esp_err_t ESP_ERR_INVALID_SIZE=0x104;
inline constexpr esp_err_t ESP_ERR_NOT_FOUND=0x105;
inline constexpr esp_err_t ESP_ERR_NOT_SUPPORTED=0x106;
inline constexpr esp_err_t ESP_ERR_TIMEOUT=0x107;

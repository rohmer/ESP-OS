#pragma once
using esp_err_t = int;
inline constexpr int ESP_OK = 0;
inline constexpr int ESP_FAIL = -1;
inline constexpr int ESP_ERR_NO_MEM = 0x101;
inline constexpr int ESP_ERR_INVALID_ARG = 0x102;
inline constexpr int ESP_ERR_INVALID_STATE = 0x103;
inline constexpr int ESP_ERR_NOT_FOUND = 0x105;
inline constexpr int ESP_ERR_NOT_SUPPORTED = 0x106;
inline constexpr int ESP_ERR_TIMEOUT = 0x107;
inline constexpr int ESP_ERR_NOT_FINISHED = 0x10c;

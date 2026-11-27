#pragma once
#include "esp_err.h"
#include <cstdint>
using wl_handle_t=std::int32_t;
inline constexpr wl_handle_t WL_INVALID_HANDLE=-1;
extern "C" esp_err_t wl_unmount(wl_handle_t handle);

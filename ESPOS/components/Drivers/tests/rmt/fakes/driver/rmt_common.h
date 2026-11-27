#pragma once
#include "rmt_types.h"
#include "esp_err.h"
esp_err_t rmt_enable(rmt_channel_handle_t);
esp_err_t rmt_disable(rmt_channel_handle_t);
esp_err_t rmt_del_channel(rmt_channel_handle_t);
esp_err_t rmt_apply_carrier(rmt_channel_handle_t, const rmt_carrier_config_t*);

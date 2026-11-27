#pragma once
#include "rmt_types.h"
#include "esp_err.h"
struct rmt_copy_encoder_config_t { unsigned unused = 0; };
esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t*, rmt_encoder_handle_t*);
esp_err_t rmt_del_encoder(rmt_encoder_handle_t);

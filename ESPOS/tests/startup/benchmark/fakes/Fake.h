#pragma once
#include "esp_err.h"
namespace fake {
struct State {
    esp_err_t open_result = ESP_OK;
    bool hash_mismatch = false, prefix_mismatch = false, correction_mismatch = false;
    bool cancel_requested = false, cancel_on_delay = false;
    unsigned opened = 0, closed = 0, live_predictors = 0, default_predictor_calls = 0;
    bool preferred_psram = false;
};
inline State state;
}

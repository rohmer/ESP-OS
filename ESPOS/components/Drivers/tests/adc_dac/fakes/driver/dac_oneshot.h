#pragma once
#include <cstdint>
#include "esp_err.h"
#include "soc/soc_caps.h"
#if SOC_DAC_SUPPORTED
enum dac_channel_t { DAC_CHAN_0, DAC_CHAN_1 };
struct dac_oneshot_s { bool live = false; dac_channel_t channel = DAC_CHAN_0; };
using dac_oneshot_handle_t = dac_oneshot_s*;
struct dac_oneshot_config_t { dac_channel_t chan_id; };
esp_err_t dac_oneshot_new_channel(const dac_oneshot_config_t*, dac_oneshot_handle_t*);
esp_err_t dac_oneshot_output_voltage(dac_oneshot_handle_t, std::uint8_t);
esp_err_t dac_oneshot_del_channel(dac_oneshot_handle_t);
#endif

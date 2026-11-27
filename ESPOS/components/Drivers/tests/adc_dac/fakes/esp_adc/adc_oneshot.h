#pragma once
#include <cstdint>
#include "esp_err.h"
#include "soc/soc_caps.h"
enum adc_unit_t { ADC_UNIT_1, ADC_UNIT_2 };
enum adc_channel_t { ADC_CHANNEL_0, ADC_CHANNEL_1, ADC_CHANNEL_2, ADC_CHANNEL_3, ADC_CHANNEL_4,
    ADC_CHANNEL_5, ADC_CHANNEL_6, ADC_CHANNEL_7, ADC_CHANNEL_8, ADC_CHANNEL_9, ADC_CHANNEL_10 };
enum adc_atten_t { ADC_ATTEN_DB_0, ADC_ATTEN_DB_2_5, ADC_ATTEN_DB_6, ADC_ATTEN_DB_12 };
enum adc_bitwidth_t { ADC_BITWIDTH_DEFAULT = 0, ADC_BITWIDTH_9 = 9, ADC_BITWIDTH_10,
    ADC_BITWIDTH_11, ADC_BITWIDTH_12, ADC_BITWIDTH_13, ADC_BITWIDTH_17 = 17 };
enum adc_ulp_mode_t { ADC_ULP_MODE_DISABLE, ADC_ULP_MODE_FSM, ADC_ULP_MODE_RISCV };
using adc_oneshot_clk_src_t = int;
struct adc_oneshot_unit_ctx_t { bool live = false; adc_unit_t unit = ADC_UNIT_1; };
using adc_oneshot_unit_handle_t = adc_oneshot_unit_ctx_t*;
struct adc_cali_scheme_t { bool live = false; int scheme = 0; adc_unit_t unit = ADC_UNIT_1; };
using adc_cali_handle_t = adc_cali_scheme_t*;
struct adc_oneshot_unit_init_cfg_t { adc_unit_t unit_id; adc_oneshot_clk_src_t clk_src; adc_ulp_mode_t ulp_mode; };
struct adc_oneshot_chan_cfg_t { adc_atten_t atten; adc_bitwidth_t bitwidth; };
esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t*, adc_oneshot_unit_handle_t*);
esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t, adc_channel_t, const adc_oneshot_chan_cfg_t*);
esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t, adc_channel_t, int*);
esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t);
esp_err_t adc_oneshot_io_to_channel(int, adc_unit_t*, adc_channel_t*);
esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t, int, int*);
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
struct adc_cali_curve_fitting_config_t { adc_unit_t unit_id; adc_channel_t chan; adc_atten_t atten; adc_bitwidth_t bitwidth; };
esp_err_t adc_cali_create_scheme_curve_fitting(const adc_cali_curve_fitting_config_t*, adc_cali_handle_t*);
esp_err_t adc_cali_delete_scheme_curve_fitting(adc_cali_handle_t);
#endif
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
struct adc_cali_line_fitting_config_t { adc_unit_t unit_id; adc_atten_t atten; adc_bitwidth_t bitwidth;
#if CONFIG_IDF_TARGET_ESP32
    std::uint32_t default_vref;
#endif
};
esp_err_t adc_cali_create_scheme_line_fitting(const adc_cali_line_fitting_config_t*, adc_cali_handle_t*);
esp_err_t adc_cali_delete_scheme_line_fitting(adc_cali_handle_t);
#endif

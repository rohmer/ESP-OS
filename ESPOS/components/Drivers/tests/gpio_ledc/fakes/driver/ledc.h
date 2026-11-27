#pragma once
#include <cstdint>
#include "esp_err.h"
#include "soc/soc_caps.h"
enum ledc_mode_t {
#if SOC_LEDC_SUPPORT_HS_MODE
    LEDC_HIGH_SPEED_MODE,
#endif
    LEDC_LOW_SPEED_MODE, LEDC_SPEED_MODE_MAX };
enum ledc_timer_t { LEDC_TIMER_0, LEDC_TIMER_1, LEDC_TIMER_2, LEDC_TIMER_3, LEDC_TIMER_MAX };
enum ledc_channel_t { LEDC_CHANNEL_0, LEDC_CHANNEL_1, LEDC_CHANNEL_2, LEDC_CHANNEL_3,
    LEDC_CHANNEL_4, LEDC_CHANNEL_5,
#if SOC_LEDC_CHANNEL_NUM > 6
    LEDC_CHANNEL_6, LEDC_CHANNEL_7,
#endif
    LEDC_CHANNEL_MAX };
enum ledc_timer_bit_t { LEDC_TIMER_1_BIT = 1, LEDC_TIMER_10_BIT = 10,
    LEDC_TIMER_BIT_MAX = SOC_LEDC_TIMER_BIT_WIDTH + 1 };
#if SOC_LEDC_SUPPORTED
enum ledc_clk_cfg_t { LEDC_AUTO_CLK, LEDC_USE_XTAL_CLK, LEDC_USE_APB_CLK,
    LEDC_USE_RC_FAST_CLK, LEDC_USE_PLL_DIV_CLK, LEDC_USE_REF_TICK };
#else
using ledc_clk_cfg_t = int;
#endif
inline constexpr std::uint32_t LEDC_ERR_DUTY = 0xFFFFFFFF;
struct ledc_timer_config_t {
    ledc_mode_t speed_mode;
    ledc_timer_bit_t duty_resolution;
    ledc_timer_t timer_num;
    std::uint32_t freq_hz;
    ledc_clk_cfg_t clk_cfg;
    bool deconfigure;
};
struct ledc_channel_config_t {
    int gpio_num;
    ledc_mode_t speed_mode;
    ledc_channel_t channel;
    ledc_timer_t timer_sel;
    std::uint32_t duty;
    int hpoint;
    struct { unsigned output_invert : 1; } flags;
    bool deconfigure;
};
esp_err_t ledc_timer_config(const ledc_timer_config_t*);
esp_err_t ledc_channel_config(const ledc_channel_config_t*);
esp_err_t ledc_stop(ledc_mode_t, ledc_channel_t, std::uint32_t);
esp_err_t ledc_timer_pause(ledc_mode_t, ledc_timer_t);
esp_err_t ledc_set_duty_and_update(ledc_mode_t, ledc_channel_t, std::uint32_t, std::uint32_t);
std::uint32_t ledc_get_duty(ledc_mode_t, ledc_channel_t);
esp_err_t ledc_set_freq(ledc_mode_t, ledc_timer_t, std::uint32_t);
std::uint32_t ledc_get_freq(ledc_mode_t, ledc_timer_t);

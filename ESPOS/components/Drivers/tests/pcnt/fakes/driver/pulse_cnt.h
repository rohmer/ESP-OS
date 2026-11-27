#pragma once
#include <cstdint>
#include "esp_err.h"
struct pcnt_unit_t;
struct pcnt_chan_t;
using pcnt_unit_handle_t = pcnt_unit_t*;
using pcnt_channel_handle_t = pcnt_chan_t*;
using pcnt_clock_source_t = int;
#if SOC_PCNT_SUPPORTED
inline constexpr int PCNT_CLK_SRC_DEFAULT = 1;
#endif
enum pcnt_channel_edge_action_t { PCNT_CHANNEL_EDGE_ACTION_HOLD, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE };
enum pcnt_channel_level_action_t { PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE, PCNT_CHANNEL_LEVEL_ACTION_HOLD };
enum pcnt_unit_zero_cross_mode_t { PCNT_UNIT_ZERO_CROSS_POS_ZERO, PCNT_UNIT_ZERO_CROSS_NEG_ZERO, PCNT_UNIT_ZERO_CROSS_NEG_POS, PCNT_UNIT_ZERO_CROSS_POS_NEG, PCNT_UNIT_ZERO_CROSS_INVALID };
struct pcnt_watch_event_data_t { int watch_point_value; pcnt_unit_zero_cross_mode_t zero_cross_mode; };
using pcnt_watch_cb_t = bool (*)(pcnt_unit_handle_t, const pcnt_watch_event_data_t*, void*);
struct pcnt_event_callbacks_t { pcnt_watch_cb_t on_reach; };
struct pcnt_unit_config_t {
    int group_id; pcnt_clock_source_t clk_src; int low_limit; int high_limit; int intr_priority;
    struct { std::uint32_t accum_count : 1; } flags;
};
struct pcnt_chan_config_t {
    int edge_gpio_num; int level_gpio_num;
    struct { std::uint32_t invert_edge_input : 1; std::uint32_t invert_level_input : 1;
             std::uint32_t virt_edge_io_level : 1; std::uint32_t virt_level_io_level : 1; } flags;
};
struct pcnt_glitch_filter_config_t { std::uint32_t max_glitch_ns; };
esp_err_t pcnt_new_unit(const pcnt_unit_config_t*, pcnt_unit_handle_t*);
esp_err_t pcnt_del_unit(pcnt_unit_handle_t);
esp_err_t pcnt_unit_enable(pcnt_unit_handle_t);
esp_err_t pcnt_unit_disable(pcnt_unit_handle_t);
esp_err_t pcnt_unit_start(pcnt_unit_handle_t);
esp_err_t pcnt_unit_stop(pcnt_unit_handle_t);
esp_err_t pcnt_new_channel(pcnt_unit_handle_t, const pcnt_chan_config_t*, pcnt_channel_handle_t*);
esp_err_t pcnt_del_channel(pcnt_channel_handle_t);
esp_err_t pcnt_channel_set_edge_action(pcnt_channel_handle_t, pcnt_channel_edge_action_t, pcnt_channel_edge_action_t);
esp_err_t pcnt_channel_set_level_action(pcnt_channel_handle_t, pcnt_channel_level_action_t, pcnt_channel_level_action_t);
esp_err_t pcnt_unit_set_glitch_filter(pcnt_unit_handle_t, const pcnt_glitch_filter_config_t*);
esp_err_t pcnt_unit_register_event_callbacks(pcnt_unit_handle_t, const pcnt_event_callbacks_t*, void*);
esp_err_t pcnt_unit_add_watch_point(pcnt_unit_handle_t, int);
esp_err_t pcnt_unit_remove_watch_point(pcnt_unit_handle_t, int);
esp_err_t pcnt_unit_clear_count(pcnt_unit_handle_t);
esp_err_t pcnt_unit_get_count(pcnt_unit_handle_t, int*);

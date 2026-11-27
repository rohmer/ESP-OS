#pragma once
#include "rmt_common.h"
#include "rmt_encoder.h"
#include "gpio.h"
struct rmt_tx_channel_config_t {
    gpio_num_t gpio_num;
    rmt_clock_source_t clk_src;
    std::uint32_t resolution_hz;
    std::size_t mem_block_symbols;
    std::size_t trans_queue_depth;
    int intr_priority;
    struct { unsigned invert_out : 1; unsigned with_dma : 1; unsigned allow_pd : 1; unsigned init_level : 1; } flags;
};
struct rmt_transmit_config_t {
    int loop_count;
    struct { unsigned eot_level : 1; unsigned queue_nonblocking : 1; } flags;
};
esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t*, rmt_channel_handle_t*);
esp_err_t rmt_transmit(rmt_channel_handle_t, rmt_encoder_handle_t, const void*, std::size_t, const rmt_transmit_config_t*);
esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t, int);

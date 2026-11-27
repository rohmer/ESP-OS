#pragma once
#include "rmt_common.h"
#include "gpio.h"
struct rmt_rx_channel_config_t {
    gpio_num_t gpio_num;
    rmt_clock_source_t clk_src;
    std::uint32_t resolution_hz;
    std::size_t mem_block_symbols;
    int intr_priority;
    struct { unsigned invert_in : 1; unsigned with_dma : 1; unsigned allow_pd : 1; } flags;
};
struct rmt_receive_config_t {
    std::uint32_t signal_range_min_ns;
    std::uint32_t signal_range_max_ns;
    struct { unsigned en_partial_rx : 1; } flags;
};
struct rmt_rx_event_callbacks_t { rmt_rx_done_callback_t on_recv_done; };
esp_err_t rmt_new_rx_channel(const rmt_rx_channel_config_t*, rmt_channel_handle_t*);
esp_err_t rmt_rx_register_event_callbacks(rmt_channel_handle_t, const rmt_rx_event_callbacks_t*, void*);
esp_err_t rmt_receive(rmt_channel_handle_t, void*, std::size_t, const rmt_receive_config_t*);

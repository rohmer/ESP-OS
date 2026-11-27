#pragma once
#include <cstddef>
#include <cstdint>
struct rmt_channel_t;
struct rmt_encoder_t;
using rmt_channel_handle_t = rmt_channel_t*;
using rmt_encoder_handle_t = rmt_encoder_t*;
using rmt_clock_source_t = int;
constexpr rmt_clock_source_t RMT_CLK_SRC_DEFAULT = 1;
struct rmt_symbol_word_t { std::uint32_t val; };
struct rmt_rx_done_event_data_t {
    rmt_symbol_word_t* received_symbols;
    std::size_t num_symbols;
    struct { std::uint32_t is_last : 1; } flags;
};
using rmt_rx_done_callback_t = bool (*)(rmt_channel_handle_t, const rmt_rx_done_event_data_t*, void*);
struct rmt_carrier_config_t {
    std::uint32_t frequency_hz;
    float duty_cycle;
    struct { std::uint32_t polarity_active_low : 1; std::uint32_t always_on : 1; } flags;
};

#pragma once
#include "esp_twai.h"
#include "driver/gpio.h"
struct twai_onchip_node_config_t {
    struct { gpio_num_t tx = 0, rx = 0, quanta_clk_out = 0, bus_off_indicator = 0; } io_cfg;
    int clk_src = 0;
    struct Timing { std::uint32_t bitrate = 0; std::uint16_t sp_permill = 0, ssp_permill = 0; } bit_timing, data_timing;
    std::uint32_t timestamp_resolution_hz = 0;
    std::int8_t fail_retry_cnt = 0;
    std::uint32_t tx_queue_depth = 0;
    int intr_priority = 0;
    struct { bool enable_self_test = false, enable_loopback = false, enable_listen_only = false; } flags;
};
esp_err_t twai_new_node_onchip(const twai_onchip_node_config_t*, twai_node_handle_t*);

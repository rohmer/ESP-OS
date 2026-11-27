#pragma once
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
struct twai_node_base;
using twai_node_handle_t = twai_node_base*;
enum twai_error_state_t { TWAI_ERROR_ACTIVE, TWAI_ERROR_WARNING, TWAI_ERROR_PASSIVE, TWAI_ERROR_BUS_OFF };
struct twai_frame_header_t {
    std::uint32_t id = 0;
    std::uint16_t dlc = 0;
    bool ide = false, rtr = false, fdf = false, brs = false, esi = false;
    std::uint64_t timestamp = 0;
};
struct twai_frame_t { twai_frame_header_t header{}; std::uint8_t* buffer = nullptr; std::size_t buffer_len = 0; std::uint8_t tx_queue_priority = 0; };
struct twai_node_status_t { twai_error_state_t state = TWAI_ERROR_BUS_OFF; std::uint16_t tx_error_count = 0, rx_error_count = 0; std::uint32_t tx_queue_remaining = 0; };
struct twai_node_record_t { std::uint32_t bus_err_num = 0; };
struct twai_mask_filter_config_t { std::uint32_t id = 0, mask = 0; bool is_ext = false; };
struct twai_range_filter_config_t { std::uint32_t range_low = 0, range_high = 0; bool is_ext = false; };
struct twai_tx_done_event_data_t { bool is_tx_success; const twai_frame_t* done_tx_frame; };
struct twai_rx_done_event_data_t {};
struct twai_state_change_event_data_t {};
struct twai_error_event_data_t {};
struct twai_event_callbacks_t {
    bool (*on_tx_done)(twai_node_handle_t, const twai_tx_done_event_data_t*, void*) = nullptr;
    bool (*on_rx_done)(twai_node_handle_t, const twai_rx_done_event_data_t*, void*) = nullptr;
    bool (*on_state_change)(twai_node_handle_t, const twai_state_change_event_data_t*, void*) = nullptr;
    bool (*on_error)(twai_node_handle_t, const twai_error_event_data_t*, void*) = nullptr;
};
esp_err_t twai_node_enable(twai_node_handle_t);
esp_err_t twai_node_disable(twai_node_handle_t);
esp_err_t twai_node_delete(twai_node_handle_t);
esp_err_t twai_node_register_event_callbacks(twai_node_handle_t, const twai_event_callbacks_t*, void*);
esp_err_t twai_node_transmit(twai_node_handle_t, const twai_frame_t*, int);
esp_err_t twai_node_transmit_wait_all_done(twai_node_handle_t, int);
esp_err_t twai_node_receive_from_isr(twai_node_handle_t, twai_frame_t*);
esp_err_t twai_node_get_info(twai_node_handle_t, twai_node_status_t*, twai_node_record_t*);
esp_err_t twai_node_recover(twai_node_handle_t);
esp_err_t twai_node_config_mask_filter(twai_node_handle_t, std::uint8_t, const twai_mask_filter_config_t*);
esp_err_t twai_node_config_range_filter(twai_node_handle_t, std::uint8_t, const twai_range_filter_config_t*);

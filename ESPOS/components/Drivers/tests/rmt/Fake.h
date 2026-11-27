#pragma once
#include "driver/rmt_tx.h"
#include "driver/rmt_rx.h"
#include "freertos/semphr.h"
namespace fake {
enum class Operation { None, NewTx, NewRx, Encoder, Register, Enable, Disable, Delete, DeleteEncoder, Transmit, Receive, Wait };
struct State {
    Operation fail = Operation::None;
    esp_err_t error = ESP_FAIL;
    bool external = false;
    bool dma_capable = true;
    bool fail_semaphore = false;
    bool late_enable_failure = false;
    bool late_receive_failure = false;
    int calls = 0, deleted_channels = 0, deleted_encoders = 0, deleted_semaphores = 0;
    int deletion_attempts = 0, delete_encoder_attempts = 0;
    rmt_tx_channel_config_t tx{};
    rmt_rx_channel_config_t rx{};
    rmt_receive_config_t receive{};
    rmt_transmit_config_t transmit{};
    const rmt_symbol_word_t* tx_data = nullptr;
    std::size_t tx_count = 0;
    rmt_symbol_word_t* rx_data = nullptr;
    std::size_t rx_capacity = 0;
    TickType_t wait_ticks = 0;
    int wait_ms = 0;
    bool completed = false;
    bool quiesced = false;
    bool callback_before_delete = false;
    bool woken = false;
};
extern State state;
void reset();
void fail(Operation op, esp_err_t error = ESP_FAIL);
bool complete(std::size_t count, bool last = true, bool wrong_buffer = false);
}

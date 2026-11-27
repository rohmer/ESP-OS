#include "RMT/RmtDriver/RmtDriver.h"
#include "esp_log.h"

namespace {
// Select two safe GPIOs for your board, then physically connect TX to RX.
constexpr int tx_gpio = -1;
constexpr int rx_gpio = -1;
espos::drivers::RmtTxDriver tx;
espos::drivers::RmtRxDriver rx;
rmt_symbol_word_t captured[espos::drivers::RmtRxDriver::max_symbols];
}

extern "C" void app_main()
{
    if (!tx.supported() || !rx.supported()) {
        ESP_LOGW("rmt_example", "RMT TX/RX is unavailable on this target/build");
        return;
    }
    if (tx_gpio < 0 || rx_gpio < 0 || tx_gpio == rx_gpio) {
        ESP_LOGW("rmt_example", "Select two board GPIOs in main.cpp and connect TX to RX");
        return;
    }
    espos::drivers::RmtChannelConfig settings;
    settings.gpio = tx_gpio;
    ESP_ERROR_CHECK(tx.open(settings));
    settings.gpio = rx_gpio;
    ESP_ERROR_CHECK(rx.open(settings));
    ESP_ERROR_CHECK(tx.enable());
    ESP_ERROR_CHECK(rx.enable());
    ESP_ERROR_CHECK(rx.start_receive(100, 5'000'000));

    rmt_symbol_word_t pulses[4]{};
    for (auto& pulse : pulses) {
        pulse.level0 = 1;
        pulse.duration0 = 100;
        pulse.level1 = 0;
        pulse.duration1 = 100;
    }
    ESP_ERROR_CHECK(tx.transmit(pulses, 4));
    ESP_ERROR_CHECK(tx.wait_done(100));
    std::size_t count = 0;
    const auto result = rx.receive(captured, rx.max_symbols, count, 1000);
    if (result == ESP_OK) {
        ESP_LOGI("rmt_example", "Captured %lu symbols (idle/end symbol details are chip-specific)",
                 static_cast<unsigned long>(count));
        for (std::size_t i = 0; i < count; ++i) {
            ESP_LOGI("rmt_example", "%lu: level %u for %u ticks, level %u for %u ticks",
                static_cast<unsigned long>(i), static_cast<unsigned>(captured[i].level0),
                static_cast<unsigned>(captured[i].duration0), static_cast<unsigned>(captured[i].level1),
                static_cast<unsigned>(captured[i].duration1));
        }
    } else {
        ESP_LOGW("rmt_example", "Capture failed: %s; check the jumper and GPIO selection", esp_err_to_name(result));
    }
    // close() also cancels a timed-out reception before releasing ISR context.
    ESP_ERROR_CHECK(rx.close());
    ESP_ERROR_CHECK(tx.close());
}

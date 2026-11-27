#include "TWAI/TwaiController/TwaiController.h"
#include "esp_log.h"

#include <cinttypes>

// Static storage is internal RAM and keeps the ISR context's address stable.
static espos::drivers::TwaiController can;

// Call once from an application task; this example receives indefinitely.
void twai_example()
{
    espos::drivers::TwaiController::Config config;
    config.tx_gpio = 4; // Replace with free board pins wired to a CAN transceiver.
    config.rx_gpio = 5;
    config.bitrate = 500000;
    ESP_ERROR_CHECK(can.open(config));
    ESP_ERROR_CHECK(can.enable());

    espos::drivers::TwaiController::Message outgoing;
    outgoing.identifier = 0x123;
    outgoing.length = 2;
    outgoing.data[0] = 0x45;
    outgoing.data[1] = 0x53;
    ESP_ERROR_CHECK(can.transmit(outgoing, 100));
    // Normal mode requires a peer to acknowledge; this wait may time out on an
    // unconnected bus. A timeout retains the wrapper's stable TX storage.
    const auto sent = can.wait_tx_done(1000);
    if (sent != ESP_OK || can.statistics().tx_failed) {
        ESP_LOGW("twai_example", "No successful transmission yet: %s", esp_err_to_name(sent));
    }
    for (;;) {
        espos::drivers::TwaiController::Message incoming;
        const auto result = can.receive(incoming, 1000);
        if (result == ESP_OK) {
            ESP_LOGI("twai_example", "ID=0x%" PRIx32 " %s bytes=%u dropped=%" PRIu32,
                     incoming.identifier, incoming.extended ? "extended" : "standard",
                     static_cast<unsigned>(incoming.length), can.statistics().rx_dropped);
        } else if (result != ESP_ERR_TIMEOUT) {
            ESP_LOGE("twai_example", "Receive failed: %s", esp_err_to_name(result));
            break;
        }
    }
    ESP_ERROR_CHECK(can.close());
}

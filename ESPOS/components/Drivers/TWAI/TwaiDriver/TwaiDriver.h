#pragma once

#include "Driver.h"
#include "esp_twai.h"

class TwaiDriver : public Driver {
public:
    virtual ~TwaiDriver() override = 0;

    // Keep the frame and its payload alive until transmission completes.
    esp_err_t write_frame(const twai_frame_t &frame, int timeout_ms)
    {
        return twai_node_transmit(controller_, &frame, timeout_ms);
    }

    esp_err_t wait_tx_done(int timeout_ms)
    {
        return twai_node_transmit_wait_all_done(controller_, timeout_ms);
    }

    // Call from the node's RX-done callback with a caller-provided payload buffer.
    esp_err_t read_frame_from_isr(twai_frame_t &frame)
    {
        return twai_node_receive_from_isr(controller_, &frame);
    }

protected:
    // The configured bus resource is borrowed and must outlive this driver.
    TwaiDriver(std::string name, Uuid uuid, twai_node_handle_t controller)
        : Driver(std::move(name), uuid), controller_(controller)
    {
    }

private:
    twai_node_handle_t controller_;
};

inline TwaiDriver::~TwaiDriver() = default;

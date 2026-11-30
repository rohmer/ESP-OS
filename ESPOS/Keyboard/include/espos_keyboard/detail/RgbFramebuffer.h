#pragma once

#include <grasp/Allocation.h>

#include <cstring>
#include <limits>

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"

namespace espos::keyboard::detail {

// Unlike the CPU-only LVGL staging buffers, the RGB driver's public user_fbs
// contract requires DMA-accessible storage even when bounce mode is selected.
// Grasp forwards DMA+SPIRAM to the public SDK heap allocator, which strengthens
// this alignment/size when cache, MSPI encryption or ECC requires it.
[[nodiscard]] constexpr grasp::AllocationRequest rgb_framebuffer_request(std::size_t bytes) noexcept
{
    return {.sizeBytes = bytes,
            .placement = grasp::Placement::RequireExternal,
            .alignment = 64,
            .capabilities = grasp::Capability::Dma};
}

// Own one external RGB565 scanout framebuffer while the SDK borrows its address.
// Internal DMA bounce buffers/descriptors remain SDK-owned. Destruction must
// stop the SDK panel before freeing the Grasp allocation, including failures.
class RgbFramebuffer final {
public:
    RgbFramebuffer() = default;
    RgbFramebuffer(const RgbFramebuffer&) = delete;
    RgbFramebuffer& operator=(const RgbFramebuffer&) = delete;
    RgbFramebuffer(RgbFramebuffer&&) = delete;
    RgbFramebuffer& operator=(RgbFramebuffer&&) = delete;
    ~RgbFramebuffer() { (void)release(); }

    [[nodiscard]] esp_err_t start(esp_lcd_rgb_panel_config_t config, std::size_t bytes) noexcept
    {
        if (ready_) return ESP_OK;
        // A failed deletion leaves the buffer pinned under the retained panel.
        // It must never be mistaken for successfully initialized hardware.
        if (handle_ || data_) return ESP_ERR_INVALID_STATE;
        if (!bytes || config.num_fbs > 1 || config.flags.double_fb || config.flags.no_fb ||
            config.in_color_format != LCD_COLOR_FMT_RGB565 || !config.timings.h_res || !config.timings.v_res)
            return ESP_ERR_INVALID_ARG;
        for (const auto* buffer : config.user_fbs) if (buffer) return ESP_ERR_INVALID_ARG;
        // The SDK knows the panel geometry but cannot determine a borrowed
        // allocation's size. Reject short/mismatched buffers before it can
        // synchronize caches or read pixels beyond the Grasp allocation.
        constexpr auto maximum = std::numeric_limits<std::size_t>::max();
        const auto width = std::size_t(config.timings.h_res);
        const auto height = std::size_t(config.timings.v_res);
        if (width > maximum / 2) return ESP_ERR_INVALID_ARG;
        const auto row_bytes = width * 2;
        if (height > maximum / row_bytes || bytes != row_bytes * height) return ESP_ERR_INVALID_ARG;

        data_ = grasp::allocate(rgb_framebuffer_request(bytes));
        if (!data_) {
            ESP_LOGE(tag, "Cannot allocate %u-byte Grasp RGB framebuffer in DMA-accessible PSRAM; no fallback",
                     unsigned(bytes));
            return ESP_ERR_NO_MEM;
        }
        std::memset(data_, 0, bytes);
        config.num_fbs = 1;
        config.flags.fb_in_psram = true;
        config.user_fbs[0] = data_;
        auto result = esp_lcd_new_rgb_panel(&config, &handle_);
        void* registered_buffer = nullptr;
        if (result == ESP_OK) result = esp_lcd_rgb_panel_get_frame_buffer(handle_, 1, &registered_buffer);
        if (result == ESP_OK && registered_buffer != data_) {
            ESP_LOGE(tag, "RGB driver did not retain the supplied Grasp framebuffer");
            result = ESP_ERR_INVALID_RESPONSE;
        }
        if (result == ESP_OK) result = esp_lcd_panel_reset(handle_);
        if (result == ESP_OK) result = esp_lcd_panel_init(handle_);
        if (result != ESP_OK) {
            const auto cleanup = release();
            return cleanup == ESP_OK ? result : cleanup;
        }
        ready_ = true;
        ESP_LOGI(tag, "Grasp owns %u-byte RGB scanout framebuffer in PSRAM at %p", unsigned(bytes), data_);
        return ESP_OK;
    }

    [[nodiscard]] esp_err_t release() noexcept
    {
        ready_ = false;
        if (handle_) {
            const auto result = esp_lcd_panel_del(handle_);
            if (result != ESP_OK) {
                // Leaking on unrecoverable teardown is safer than allowing
                // scanout/its ISR to dereference released external memory.
                ESP_LOGE(tag, "Could not delete RGB panel: %s; retaining its Grasp framebuffer", esp_err_to_name(result));
                return result;
            }
            handle_ = nullptr;
        }
        if (data_) {
            grasp::free(data_);
            data_ = nullptr;
        }
        return ESP_OK;
    }

    [[nodiscard]] void* data() const noexcept { return data_; }
    [[nodiscard]] esp_lcd_panel_handle_t handle() const noexcept { return handle_; }
    [[nodiscard]] bool ready() const noexcept { return ready_; }

private:
    inline static constexpr char tag[] = "rgb_framebuffer";
    esp_lcd_panel_handle_t handle_ = nullptr;
    void* data_ = nullptr;
    bool ready_ = false;
};

} // namespace espos::keyboard::detail

#pragma once

#include <grasp/Allocation.h>

#include <cstring>

#include "espos_lcd_dpi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"

namespace espos::keyboard::detail {

// One RGB565 scanout allocation. The scoped ESP-OS DPI driver borrows it;
// generic panel deletion must succeed before Grasp may release the pixels.
class DpiFramebuffer final {
public:
    using BeforeInit = esp_err_t (*)(void*);

    DpiFramebuffer() = default;
    DpiFramebuffer(const DpiFramebuffer&) = delete;
    DpiFramebuffer& operator=(const DpiFramebuffer&) = delete;
    DpiFramebuffer(DpiFramebuffer&&) = delete;
    DpiFramebuffer& operator=(DpiFramebuffer&&) = delete;
    ~DpiFramebuffer() { (void)release(); }

    [[nodiscard]] esp_err_t start(esp_lcd_dsi_bus_handle_t bus,
            const esp_lcd_dpi_panel_config_t& config,
            BeforeInit before_init = nullptr, void* context = nullptr) noexcept
    {
        if (ready_) return ESP_OK;
        if (handle_ || data_) return ESP_ERR_INVALID_STATE;
        if (!bus || config.num_fbs > 1 || config.in_color_format != LCD_COLOR_FMT_RGB565 ||
            !config.video_timing.h_size || !config.video_timing.v_size) return ESP_ERR_INVALID_ARG;
        espos_lcd_dpi_buffer_requirements_t requirements{};
        auto result = espos_lcd_dpi_get_buffer_requirements(&config, &requirements);
        if (result != ESP_OK) return result;
        if (requirements.count != 1 || !requirements.framebuffer_bytes ||
            requirements.allocation_bytes < requirements.framebuffer_bytes ||
            !requirements.alignment || (requirements.alignment & (requirements.alignment - 1)))
            return ESP_ERR_INVALID_ARG;

        data_ = grasp::allocate({.sizeBytes = requirements.allocation_bytes,
            .placement = grasp::Placement::RequireExternal,
            .alignment = requirements.alignment, .capabilities = grasp::Capability::Dma});
        if (!data_) {
            ESP_LOGE(tag, "Cannot allocate %u-byte Grasp DPI framebuffer in DMA-accessible PSRAM; no fallback",
                     unsigned(requirements.allocation_bytes));
            return ESP_ERR_NO_MEM;
        }
        std::memset(data_, 0, requirements.allocation_bytes);
        const espos_lcd_dpi_buffer_t borrowed{data_, requirements.allocation_bytes};
        result = espos_lcd_dpi_validate_buffers(&config, &borrowed, 1);
        if (result == ESP_OK) result = espos_lcd_new_panel_dpi_with_buffers(bus, &config, &borrowed, 1, &handle_);
        void* registered_buffer = nullptr;
        if (result == ESP_OK) result = espos_lcd_dpi_panel_get_frame_buffer(handle_, 1, &registered_buffer);
        if (result == ESP_OK && registered_buffer != data_) {
            ESP_LOGE(tag, "DPI driver did not retain the supplied Grasp framebuffer");
            result = ESP_ERR_INVALID_RESPONSE;
        }
        // The raw DPI panel has no reset method. The board callback resets and
        // initializes its DBI controller before the DPI engine begins scanout.
        if (result == ESP_OK && before_init) result = before_init(context);
        if (result == ESP_OK) result = esp_lcd_panel_init(handle_);
        if (result != ESP_OK) {
            const auto cleanup = release();
            return cleanup == ESP_OK ? result : cleanup;
        }
        ready_ = true;
        ESP_LOGI(tag, "Grasp owns %u-byte DPI scanout framebuffer in PSRAM at %p (%u allocated bytes)",
                 unsigned(requirements.framebuffer_bytes), data_, unsigned(requirements.allocation_bytes));
        return ESP_OK;
    }

    [[nodiscard]] esp_err_t release() noexcept
    {
        ready_ = false;
        if (handle_) {
            const auto result = esp_lcd_panel_del(handle_);
            if (result != ESP_OK) {
                ESP_LOGE(tag, "Cannot delete DPI panel: %s; retaining its Grasp framebuffer", esp_err_to_name(result));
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
    inline static constexpr char tag[] = "dpi_framebuffer";
    esp_lcd_panel_handle_t handle_ = nullptr;
    void* data_ = nullptr;
    bool ready_ = false;
};

} // namespace espos::keyboard::detail

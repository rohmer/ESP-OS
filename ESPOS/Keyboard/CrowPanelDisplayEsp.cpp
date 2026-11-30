#include "espos_keyboard/DisplayPort.h"
#include "espos_keyboard/detail/DisplayDrawBuffer.h"
#include "espos_keyboard/detail/DpiFramebuffer.h"
#include "espos_keyboard/detail/Rgb565WireFormat.h"

#include <cstdint>
#include <memory>
#include <Grasp.h>
#if __has_include("espos_lvgl_config.h")
#include "espos_lvgl_config.h"
#endif

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace espos::keyboard {

esp_err_t attach_crowpanel_touch(lv_display_t* display);

namespace {

constexpr char tag[] = "crowpanel";
constexpr auto backlight_gpio = GPIO_NUM_31;
constexpr auto panel_width = 1024;
constexpr auto panel_height = 600;
constexpr auto pixel_bytes = 2;
#ifdef ESPOS_LVGL_BUFFER_LINES
constexpr auto draw_buffer_bytes = panel_width * ESPOS_LVGL_BUFFER_LINES * pixel_bytes;
constexpr bool double_buffer = ESPOS_LVGL_DOUBLE_BUFFER != 0;
#else
constexpr auto draw_buffer_bytes = panel_width * 16 * pixel_bytes;
constexpr bool double_buffer = false;
#endif
constexpr auto color_format = LV_COLOR_FORMAT_RGB565;

struct Panel {
    esp_ldo_channel_handle_t phy_power = nullptr;
    esp_ldo_channel_handle_t panel_power = nullptr;
    esp_lcd_dsi_bus_handle_t bus = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    detail::DpiFramebuffer framebuffer;
    void* draw_buffer = nullptr;
    void* second_draw_buffer = nullptr;
    std::uint8_t* rotated_buffer = nullptr;
    bool backlight_configured = false;
    bool backlight_on = false;
    bool input_ready = false;

    ~Panel()
    {
        // Retirement below has already stopped the panel and released every
        // fallible SDK resource before the owner's memory can be destroyed.
        grasp::free(rotated_buffer);
        grasp::free(draw_buffer);
        grasp::free(second_draw_buffer);
    }

    esp_err_t shutdown()
    {
        if (backlight_configured) (void)gpio_set_level(backlight_gpio, 0);
        auto result = framebuffer.release();
        if (result != ESP_OK) return result;
        if (io) {
            result = esp_lcd_panel_io_del(io);
            if (result != ESP_OK) return result;
            io = nullptr;
        }
        if (bus) {
            result = esp_lcd_del_dsi_bus(bus);
            if (result != ESP_OK) return result;
            bus = nullptr;
        }
        if (panel_power) {
            result = esp_ldo_release_channel(panel_power);
            if (result != ESP_OK) return result;
            panel_power = nullptr;
        }
        if (phy_power) {
            result = esp_ldo_release_channel(phy_power);
            if (result != ESP_OK) return result;
            phy_power = nullptr;
        }
        return ESP_OK;
    }
};

// Called only by the owning LVGL task. Retain the entire resource graph if a
// driver cannot stop, not just its framebuffer while deleting the DSI bus.
Panel* retained_panel = nullptr;
Panel* active_panel = nullptr;
void retire_panel(Panel* panel)
{
    if (!panel) return;
    if (active_panel == panel) active_panel = nullptr;
    const auto result = panel->shutdown();
    if (result != ESP_OK) {
        retained_panel = panel;
        ESP_LOGE(tag, "Cannot retire display: %s; retaining panel, bus and memory for retry", esp_err_to_name(result));
        return;
    }
    grasp::destroy(panel);
}

esp_err_t prepare_ek79007(void* context)
{
    auto& panel = *static_cast<Panel*>(context);
    // Board-specific DBI initialization, matching Espressif's EK79007 default
    // sequence. The original EK factory creates an SDK-owned DPI framebuffer;
    // this port instead prepares the same controller before the scoped DPI
    // engine starts with caller-owned pixels. No factory symbols are replaced.
    // https://github.com/espressif/esp-iot-solution/blob/master/components/display/lcd/esp_lcd_ek79007/esp_lcd_ek79007.c
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(panel.io, LCD_CMD_SWRESET, nullptr, 0), tag, "reset EK79007");
    vTaskDelay(pdMS_TO_TICKS(20));
    constexpr std::uint8_t two_lanes = 0x10;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(panel.io, 0xb2, &two_lanes, 1), tag, "configure EK79007 lanes");
    constexpr std::uint8_t commands[][2] = {
        {0x80, 0x8b}, {0x81, 0x78}, {0x82, 0x84}, {0x83, 0x88},
        {0x84, 0xa8}, {0x85, 0xe3}, {0x86, 0x88},
    };
    for (const auto& command : commands)
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(panel.io, command[0], &command[1], 1), tag, "initialize EK79007");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(panel.io, LCD_CMD_SLPOUT, nullptr, 0), tag, "wake EK79007");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

esp_err_t open_panel(Panel& panel)
{
    gpio_config_t backlight{};
    backlight.pin_bit_mask = 1ULL << backlight_gpio;
    backlight.mode = GPIO_MODE_OUTPUT;
    ESP_RETURN_ON_ERROR(gpio_set_level(backlight_gpio, 0), tag, "disable backlight");
    ESP_RETURN_ON_ERROR(gpio_config(&backlight), tag, "configure backlight");
    panel.backlight_configured = true;

    esp_ldo_channel_config_t phy_config{};
    phy_config.chan_id = 3;
    phy_config.voltage_mv = 2500;
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&phy_config, &panel.phy_power), tag, "power MIPI DSI PHY");

    // Elecrow's V1.2 LVGL example uses LDO4 for the panel analog supply.
    esp_ldo_channel_config_t panel_power_config{};
    panel_power_config.chan_id = 4;
    panel_power_config.voltage_mv = 3300;
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&panel_power_config, &panel.panel_power), tag, "power CrowPanel LCD");

    esp_lcd_dsi_bus_config_t bus_config{};
    bus_config.num_data_lanes = 2;
    bus_config.phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT;
    bus_config.lane_bit_rate_mbps = 900;
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_config, &panel.bus), tag, "open MIPI DSI bus");

    esp_lcd_dbi_io_config_t io_config{};
    io_config.lcd_cmd_bits = 8;
    io_config.lcd_param_bits = 8;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(panel.bus, &io_config, &panel.io), tag, "open DSI command interface");

    // Timing from Elecrow's V1.2 CrowPanel 9-inch example.
    esp_lcd_dpi_panel_config_t dpi{};
    dpi.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT;
    dpi.dpi_clock_freq_mhz = 51;
    dpi.in_color_format = LCD_COLOR_FMT_RGB565;
    dpi.out_color_format = LCD_COLOR_FMT_RGB565;
    dpi.num_fbs = 1;
    dpi.video_timing.h_size = panel_width;
    dpi.video_timing.v_size = panel_height;
    dpi.video_timing.hsync_back_porch = 160;
    dpi.video_timing.hsync_pulse_width = 70;
    dpi.video_timing.hsync_front_porch = 160;
    dpi.video_timing.vsync_back_porch = 23;
    dpi.video_timing.vsync_pulse_width = 10;
    dpi.video_timing.vsync_front_porch = 12;

    return panel.framebuffer.start(panel.bus, dpi, prepare_ek79007, &panel);
}

void flush(lv_display_t* display, const lv_area_t* area, std::uint8_t* pixels)
{
    auto& panel = *static_cast<Panel*>(lv_display_get_user_data(display));
    auto physical = *area;
    const auto rotation = lv_display_get_rotation(display);
    const auto width = lv_area_get_width(area);
    const auto height = lv_area_get_height(area);
    auto stride = lv_draw_buf_width_to_stride(width, color_format);
    if (rotation != LV_DISPLAY_ROTATION_0) {
        lv_display_rotate_area(display, &physical);
        const auto rotated_stride = lv_area_get_width(&physical) * pixel_bytes;
        lv_draw_rotate(pixels, panel.rotated_buffer, width, height, stride, rotated_stride, rotation, color_format);
        pixels = panel.rotated_buffer;
        stride = rotated_stride;
    }

    // Elecrow's V1.2 LVGL9 BSP uses RGB565 with swap_bytes=true for this panel.
    // Convert after rotation, including only visible pixels in padded rows.
    // https://github.com/Elecrow-RD/CrowPanel-Advanced-9inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen/blob/master/example/V1.2/idf-code/Lesson07-Turn_on_the_screen/peripheral/bsp_illuminate/bsp_illuminate.c
    const auto physical_width = lv_area_get_width(&physical);
    const auto physical_height = lv_area_get_height(&physical);
    auto status = ESP_ERR_INVALID_ARG;
    {
        detail::ScopedRgb565ByteSwap wire_pixels(pixels, static_cast<std::size_t>(physical_width),
            static_cast<std::size_t>(physical_height), stride);
        // The scoped driver copies synchronously into its Grasp-owned PSRAM
        // framebuffer. Restore LVGL's source bytes before flush_ready().
        if (wire_pixels.valid())
            status = esp_lcd_panel_draw_bitmap_2d(panel.framebuffer.handle(), physical.x1, physical.y1,
                physical.x2 + 1, physical.y2 + 1, pixels, stride / pixel_bytes, physical_height,
                0, 0, physical_width, physical_height);
    }
    if (status != ESP_OK) {
        ESP_LOGE(tag, "Could not flush screen: %s", esp_err_to_name(status));
    } else if (!panel.backlight_on && lv_display_flush_is_last(display)) {
        panel.backlight_on = gpio_set_level(backlight_gpio, 1) == ESP_OK;
    }
    lv_display_flush_ready(display);
}

void close_panel(lv_event_t* event)
{
    retire_panel(static_cast<Panel*>(lv_event_get_user_data(event)));
}

}  // namespace

esp_err_t configure_boot_display(lv_display_t* display)
{
    if (!display) return ESP_ERR_INVALID_ARG;
    // This board exposes one physical MIPI display. Refuse a second live
    // instance before changing GPIO/power, so a retained failure graph can
    // never be overwritten by another panel's retirement.
    if (active_panel) return ESP_ERR_INVALID_STATE;
    if (retained_panel) {
        const auto result = retained_panel->shutdown();
        if (result != ESP_OK) return result;
        auto* retired = retained_panel;
        retained_panel = nullptr;
        grasp::destroy(retired);
    }
    std::unique_ptr<Panel, decltype(&retire_panel)> panel(
        grasp::makeUnique<Panel>(grasp::Placement::Internal).release(), retire_panel);
    if (!panel) return ESP_ERR_NO_MEM;

    const auto draw_request = detail::cpu_draw_buffer_request(draw_buffer_bytes);
    panel->draw_buffer = grasp::allocate(draw_request);
    if constexpr (double_buffer) panel->second_draw_buffer = grasp::allocate(draw_request);
    if (!panel->draw_buffer || (double_buffer && !panel->second_draw_buffer)) {
        ESP_LOGE(tag, "Cannot allocate %u x %u-byte LVGL draw buffers in %s; no fallback. Check memory and PSRAM initialization",
                 double_buffer ? 2u : 1u, unsigned(draw_buffer_bytes), detail::draw_buffer_memory_name);
        return ESP_ERR_NO_MEM;
    }
    panel->rotated_buffer = static_cast<std::uint8_t*>(
        grasp::allocate(draw_buffer_bytes, grasp::Placement::RequireExternal));
    if (!panel->rotated_buffer) {
        ESP_LOGE(tag, "Cannot allocate %u-byte PSRAM rotation scratch buffer", unsigned(draw_buffer_bytes));
        return ESP_ERR_NO_MEM;
    }

    ESP_RETURN_ON_ERROR(open_panel(*panel), tag, "open CrowPanel display");
    if (lv_display_add_event_cb(display, close_panel, LV_EVENT_DELETE, panel.get()) == nullptr) return ESP_ERR_NO_MEM;
    lv_display_set_user_data(display, panel.get());
    lv_display_set_color_format(display, color_format);
    lv_display_set_buffers(display, panel->draw_buffer, panel->second_draw_buffer, draw_buffer_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    active_panel = panel.get();
    panel.release();
    ESP_LOGI(tag, "1024x600 MIPI display ready, %u x %u-byte LVGL draw buffers in %s",
             double_buffer ? 2u : 1u, unsigned(draw_buffer_bytes), detail::draw_buffer_memory_name);
    return ESP_OK;
}

esp_err_t configure_display_input(lv_display_t* display)
{
    if (!display) return ESP_ERR_INVALID_ARG;
    auto* panel = static_cast<Panel*>(lv_display_get_user_data(display));
    if (!panel) return ESP_ERR_INVALID_STATE;
    if (panel->input_ready) return ESP_OK;
    const auto touch_status = attach_crowpanel_touch(display);
    if (touch_status != ESP_OK) {
        // A CrowPanel UI requires its touch input as well as panel output.
        // Touch setup rolls back its own partial state. Retain panel output so
        // the early boot screen can explain this required-input failure.
        ESP_LOGE(tag, "Could not start required touch input: %s", esp_err_to_name(touch_status));
        return touch_status;
    }
    panel->input_ready = true;
    return ESP_OK;
}

esp_err_t configure_board_display(lv_display_t* display)
{
    const auto result = configure_boot_display(display);
    return result == ESP_OK ? configure_display_input(display) : result;
}

}  // namespace espos::keyboard

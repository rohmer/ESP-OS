#include "espos_keyboard/DisplayPort.h"

#include <cstdint>
#include <Grasp.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_lcd_ek79007.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"

namespace espos::keyboard {

esp_err_t attach_crowpanel_touch(lv_display_t* display);

namespace {

constexpr char tag[] = "crowpanel";
constexpr auto backlight_gpio = GPIO_NUM_31;
constexpr auto panel_width = 1024;
constexpr auto panel_height = 600;
constexpr auto pixel_bytes = 2;
constexpr auto draw_buffer_bytes = panel_width * 16 * pixel_bytes;
constexpr auto color_format = LV_COLOR_FORMAT_RGB565;

struct Panel {
    esp_ldo_channel_handle_t phy_power = nullptr;
    esp_ldo_channel_handle_t panel_power = nullptr;
    esp_lcd_dsi_bus_handle_t bus = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    esp_lcd_panel_handle_t lcd = nullptr;
    void* draw_buffer = nullptr;
    std::uint8_t* rotated_buffer = nullptr;
    bool backlight_configured = false;
    bool backlight_on = false;

    ~Panel()
    {
        if (backlight_configured) gpio_set_level(backlight_gpio, 0);
        if (lcd != nullptr) esp_lcd_panel_del(lcd);
        if (io != nullptr) esp_lcd_panel_io_del(io);
        if (bus != nullptr) esp_lcd_del_dsi_bus(bus);
        if (panel_power != nullptr) esp_ldo_release_channel(panel_power);
        if (phy_power != nullptr) esp_ldo_release_channel(phy_power);
        grasp::free(rotated_buffer);
        grasp::free(draw_buffer);
    }
};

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

    ek79007_vendor_config_t vendor{};
    vendor.mipi_config.dsi_bus = panel.bus;
    vendor.mipi_config.dpi_config = &dpi;

    esp_lcd_panel_dev_config_t lcd_config{};
    lcd_config.reset_gpio_num = GPIO_NUM_NC;
    lcd_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    lcd_config.bits_per_pixel = 16;
    lcd_config.vendor_config = &vendor;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ek79007(panel.io, &lcd_config, &panel.lcd), tag, "create EK79007 panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel.lcd), tag, "reset EK79007 panel");
    return esp_lcd_panel_init(panel.lcd);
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

    // The default DPI driver copies synchronously from the LVGL buffer into its PSRAM framebuffer.
    const auto physical_width = lv_area_get_width(&physical);
    const auto physical_height = lv_area_get_height(&physical);
    const auto status = esp_lcd_panel_draw_bitmap_2d(panel.lcd, physical.x1, physical.y1,
        physical.x2 + 1, physical.y2 + 1, pixels, stride / pixel_bytes, physical_height,
        0, 0, physical_width, physical_height);
    if (status != ESP_OK) {
        ESP_LOGE(tag, "Could not flush screen: %s", esp_err_to_name(status));
    } else if (!panel.backlight_on && lv_display_flush_is_last(display)) {
        panel.backlight_on = gpio_set_level(backlight_gpio, 1) == ESP_OK;
    }
    lv_display_flush_ready(display);
}

void close_panel(lv_event_t* event)
{
    grasp::destroy(static_cast<Panel*>(lv_event_get_user_data(event)));
}

}  // namespace

esp_err_t configure_board_display(lv_display_t* display)
{
    auto panel = grasp::makeUnique<Panel>(grasp::Placement::Internal);
    if (!panel) return ESP_ERR_NO_MEM;

    panel->draw_buffer = grasp::allocate({
        .sizeBytes = draw_buffer_bytes, .placement = grasp::Placement::Internal, .alignment = 64});
    panel->rotated_buffer = static_cast<std::uint8_t*>(
        grasp::allocate(draw_buffer_bytes, grasp::Placement::RequireExternal));
    if (!panel->draw_buffer || !panel->rotated_buffer) return ESP_ERR_NO_MEM;

    ESP_RETURN_ON_ERROR(open_panel(*panel), tag, "open CrowPanel display");
    if (lv_display_add_event_cb(display, close_panel, LV_EVENT_DELETE, panel.get()) == nullptr) return ESP_ERR_NO_MEM;
    lv_display_set_user_data(display, panel.get());
    lv_display_set_color_format(display, color_format);
    lv_display_set_buffers(display, panel->draw_buffer, nullptr, draw_buffer_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    panel.release();

    const auto touch_status = attach_crowpanel_touch(display);
    if (touch_status != ESP_OK) {
        // A CrowPanel UI requires its touch input as well as panel output.
        // The startup worker's lv_deinit() releases the display-owned panel
        // after this failure; touch setup already rolls back its partial state.
        ESP_LOGE(tag, "Could not start required touch input: %s", esp_err_to_name(touch_status));
        return touch_status;
    }
    return ESP_OK;
}

}  // namespace espos::keyboard

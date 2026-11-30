#include <cstdint>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_gt911.h"
#include "lvgl.h"
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"
#if __has_include("espos_lvgl_config.h")
#include "espos_lvgl_config.h"
#endif

namespace espos::keyboard {
namespace {

// Elecrow CrowPanel Advanced 9-inch ESP32-P4 V1.2, Lesson05 touch wiring.
constexpr auto sda_pin = GPIO_NUM_45;
constexpr auto scl_pin = GPIO_NUM_46;
constexpr auto reset_pin = GPIO_NUM_40;
constexpr auto interrupt_pin = GPIO_NUM_42;
#ifdef ESPOS_LVGL_WIDTH
constexpr std::uint16_t panel_width = ESPOS_LVGL_WIDTH;
constexpr std::uint16_t panel_height = ESPOS_LVGL_HEIGHT;
#else
constexpr std::uint16_t panel_width = 1024;
constexpr std::uint16_t panel_height = 600;
#endif

struct TouchDriver {
    i2c_master_bus_handle_t bus = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    esp_lcd_touch_handle_t controller = nullptr;
    esp_lcd_touch_io_gt911_config_t address{};
    lv_display_t* display = nullptr;
    bool owns_bus = false;
};

TouchDriver touch;

esp_err_t open_bus()
{
    gpio_io_config_t sda{};
    gpio_io_config_t scl{};
    esp_err_t result = gpio_get_io_config(sda_pin, &sda);
    if (result != ESP_OK) return result;
    result = gpio_get_io_config(scl_pin, &scl);
    if (result != ESP_OK) return result;

    // Reuse the board wiring if configured sensors already initialized its bus.
    if (sda.fun_sel == PIN_FUNC_GPIO && scl.fun_sel == PIN_FUNC_GPIO && sda.od && scl.od) {
        if (sda.sig_out == I2C0_SDA_PAD_OUT_IDX && scl.sig_out == I2C0_SCL_PAD_OUT_IDX) {
            return i2c_master_get_bus_handle(0, &touch.bus);
        }
        if (sda.sig_out == I2C1_SDA_PAD_OUT_IDX && scl.sig_out == I2C1_SCL_PAD_OUT_IDX) {
            return i2c_master_get_bus_handle(1, &touch.bus);
        }
    }

    i2c_master_bus_config_t config{};
    config.i2c_port = -1;
    config.sda_io_num = sda_pin;
    config.scl_io_num = scl_pin;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;
    result = i2c_new_master_bus(&config, &touch.bus);
    touch.owns_bus = result == ESP_OK;
    return result;
}

esp_err_t open_controller(std::uint8_t address)
{
    esp_lcd_panel_io_i2c_config_t io_config{};
    io_config.dev_addr = address;
    io_config.scl_speed_hz = 400000;
    io_config.control_phase_bytes = 1;
    io_config.lcd_cmd_bits = 16;
    io_config.flags.disable_control_phase = true;
    io_config.transaction_timeout_ms = 20;
    const auto io_result = esp_lcd_new_panel_io_i2c(touch.bus, &io_config, &touch.io);
    if (io_result != ESP_OK) return io_result;

    touch.address.dev_addr = address;
    esp_lcd_touch_config_t config{};
    config.x_max = panel_width;
    config.y_max = panel_height;
    config.rst_gpio_num = reset_pin;
    config.int_gpio_num = interrupt_pin;
    config.levels.reset = 0;
    config.levels.interrupt = 0;
    // GT911 selects its address from the INT level during reset. The driver
    // applies the reset sequence when the address is supplied as driver data.
    config.driver_data = &touch.address;
    const auto result = esp_lcd_touch_new_i2c_gt911(touch.io, &config, &touch.controller);
    if (result != ESP_OK) {
        esp_lcd_panel_io_del(touch.io);
        touch.io = nullptr;
    }
    return result;
}

void close_touch()
{
    if (touch.controller != nullptr) esp_lcd_touch_del(touch.controller);
    if (touch.io != nullptr) esp_lcd_panel_io_del(touch.io);
    if (touch.owns_bus) i2c_del_master_bus(touch.bus);
    touch = {};
}

void read_touch(lv_indev_t*, lv_indev_data_t* data)
{
    data->state = LV_INDEV_STATE_RELEASED;
    if (esp_lcd_touch_read_data(touch.controller) != ESP_OK) return;

    esp_lcd_touch_point_data_t point{};
    std::uint8_t count = 0;
    if (esp_lcd_touch_get_data(touch.controller, &point, &count, 1) != ESP_OK || count == 0 ||
        point.x >= panel_width || point.y >= panel_height) {
        return;
    }

    // LVGL converts the unrotated panel coordinates to the current orientation.
    data->point.x = point.x;
    data->point.y = point.y;
    data->state = LV_INDEV_STATE_PRESSED;
}

void on_display_delete(lv_event_t* event)
{
    touch.display = nullptr;
    lv_indev_delete(static_cast<lv_indev_t*>(lv_event_get_user_data(event)));
}

void on_input_delete(lv_event_t* event)
{
    if (touch.display != nullptr) {
        lv_display_remove_event_cb_with_user_data(touch.display, on_display_delete, lv_event_get_user_data(event));
    }
    close_touch();
}

}  // namespace

esp_err_t attach_crowpanel_touch(lv_display_t* display)
{
    if (display == nullptr) return ESP_ERR_INVALID_ARG;
    if (touch.controller != nullptr) return ESP_ERR_INVALID_STATE;

    auto result = open_bus();
    if (result != ESP_OK) return result;
    result = open_controller(ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS);
    if (result != ESP_OK) result = open_controller(ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP);
    if (result != ESP_OK) {
        close_touch();
        return result;
    }

    auto* input = lv_indev_create();
    if (input == nullptr) {
        close_touch();
        return ESP_ERR_NO_MEM;
    }
    if (lv_indev_add_event_cb(input, on_input_delete, LV_EVENT_DELETE, input) == nullptr) {
        lv_indev_delete(input);
        close_touch();
        return ESP_ERR_NO_MEM;
    }
    if (lv_display_add_event_cb(display, on_display_delete, LV_EVENT_DELETE, input) == nullptr) {
        lv_indev_delete(input);
        return ESP_ERR_NO_MEM;
    }

    touch.display = display;
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input, display);
    lv_indev_set_read_cb(input, read_touch);
    return ESP_OK;
}

}  // namespace espos::keyboard

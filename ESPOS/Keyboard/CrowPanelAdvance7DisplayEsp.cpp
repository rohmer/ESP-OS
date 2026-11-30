#include "espos_keyboard/DisplayPort.h"
#include "espos_keyboard/CrowPanelAdvance7Display.h"
#include "espos_keyboard/detail/CrowPanelAdvance7.h"
#include "espos_keyboard/detail/DisplayDrawBuffer.h"
#include "espos_keyboard/detail/RgbFramebuffer.h"
#include "espos_lvgl_config.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <Grasp.h>
#include <lgfx/v1/LGFXBase.hpp>
#include <lgfx/v1/Bus.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2c_periph.h"
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"

namespace espos::keyboard {
namespace {
namespace board = detail::advance7;
constexpr char tag[] = "crowpanel_advance7";
constexpr int transaction_timeout_ms = 20;
constexpr std::int64_t retained_touch_us = 250'000;
constexpr std::size_t draw_bytes = std::size_t(board::width) * ESPOS_LVGL_BUFFER_LINES * 2;
static_assert(ESPOS_LVGL_BUFFER_LINES > 0 && ESPOS_LVGL_BUFFER_LINES <= 128);

void delay_ms(unsigned milliseconds)
{
    vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(milliseconds)));
}

// Keep LovyanGFX's framebuffer drawing API while ESP-IDF owns RGB scanout,
// internal DMA bounce buffers and interrupts. Grasp owns the external
// framebuffer borrowed by the public driver. No private registers are accessed.
class NativeRgbBus final : public lgfx::Bus_NULL {
public:
    ~NativeRgbBus() override { release(); }

    bool init() override
    {
        if (framebuffer_.ready()) return true;
        esp_lcd_rgb_panel_config_t config{};
        config.clk_src = LCD_CLK_SRC_PLL160M;
        config.data_width = 16;
        config.in_color_format = LCD_COLOR_FMT_RGB565;
        config.out_color_format = LCD_COLOR_FMT_RGB565;
        config.num_fbs = 1;
        config.bounce_buffer_size_px = board::width * 10;
        config.dma_burst_size = 64;
        config.hsync_gpio_num = static_cast<gpio_num_t>(board::hsync_pin);
        config.vsync_gpio_num = static_cast<gpio_num_t>(board::vsync_pin);
        config.de_gpio_num = static_cast<gpio_num_t>(board::de_pin);
        config.pclk_gpio_num = static_cast<gpio_num_t>(board::pclk_pin);
        config.disp_gpio_num = GPIO_NUM_NC;
        for (std::size_t i = 0; i < board::rgb_pins.size(); ++i)
            config.data_gpio_nums[i] = static_cast<gpio_num_t>(board::rgb_pins[i]);
        config.timings.pclk_hz = board::pixel_clock_hz;
        config.timings.h_res = board::width;
        config.timings.v_res = board::height;
        config.timings.hsync_front_porch = config.timings.hsync_back_porch = 8;
        config.timings.vsync_front_porch = config.timings.vsync_back_porch = 8;
        config.timings.hsync_pulse_width = config.timings.vsync_pulse_width = 4;
        // Elecrow/LovyanGFX polarity 0 means a low idle level.
        config.timings.flags.hsync_idle_low = true;
        config.timings.flags.vsync_idle_low = true;
        // Match the vendor's actual idle/output-edge registers; its
        // pclk_idle_high option is not a literal native idle-level flag.
        config.timings.flags.pclk_active_neg = board::pclk_active_neg;
        config.timings.flags.pclk_idle_high = board::pclk_idle_high;
        config.flags.fb_in_psram = true;

        error_ = framebuffer_.start(config, board::framebuffer_bytes);
        return error_ == ESP_OK;
    }

    void release() override
    {
        const auto result = framebuffer_.release();
        if (result != ESP_OK) error_ = result;
    }
    std::uint8_t* getDMABuffer(std::uint32_t) override
    {
        return framebuffer_.ready() ? static_cast<std::uint8_t*>(framebuffer_.data()) : nullptr;
    }
    esp_err_t error() const noexcept { return error_; }

private:
    detail::RgbFramebuffer framebuffer_;
    esp_err_t error_ = ESP_OK;
};

// Panel_RGB defaults to LovyanGFX's byte-swapped RGB565 format, which its
// original RGB bus compensates for in hardware. The native ESP-IDF RGB bus
// scans ordinary little-endian RGB565 words instead. Set the destination
// format here so every drawing operation, including typed pushImage(), writes
// the correct framebuffer bytes; setSwapBytes() only changes untyped inputs.
class NativeRgb565Panel final : public lgfx::Panel_RGB {
public:
    NativeRgb565Panel()
    {
        _write_depth = _read_depth = lgfx::color_depth_t::rgb565_nonswapped;
    }
};

struct Panel {
    NativeRgbBus rgb;
    NativeRgb565Panel panel;
    lgfx::LGFX_Device gfx;
    i2c_master_bus_handle_t bus = nullptr;
    i2c_master_dev_handle_t controller = nullptr;
    i2c_master_dev_handle_t touch = nullptr;
    lv_indev_t* pointer = nullptr;
    void* draw_buffer = nullptr;
    void* second_buffer = nullptr;
    std::uint8_t* rotated_buffer = nullptr;
    board::TouchPoint current;
    std::int64_t last_touch_us = 0;
    bool owns_bus = false;
    bool illuminated = false;
    bool wake_used = false;

    Panel()
    {
        auto config = panel.config();
        config.memory_width = config.panel_width = board::width;
        config.memory_height = config.panel_height = board::height;
        panel.config(config);
        auto detail = panel.config_detail();
        detail.use_psram = 2;
        panel.config_detail(detail);
        panel.setBus(&rgb);
        gfx.setPanel(&panel);
    }

    ~Panel()
    {
        if (pointer) lv_indev_delete(pointer);
        if (touch) i2c_master_bus_rm_device(touch);
        if (controller) {
            const std::uint8_t command = board::backlight_off;
            i2c_master_transmit(controller, &command, 1, transaction_timeout_ms);
            i2c_master_bus_rm_device(controller);
        }
        if (owns_bus) i2c_del_master_bus(bus);
        if (wake_used) {
            gpio_set_direction(static_cast<gpio_num_t>(board::touch_wake_pin), GPIO_MODE_INPUT);
            gpio_set_pull_mode(static_cast<gpio_num_t>(board::touch_wake_pin), GPIO_FLOATING);
        }
        grasp::free(rotated_buffer);
        grasp::free(second_buffer);
        grasp::free(draw_buffer);
        // panel frees its line table before rgb stops the SDK panel and frees
        // the Grasp framebuffer. The RGB ISR never refers to that line table.
    }
};

esp_err_t add_device(Panel& state, std::uint8_t address, i2c_master_dev_handle_t& device)
{
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = address;
    config.scl_speed_hz = 400'000;
    return i2c_master_bus_add_device(state.bus, &config, &device);
}

esp_err_t open_board_bus(Panel& state)
{
    // The native SDK logs a free-port lookup as an error. Suppress only this
    // bounded early-startup lookup, then immediately restore the prior level.
    const auto log_level = esp_log_level_get("i2c.master");
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    const auto existing = i2c_master_get_bus_handle(0, &state.bus);
    esp_log_level_set("i2c.master", log_level);
    if (existing == ESP_OK) {
        gpio_io_config_t sda{}, scl{};
        ESP_RETURN_ON_ERROR(gpio_get_io_config(static_cast<gpio_num_t>(board::sda_pin), &sda), tag, "inspect SDA");
        ESP_RETURN_ON_ERROR(gpio_get_io_config(static_cast<gpio_num_t>(board::scl_pin), &scl), tag, "inspect SCL");
        if (!sda.od || !scl.od || sda.fun_sel != PIN_FUNC_GPIO || scl.fun_sel != PIN_FUNC_GPIO ||
            sda.sig_out != i2c_periph_signal[0].sda_out_sig ||
            scl.sig_out != i2c_periph_signal[0].scl_out_sig) {
            return ESP_ERR_INVALID_STATE;
        }
    } else {
        i2c_master_bus_config_t config{};
        config.i2c_port = 0; // Claim the board bus before ConfiguredDrivers allocates its optional bus.
        config.sda_io_num = static_cast<gpio_num_t>(board::sda_pin);
        config.scl_io_num = static_cast<gpio_num_t>(board::scl_pin);
        config.clk_source = I2C_CLK_SRC_DEFAULT;
        config.glitch_ignore_cnt = 7;
        config.flags.enable_internal_pullup = true;
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &state.bus), tag, "open board I2C0");
        state.owns_bus = true;
    }
    // The controller can take a short time to boot. Never copy the example's
    // unbounded while(1): ten 20 ms transactions and ten 20 ms waits are bounded.
    esp_err_t result = ESP_ERR_TIMEOUT;
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        result = i2c_master_probe(state.bus, board::controller_address, transaction_timeout_ms);
        if (result == ESP_OK) break;
        delay_ms(20);
    }
    if (result != ESP_OK) return result;
    return add_device(state, board::controller_address, state.controller);
}

esp_err_t command(Panel& state, std::uint8_t value)
{
    return i2c_master_transmit(state.controller, &value, 1, transaction_timeout_ms);
}

esp_err_t reset_touch(Panel& state)
{
    const auto pin = static_cast<gpio_num_t>(board::touch_wake_pin);
    ESP_RETURN_ON_ERROR(gpio_set_level(pin, 0), tag, "prepare touch wake");
    ESP_RETURN_ON_ERROR(gpio_set_direction(pin, GPIO_MODE_OUTPUT), tag, "pull touch wake low");
    state.wake_used = true;
    delay_ms(120);
    // The board has the pull-up; INPUT releases the line rather than driving it high.
    const auto result = gpio_set_direction(pin, GPIO_MODE_INPUT);
    if (result == ESP_OK) gpio_set_pull_mode(pin, GPIO_FLOATING);
    delay_ms(100);
    return result;
}

esp_err_t open_touch(Panel& state)
{
    esp_err_t result = ESP_ERR_NOT_FOUND;
    const auto address = board::discover_touch_address([&](std::uint8_t candidate) {
        result = i2c_master_probe(state.bus, candidate, transaction_timeout_ms);
        return result == ESP_OK;
    }, [&] {
        result = command(state, board::activate_touch);
        if (result == ESP_OK) result = reset_touch(state);
        return result == ESP_OK;
    });
    if (address == 0) return result;
    result = add_device(state, address, state.touch);
    if (result == ESP_OK) ESP_LOGI(tag, "GT911 touch ready at I2C address 0x%02x", unsigned(address));
    return result;
}

esp_err_t read_register(Panel& state, std::uint16_t address, std::uint8_t* output, std::size_t bytes)
{
    const std::uint8_t command[] = {static_cast<std::uint8_t>(address >> 8), static_cast<std::uint8_t>(address)};
    return i2c_master_transmit_receive(state.touch, command, sizeof(command), output, bytes, transaction_timeout_ms);
}

esp_err_t acknowledge_touch(Panel& state)
{
    const std::uint8_t clear[] = {static_cast<std::uint8_t>(board::touch_status_register >> 8),
        static_cast<std::uint8_t>(board::touch_status_register), 0};
    return i2c_master_transmit(state.touch, clear, sizeof(clear), transaction_timeout_ms);
}

void on_input_delete(lv_event_t* event)
{
    auto& state = *static_cast<Panel*>(lv_event_get_user_data(event));
    state.pointer = nullptr;
    state.current = {};
    if (state.touch) {
        i2c_master_bus_rm_device(state.touch);
        state.touch = nullptr;
    }
}

void on_display_delete(lv_event_t* event)
{
    auto* display = static_cast<lv_display_t*>(lv_event_get_target(event));
    lv_display_set_user_data(display, nullptr);
    grasp::destroy(static_cast<Panel*>(lv_event_get_user_data(event)));
}

}  // namespace

void my_display_flush(lv_display_t* display, const lv_area_t* area, std::uint8_t* pixels)
{
    if (!display) return;
    auto* state = static_cast<Panel*>(lv_display_get_user_data(display));
    if (!state || !area || !pixels) {
        lv_display_flush_ready(display);
        return;
    }
    auto physical = *area;
    const auto rotation = lv_display_get_rotation(display);
    auto width = lv_area_get_width(area);
    auto height = lv_area_get_height(area);
    auto stride = lv_draw_buf_width_to_stride(width, LV_COLOR_FORMAT_RGB565);
    if (rotation != LV_DISPLAY_ROTATION_0) {
        lv_display_rotate_area(display, &physical);
        const auto rotated_stride = lv_area_get_width(&physical) * 2;
        if (std::size_t(rotated_stride) * lv_area_get_height(&physical) > draw_bytes) {
            ESP_LOGE(tag, "Rotated refresh exceeds configured draw buffer");
            lv_display_flush_ready(display);
            return;
        }
        lv_draw_rotate(pixels, state->rotated_buffer, width, height, stride, rotated_stride,
                       rotation, LV_COLOR_FORMAT_RGB565);
        pixels = state->rotated_buffer;
        stride = rotated_stride;
        width = lv_area_get_width(&physical);
        height = lv_area_get_height(&physical);
    }
    // Dirty areas can have padded rows. Never let padding shift the next row.
    if (stride == static_cast<std::uint32_t>(width * 2)) {
        state->gfx.pushImage(physical.x1, physical.y1, width, height, reinterpret_cast<lgfx::rgb565_t*>(pixels));
    } else {
        for (int row = 0; row < height; ++row)
            state->gfx.pushImage(physical.x1, physical.y1 + row, width, 1,
                                 reinterpret_cast<lgfx::rgb565_t*>(pixels + row * stride));
    }
    // Panel_RGB writes synchronously into the driver's PSRAM framebuffer.
    // display() also writes back its modified cache range before scanout.
    state->gfx.display(physical.x1, physical.y1, width, height);
    if (!state->illuminated && lv_display_flush_is_last(display))
        state->illuminated = command(*state, board::full_brightness) == ESP_OK;
    lv_display_flush_ready(display);
}

void my_touchpad_read(lv_indev_t* input, lv_indev_data_t* data)
{
    data->state = LV_INDEV_STATE_RELEASED;
    auto* state = static_cast<Panel*>(lv_indev_get_user_data(input));
    if (!state || !state->touch) return;
    std::uint8_t status = 0;
    if (read_register(*state, board::touch_status_register, &status, 1) != ESP_OK) {
        state->current = {};
        return;
    }
    if (status & 0x80) {
        std::array<std::uint8_t, 8> point{};
        if ((status & 0x0f) != 0 && read_register(*state, board::touch_point_register, point.data(), point.size()) == ESP_OK)
            board::decode_touch_point(status, point.data(), point.size(), state->current);
        else
            state->current = {};
        if (acknowledge_touch(*state) != ESP_OK) state->current = {};
        state->last_touch_us = esp_timer_get_time();
    } else if (esp_timer_get_time() - state->last_touch_us > retained_touch_us) {
        state->current = {};
    }
    // LVGL applies the display rotation once, from these physical coordinates.
    if (state->current.pressed) {
        data->point.x = state->current.x;
        data->point.y = state->current.y;
        data->state = LV_INDEV_STATE_PRESSED;
    }
}

esp_err_t configure_boot_display(lv_display_t* display)
{
    if (!display || lv_display_get_user_data(display)) return ESP_ERR_INVALID_ARG;
    if (ESPOS_LVGL_WIDTH != board::width || ESPOS_LVGL_HEIGHT != board::height)
        return ESP_ERR_INVALID_ARG;
    // Upstream graphics constructors are not declared noexcept. Keep their
    // control storage in Grasp, and translate a construction failure rather
    // than claiming an infallible constructor or leaking its raw storage.
    auto* storage = grasp::allocate({.sizeBytes=sizeof(Panel),
        .placement=grasp::Placement::Internal,.alignment=alignof(Panel)});
    if (!storage) return ESP_ERR_NO_MEM;
    grasp::UniquePtr<Panel> state;
    try {
        state.reset(std::construct_at(static_cast<Panel*>(storage)));
    } catch (const std::bad_alloc&) {
        grasp::free(storage);
        return ESP_ERR_NO_MEM;
    } catch (...) {
        grasp::free(storage);
        return ESP_FAIL;
    }
    // LovyanGFX's framebuffer port copies these pixels synchronously on the
    // CPU; RGB DMA consumes only the driver's separate framebuffer/buffers.
    const auto draw_request = detail::cpu_draw_buffer_request(draw_bytes);
    state->draw_buffer = grasp::allocate(draw_request);
    if (ESPOS_LVGL_DOUBLE_BUFFER) state->second_buffer = grasp::allocate(draw_request);
    if (!state->draw_buffer || (ESPOS_LVGL_DOUBLE_BUFFER && !state->second_buffer)) {
        ESP_LOGE(tag, "Cannot allocate %u x %u-byte LVGL draw buffers in %s; no fallback. Check memory and PSRAM initialization",
                 ESPOS_LVGL_DOUBLE_BUFFER ? 2u : 1u, unsigned(draw_bytes), detail::draw_buffer_memory_name);
        return ESP_ERR_NO_MEM;
    }
    state->rotated_buffer = static_cast<std::uint8_t*>(grasp::allocate({
        .sizeBytes=draw_bytes,.placement=grasp::Placement::RequireExternal,.alignment=64}));
    if (!state->rotated_buffer) {
        ESP_LOGE(tag, "Cannot allocate %u-byte PSRAM rotation scratch buffer", unsigned(draw_bytes));
        return ESP_ERR_NO_MEM;
    }
    ESP_RETURN_ON_ERROR(open_board_bus(*state), tag, "initialize board controller");
    ESP_RETURN_ON_ERROR(command(*state, board::backlight_off), tag, "blank backlight during setup");
    if (!state->gfx.init_without_reset(true))
        return state->rgb.error() != ESP_OK ? state->rgb.error() : ESP_ERR_NO_MEM;
    state->gfx.fillScreen(0);
    state->gfx.display();
    if (!lv_display_add_event_cb(display, on_display_delete, LV_EVENT_DELETE, state.get())) return ESP_ERR_NO_MEM;
    lv_display_set_resolution(display, board::width, board::height);
    lv_display_set_user_data(display, state.get());
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, state->draw_buffer, state->second_buffer, draw_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, my_display_flush);
    state.release();
    ESP_LOGI(tag, "800x480 native RGB ready, %u line%s, %s draw buffers in %s",
             ESPOS_LVGL_BUFFER_LINES, ESPOS_LVGL_BUFFER_LINES == 1 ? "" : "s",
             ESPOS_LVGL_DOUBLE_BUFFER ? "two" : "one", detail::draw_buffer_memory_name);
    ESP_LOGI(tag, "RGB565 framebuffer: native byte order");
    return ESP_OK;
}

esp_err_t configure_display_input(lv_display_t* display)
{
    if (!display) return ESP_ERR_INVALID_ARG;
    auto* state = static_cast<Panel*>(lv_display_get_user_data(display));
    if (!state) return ESP_ERR_INVALID_STATE;
    if (state->pointer) return ESP_OK;
    ESP_RETURN_ON_ERROR(open_touch(*state), tag, "activate GT911 input");
    auto* input = lv_indev_create();
    if (!input) {
        i2c_master_bus_rm_device(state->touch);
        state->touch = nullptr;
        return ESP_ERR_NO_MEM;
    }
    if (!lv_indev_add_event_cb(input, on_input_delete, LV_EVENT_DELETE, state)) {
        lv_indev_delete(input);
        i2c_master_bus_rm_device(state->touch);
        state->touch = nullptr;
        return ESP_ERR_NO_MEM;
    }
    state->pointer = input;
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input, display);
    lv_indev_set_user_data(input, state);
    lv_indev_set_read_cb(input, my_touchpad_read);
    return ESP_OK;
}

esp_err_t configure_board_display(lv_display_t* display)
{
    const auto result = configure_boot_display(display);
    return result == ESP_OK ? configure_display_input(display) : result;
}

}  // namespace espos::keyboard

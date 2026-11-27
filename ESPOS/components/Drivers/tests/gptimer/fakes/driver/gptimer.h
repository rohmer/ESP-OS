#pragma once
#include <cstdint>

using esp_err_t = int;
inline constexpr esp_err_t ESP_OK = 0;
inline constexpr esp_err_t ESP_FAIL = -1;
inline constexpr esp_err_t ESP_ERR_INVALID_ARG = 0x102;
inline constexpr esp_err_t ESP_ERR_INVALID_STATE = 0x103;
inline constexpr esp_err_t ESP_ERR_NOT_SUPPORTED = 0x106;
inline constexpr esp_err_t ESP_ERR_NO_MEM = 0x101;
inline constexpr esp_err_t ESP_ERR_NOT_FOUND = 0x105;

enum gptimer_clock_source_t { GPTIMER_CLK_SRC_DEFAULT = 1, GPTIMER_CLK_SRC_TEST = 2 };
enum gptimer_count_direction_t { GPTIMER_COUNT_DOWN, GPTIMER_COUNT_UP };
struct gptimer_t;
using gptimer_handle_t = gptimer_t*;
struct gptimer_alarm_event_data_t { std::uint64_t count_value; std::uint64_t alarm_value; };
using gptimer_alarm_cb_t = bool (*)(gptimer_handle_t, const gptimer_alarm_event_data_t*, void*);
struct gptimer_event_callbacks_t { gptimer_alarm_cb_t on_alarm; };
struct gptimer_config_t {
    gptimer_clock_source_t clk_src;
    gptimer_count_direction_t direction;
    std::uint32_t resolution_hz;
    int intr_priority;
    struct { std::uint32_t intr_shared : 1; std::uint32_t allow_pd : 1; } flags;
};
struct gptimer_alarm_config_t {
    std::uint64_t alarm_count;
    std::uint64_t reload_count;
    struct { std::uint32_t auto_reload_on_alarm : 1; } flags;
};

esp_err_t gptimer_new_timer(const gptimer_config_t*, gptimer_handle_t*);
esp_err_t gptimer_del_timer(gptimer_handle_t);
esp_err_t gptimer_enable(gptimer_handle_t);
esp_err_t gptimer_disable(gptimer_handle_t);
esp_err_t gptimer_start(gptimer_handle_t);
esp_err_t gptimer_stop(gptimer_handle_t);
esp_err_t gptimer_register_event_callbacks(gptimer_handle_t, const gptimer_event_callbacks_t*, void*);
esp_err_t gptimer_set_alarm_action(gptimer_handle_t, const gptimer_alarm_config_t*);
esp_err_t gptimer_set_raw_count(gptimer_handle_t, std::uint64_t);
esp_err_t gptimer_get_raw_count(gptimer_handle_t, std::uint64_t*);
esp_err_t gptimer_get_captured_count(gptimer_handle_t, std::uint64_t*);
esp_err_t gptimer_get_resolution(gptimer_handle_t, std::uint32_t*);

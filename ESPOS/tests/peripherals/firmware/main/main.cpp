#include <Peripherals.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdint>
#include <cstdlib>

namespace {
using namespace espos::drivers;
unsigned checks = 0;
TaskHandle_t waiting_task = nullptr;

void check(bool okay, const char* expression, int line)
{
    ++checks;
    if (!okay) {
        ESP_LOGE("peripherals", "PERIPHERAL_FAILED line=%d %s", line, expression);
        std::abort();
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

bool IRAM_ATTR alarm_callback(gptimer_handle_t, const gptimer_alarm_event_data_t*, void*)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(waiting_task, &woken);
    return woken == pdTRUE;
}

void timer_contract()
{
    GpTimerDriver timer;
    CHECK(timer.open() == ESP_OK);
    CHECK(timer.open() == ESP_ERR_INVALID_STATE);
    std::uint32_t resolution = 0;
    CHECK(timer.get_resolution(resolution) == ESP_OK && resolution == 1000000);
    waiting_task = xTaskGetCurrentTaskHandle();
    CHECK(timer.register_alarm_callback(alarm_callback) == ESP_OK);
    CHECK(timer.set_raw_count(0) == ESP_OK);
    CHECK(timer.set_alarm({10000, 0, true}) == ESP_OK);
    CHECK(timer.enable() == ESP_OK);
    CHECK(timer.start() == ESP_OK);
    CHECK(ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)) != 0);
    std::uint64_t count = 0;
    CHECK(timer.get_raw_count(count) == ESP_OK);
    CHECK(timer.stop() == ESP_OK);
    CHECK(timer.disable() == ESP_OK);
    CHECK(timer.close() == ESP_OK);
    CHECK(timer.close() == ESP_OK);
    waiting_task = nullptr;
    ESP_LOGI("peripherals", "PERIPHERAL_GPTIMER_OK irq=1 counter=%llu",
             static_cast<unsigned long long>(count));
}

#if !PERIPHERALS_QEMU_TIMER_ONLY
void analog_contract()
{
    // Physical ADC calibration/conversion is not emulated reliably in QEMU.
    // Hardware access is an explicit opt-in for a correctly wired real board.
    AdcDriver adc;
#if PERIPHERALS_RUN_ANALOG_HARDWARE
    CHECK(adc.open() == ESP_OK);
    CHECK(adc.configure_channel(ADC_CHANNEL_0) == ESP_OK);
    CHECK(adc.close() == ESP_OK);
#else
    AdcDriver::Config invalid{};
    invalid.unit = static_cast<adc_unit_t>(-1);
    CHECK(adc.open(invalid) == ESP_ERR_INVALID_ARG);
    CHECK(!adc.is_open());
#endif
    CHECK(adc.close() == ESP_OK);
    DacDriver dac;
#if SOC_DAC_SUPPORTED
#if PERIPHERALS_RUN_ANALOG_HARDWARE
    // Compiled/linked on ESP32. Run on hardware with a suitable output circuit.
    CHECK(dac.open() == ESP_OK);
    CHECK(dac.write(128) == ESP_OK);
    CHECK(dac.close() == ESP_OK);
#else
    CHECK(!dac.is_open());
    CHECK(dac.close() == ESP_OK);
#endif
#else
    CHECK(dac.open() == ESP_ERR_NOT_SUPPORTED);
    CHECK(!dac.is_open());
#endif
    ESP_LOGI("peripherals", "PERIPHERAL_ANALOG_OK dac_supported=%d", DacDriver::supported());
}
#endif

void twai_contract()
{
    // Invalid GPIOs must be rejected before hardware access. CAN bus/RX/TX
    // behavior is covered by deterministic fakes and the hardware example.
    TwaiController twai;
#if defined(SOC_TWAI_SUPPORTED) && SOC_TWAI_SUPPORTED
    CHECK(twai.open({}) == ESP_ERR_INVALID_ARG);
#else
    CHECK(twai.open({}) == ESP_ERR_NOT_SUPPORTED);
#endif
    CHECK(!twai.is_open());
    CHECK(twai.close() == ESP_OK);
    ESP_LOGI("peripherals", "PERIPHERAL_TWAI_VALIDATION_OK");
}

void digital_validation_contract()
{
    // Force real SDK linking for each public controller without energizing
    // unknown physical pins or depending on emulator peripheral models.
    GpioDriver gpio;
    CHECK(gpio.open({}) == ESP_ERR_INVALID_ARG);
    CHECK(!gpio.is_open());
    CHECK(gpio.close() == ESP_OK);
    LedcDriver pwm;
    CHECK(pwm.open({}) == ESP_ERR_INVALID_ARG);
    CHECK(!pwm.is_open());
    CHECK(pwm.close() == ESP_OK);
    RmtTxDriver tx;
    RmtRxDriver rx;
#if defined(SOC_RMT_SUPPORTED) && SOC_RMT_SUPPORTED
    CHECK(tx.open({}) == ESP_ERR_INVALID_ARG);
    CHECK(rx.open({}) == ESP_ERR_INVALID_ARG);
#else
    CHECK(tx.open({}) == ESP_ERR_NOT_SUPPORTED);
    CHECK(rx.open({}) == ESP_ERR_NOT_SUPPORTED);
#endif
    CHECK(tx.close() == ESP_OK);
    CHECK(rx.close() == ESP_OK);
    PcntDriver counter;
    PcntDriver::Config invalid_counter{};
    invalid_counter.low_limit = 0;
    invalid_counter.high_limit = 0;
#if defined(SOC_PCNT_SUPPORTED) && SOC_PCNT_SUPPORTED
    CHECK(counter.open(invalid_counter) == ESP_ERR_INVALID_ARG);
#else
    CHECK(counter.open(invalid_counter) == ESP_ERR_NOT_SUPPORTED);
#endif
    CHECK(counter.close() == ESP_OK);
    ESP_LOGI("peripherals", "PERIPHERAL_DIGITAL_VALIDATION_OK rmt_supported=%d pcnt_supported=%d",
             RmtTxDriver::supported(), PcntDriver::supported());
}
}

extern "C" void app_main()
{
    ESP_LOGI("peripherals", "PERIPHERAL_BEGIN");
    timer_contract();
#if !PERIPHERALS_QEMU_TIMER_ONLY
    analog_contract();
#endif
    twai_contract();
    digital_validation_contract();
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("peripherals", "PERIPHERAL_DONE checks=%u internal_free=%u", checks,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
}

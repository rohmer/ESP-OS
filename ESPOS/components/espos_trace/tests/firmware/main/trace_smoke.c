#include "espos/Trace.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <assert.h>
#include <stdio.h>

static QueueHandle_t queue;
static void producer(void *unused)
{
    (void)unused;
    for (unsigned n = 0; n < 8; ++n) {
        espos_trace_user("producer", n);
        assert(xQueueSend(queue, &n, pdMS_TO_TICKS(50)) == pdTRUE);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    vTaskDelete(NULL);
}
static void consumer(void *unused)
{
    (void)unused;
    for (unsigned n = 0; n < 8; ++n) {
        unsigned received;
        assert(xQueueReceive(queue, &received, pdMS_TO_TICKS(100)) == pdTRUE);
        espos_trace_user("consumer", received);
    }
    vTaskDelete(NULL);
}
void app_main(void)
{
    assert(espos_trace_is_running()); /* SDK initialized capture before main. */
    queue = xQueueCreate(2, sizeof(unsigned));
    assert(queue);
    vQueueAddToRegistry(queue, "smoke queue");
    assert(xTaskCreatePinnedToCore(consumer, "trace_consumer", 3072, NULL, 2, NULL, 0) == pdPASS);
    assert(xTaskCreatePinnedToCore(producer, "trace_producer", 3072, NULL, 2, NULL, 1) == pdPASS);
    vTaskDelay(pdMS_TO_TICKS(100));
    vQueueDelete(queue);
    for (unsigned n = 0; n < 160; ++n) espos_trace_user("force overwrite", n);
    /* Leave real task switches after the forced overflow in the snapshot. */
    vTaskDelay(pdMS_TO_TICKS(20));
    espos_trace_user("snapshot complete", 42);
    puts("ESPOS_TRACE_SNAPSHOT_BEGIN");
    assert(espos_trace_dump_console() == ESP_OK);
    assert(!espos_trace_is_running());
    puts("ESPOS_TRACE_SMOKE_DONE");
}

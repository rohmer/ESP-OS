#include "sdkconfig.h"
#include "espos/Trace.h"
#include "trace_recorder.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_trace.h"
#include "esp_trace_registry.h"
#include "esp_trace_port_encoder.h"
#include "spinlock.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <inttypes.h>
#include <stdio.h>

static DRAM_ATTR etr_record_t s_records[CONFIG_ESPOS_TRACE_BUFFER_EVENTS];
static DRAM_ATTR etr_recorder_t s_recorder;
static DRAM_ATTR spinlock_t s_lock = SPINLOCK_INITIALIZER;
static DRAM_ATTR volatile bool s_initialized;
static DRAM_ATTR volatile uint32_t s_contended[ETR_MAX_CORES];
static DRAM_ATTR uint32_t s_seen_contended[ETR_MAX_CORES];
static DRAM_ATTR volatile uintptr_t s_native_current[ETR_MAX_CORES];
static DRAM_ATTR volatile uintptr_t s_stream_actor;
DRAM_ATTR const char espos_trace_reason_delay[] = "delay";
DRAM_ATTR const char espos_trace_reason_until[] = "delay_until";
DRAM_ATTR const char espos_trace_reason_send[] = "queue_send";
DRAM_ATTR const char espos_trace_reason_receive[] = "queue_receive";
static SemaphoreHandle_t s_output_mutex;
static TaskHandle_t s_worker;
static bool s_worker_starting;

static inline uint32_t IRAM_ATTR irq_disable(void)
{
#if __XTENSA__
    return XTOS_SET_INTLEVEL(XCHAL_EXCM_LEVEL);
#else
    return rv_utils_set_intlevel_regval(RVHAL_EXCM_LEVEL_CLIC);
#endif
}

static inline void IRAM_ATTR irq_restore(uint32_t state)
{
#if __XTENSA__
    XTOS_RESTORE_INTLEVEL(state);
#else
    rv_utils_restore_intlevel_regval(state);
#endif
}

static void IRAM_ATTR reconcile_drops(void)
{
    for (unsigned c = 0; c < ETR_MAX_CORES; ++c) {
        uint32_t current = s_contended[c];
        uint32_t delta = current - s_seen_contended[c];
        s_seen_contended[c] = current;
        if (s_recorder.running) {
            s_recorder.sequence += delta;
            s_recorder.overwritten += delta;
        }
    }
}

/* Producers never wait for another core while holding a kernel lock. Interrupts
 * stay masked throughout our own short critical section; no RTOS lock is used. */
static bool IRAM_ATTR capture_lock(uint32_t *state)
{
    *state = irq_disable();
    if (!s_initialized) { irq_restore(*state); return false; }
    if (!spinlock_acquire(&s_lock, SPINLOCK_NO_WAIT)) {
        if (s_recorder.running) ++s_contended[esp_cpu_get_core_id()];
        irq_restore(*state);
        return false;
    }
    reconcile_drops();
    /* Actual current handles are updated even if a switch event is dropped.
     * Queue/marker attribution must not silently retain the previous task. */
    s_recorder.current[esp_cpu_get_core_id()] = s_native_current[esp_cpu_get_core_id()];
    return true;
}

static uint32_t control_lock(void)
{
    uint32_t state = irq_disable();
    spinlock_acquire(&s_lock, SPINLOCK_WAIT_FOREVER);
    reconcile_drops();
    return state;
}

static void IRAM_ATTR unlock(uint32_t state)
{
    spinlock_release(&s_lock);
    irq_restore(state);
}

void IRAM_ATTR espos_trace_hook_task(uint16_t type, uintptr_t task, const char *name,
                                    uint32_t priority, int64_t value)
{
    uint32_t entry_state = irq_disable();
    unsigned core = esp_cpu_get_core_id();
    if (type == 3) s_native_current[core] = task;
    else if (type == 4 && s_native_current[core] == task) s_native_current[core] = 0;
    uint32_t state;
    if (!capture_lock(&state)) { irq_restore(entry_state); return; }
    etr_task(&s_recorder, (uint64_t)esp_timer_get_time(), esp_cpu_get_core_id(),
             type, task, name, priority, value);
    unlock(state);
    irq_restore(entry_state);
}

void IRAM_ATTR espos_trace_hook_queue(uint16_t type, uintptr_t queue, int64_t value,
                                     const char *name)
{
    if (s_stream_actor && s_native_current[esp_cpu_get_core_id()] == s_stream_actor) return;
    uint32_t state;
    if (!capture_lock(&state)) return;
    etr_queue(&s_recorder, (uint64_t)esp_timer_get_time(), esp_cpu_get_core_id(),
              type, queue, value, name);
    unlock(state);
}

void IRAM_ATTR espos_trace_hook_block(uintptr_t queue, int64_t value, const char *reason)
{
    if (s_stream_actor && s_native_current[esp_cpu_get_core_id()] == s_stream_actor) return;
    uint32_t state;
    if (!capture_lock(&state)) return;
    etr_block(&s_recorder, (uint64_t)esp_timer_get_time(), esp_cpu_get_core_id(),
              queue, value, reason);
    unlock(state);
}

void IRAM_ATTR espos_trace_user(const char *label, int64_t value)
{
    uint32_t state;
    if (!capture_lock(&state)) return;
    etr_marker(&s_recorder, (uint64_t)esp_timer_get_time(), esp_cpu_get_core_id(), label, value);
    unlock(state);
}

/* This mutex is used only by normal-task console/control operations. A racing
 * first caller may allocate a temporary extra mutex, then disposes it outside
 * the recorder lock. Hot callbacks never take it. */
static SemaphoreHandle_t output_mutex(void)
{
    uint32_t state = control_lock();
    SemaphoreHandle_t result = s_output_mutex;
    unlock(state);
    if (result) return result;
    SemaphoreHandle_t candidate = xSemaphoreCreateMutex();
    if (!candidate) return NULL;
    state = control_lock();
    if (!s_output_mutex) { s_output_mutex = candidate; candidate = NULL; }
    result = s_output_mutex;
    unlock(state);
    if (candidate) vSemaphoreDelete(candidate);
    return result;
}

esp_err_t espos_trace_start(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    SemaphoreHandle_t mutex = output_mutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    xSemaphoreTake(mutex, portMAX_DELAY);
    uint32_t state = control_lock();
    etr_start(&s_recorder);
    unlock(state);
    xSemaphoreGive(mutex);
    return ESP_OK;
}

void espos_trace_stop(void)
{
    if (!s_initialized) return;
    uint32_t state = control_lock();
    s_recorder.running = false;
    unlock(state);
}

bool espos_trace_is_running(void)
{
    if (!s_initialized) return false;
    uint32_t state = control_lock();
    bool running = s_recorder.running;
    unlock(state);
    return running;
}

static void print_record(uint32_t session, const etr_record_t *e)
{
    static const char hex[] = "0123456789abcdef";
    char encoded[ETR_TEXT_SIZE * 2];
    size_t n = 0;
    for (size_t i = 0; i < ETR_TEXT_SIZE - 1 && e->text[i]; ++i) {
        unsigned char ch = (unsigned char)e->text[i];
        encoded[n++] = hex[ch >> 4]; encoded[n++] = hex[ch & 15];
    }
    encoded[n] = 0;
    printf("@ETR,1,E,%" PRIu32 ",%" PRIu64 ",%" PRIu64 ",%u,%u,%" PRIu32 ",%" PRIu32 ",%" PRId64 ",%s\n",
           session, e->sequence, e->timestamp_us, e->core, e->type,
           e->object_id, e->related_id, e->value, encoded);
}

static void print_header(uint32_t session)
{
    printf("@ETR,1,H,%" PRIu32 ",1000000,%u,%u\n", session,
           (unsigned)configNUMBER_OF_CORES, (unsigned)CONFIG_ESPOS_TRACE_BUFFER_EVENTS);
}

static void print_dictionary(uint32_t session)
{
    uint32_t state = control_lock();
    size_t count = s_recorder.object_count;
    unlock(state);
    for (size_t i = 0; i < count; ++i) {
        etr_record_t definition;
        state = control_lock();
        etr_definition(&s_recorder.objects[i], &definition);
        unlock(state);
        print_record(session, &definition);
    }
}

static void print_stats(uint32_t session)
{
    uint32_t state = control_lock();
    uint64_t overwritten = s_recorder.overwritten;
    uint64_t object_drops = s_recorder.object_drops;
    unlock(state);
    printf("@ETR,1,S,%" PRIu32 ",%" PRIu64 ",%" PRIu64 "\n", session, overwritten, object_drops);
}

esp_err_t espos_trace_dump_console(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    SemaphoreHandle_t mutex = output_mutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    xSemaphoreTake(mutex, portMAX_DELAY);
    uint32_t state = control_lock();
    s_recorder.running = false;
    uint32_t session = s_recorder.session;
    size_t count = s_recorder.count;
    size_t first = (s_recorder.head + s_recorder.capacity - count) % s_recorder.capacity;
    unlock(state);
    print_header(session);
    print_dictionary(session);
    for (size_t i = 0; i < count; ++i) {
        etr_record_t copy;
        state = control_lock();
        copy = s_recorder.records[(first + i) % s_recorder.capacity];
        unlock(state);
        print_record(session, &copy);
    }
    print_stats(session);
    fflush(stdout);
    xSemaphoreGive(mutex);
    return ESP_OK;
}

static void stream_worker(void *unused)
{
    (void)unused;
    uintptr_t worker_handle = (uintptr_t)xTaskGetCurrentTaskHandle();
    s_stream_actor = worker_handle;
    uint32_t state = control_lock();
    s_recorder.excluded_actor = worker_handle;
    unlock(state);
    uint32_t session = 0;
    uint64_t cursor = 0;
    int64_t next_metadata = 0;
    etr_record_t batch[16];
    for (;;) {
        SemaphoreHandle_t mutex = output_mutex();
        if (!mutex) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
        xSemaphoreTake(mutex, portMAX_DELAY);
        state = control_lock();
        bool running = s_recorder.running;
        uint32_t current_session = s_recorder.session;
        unlock(state);
        if (running) {
            int64_t now = esp_timer_get_time();
            if (session != current_session) { session = current_session; cursor = 0; next_metadata = 0; }
            if (now >= next_metadata) {
                print_header(session);
                print_dictionary(session);
                print_stats(session);
                next_metadata = now + 1000000;
            }
            size_t count = 0;
            state = control_lock();
            size_t first = (s_recorder.head + s_recorder.capacity - s_recorder.count) % s_recorder.capacity;
            for (size_t i = 0; i < s_recorder.count && count < 16; ++i) {
                const etr_record_t *e = &s_recorder.records[(first + i) % s_recorder.capacity];
                if (e->sequence > cursor) batch[count++] = *e;
            }
            unlock(state);
            for (size_t i = 0; i < count; ++i) print_record(session, &batch[i]);
            if (count) cursor = batch[count - 1].sequence;
            fflush(stdout);
        }
        xSemaphoreGive(mutex);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

esp_err_t espos_trace_start_streaming(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    if (!output_mutex()) return ESP_ERR_NO_MEM;
    uint32_t state = control_lock();
    if (s_worker || s_worker_starting) { unlock(state); return ESP_OK; }
    s_worker_starting = true;
    unlock(state);
    TaskHandle_t worker = NULL;
    BaseType_t result = xTaskCreate(stream_worker, "espos_trace", 4096, NULL, tskIDLE_PRIORITY + 1, &worker);
    state = control_lock();
    if (result == pdPASS) s_worker = worker;
    s_worker_starting = false;
    unlock(state);
    return result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t encoder_init(esp_trace_encoder_t *encoder, const void *config)
{
    (void)encoder; (void)config;
    /* ESP-IDF serializes this callback across cores during early startup. */
    if (!s_initialized) {
        etr_init(&s_recorder, s_records, CONFIG_ESPOS_TRACE_BUFFER_EVENTS);
        /* A connected desktop may survive a board reset: a new boot must not
         * reuse its previous session/sequence domain. RNG use is initialization
         * only, outside the allocation-free capture callbacks. */
        s_recorder.session = esp_random();
        etr_start(&s_recorder);
        s_initialized = true;
    }
    return ESP_OK;
}

static esp_err_t encoder_start(esp_trace_encoder_t *encoder)
{
    (void)encoder;
    uint32_t state = control_lock();
    etr_start(&s_recorder);
    unlock(state);
    return ESP_OK;
}
static esp_err_t encoder_stop(esp_trace_encoder_t *encoder)
{
    (void)encoder; espos_trace_stop(); return ESP_OK;
}
static esp_err_t encoder_write(esp_trace_encoder_t *encoder, const void *data, size_t size, uint32_t timeout)
{
    (void)encoder; (void)data; (void)size; (void)timeout; return ESP_ERR_NOT_SUPPORTED;
}
static esp_err_t encoder_flush(esp_trace_encoder_t *encoder)
{
    (void)encoder; return ESP_OK; /* Never print from an SDK runtime callback. */
}
static void encoder_panic(esp_trace_encoder_t *encoder, const void *info)
{
    (void)encoder; (void)info; s_recorder.running = false;
}
static unsigned int encoder_lock(esp_trace_encoder_t *encoder, uint32_t timeout)
{
    (void)encoder; (void)timeout; return control_lock();
}
static void encoder_unlock(esp_trace_encoder_t *encoder, unsigned int state)
{
    (void)encoder; unlock(state);
}
static const esp_trace_encoder_vtable_t s_encoder = {
    .init = encoder_init, .write = encoder_write, .panic_handler = encoder_panic,
    .start = encoder_start, .stop = encoder_stop, .flush = encoder_flush,
    .take_lock = encoder_lock, .give_lock = encoder_unlock,
};
ESP_TRACE_REGISTER_ENCODER("espos", &s_encoder);

esp_trace_open_params_t esp_trace_get_user_params(void)
{
    return (esp_trace_open_params_t){ .encoder_name = "espos", .transport_name = "none" };
}

void __real_app_main(void);
// ESPOS_FAT_STORAGE_AUTOSTART v1
// Configured storage contributes this hook without making tracing depend on FAT.
// Its component is retained as a whole archive; a library-only FAT selection
// contributes no startup hook. The trace wrapper remains the strong entry point.
void espos_fat_storage_startup(void) __attribute__((weak));
void __wrap_app_main(void)
{
    if (espos_fat_storage_startup) espos_fat_storage_startup();
#if CONFIG_ESPOS_TRACE_STREAM
    (void)espos_trace_start_streaming();
#endif
    __real_app_main();
}

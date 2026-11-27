#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define ETR_IRAM IRAM_ATTR
#else
#define ETR_IRAM
#endif

#define ETR_TEXT_SIZE 24
#define ETR_OBJECT_CAPACITY 128
#define ETR_MAX_CORES 2

typedef struct {
    uint64_t timestamp_us;
    uint64_t sequence;
    int64_t value;
    uint32_t object_id;
    uint32_t related_id;
    uint16_t type;
    uint8_t core;
    uint8_t flags;
    char text[ETR_TEXT_SIZE];
    uint32_t reserved;
} etr_record_t;
_Static_assert(sizeof(etr_record_t) == 64, "Trace record must occupy 64 bytes");

typedef struct {
    uintptr_t handle;
    uint32_t id;
    int32_t value;
    uint8_t kind;
    bool active;
    char name[ETR_TEXT_SIZE];
} etr_object_t;

typedef struct {
    etr_record_t *records;
    size_t capacity, count, head;
    etr_object_t objects[ETR_OBJECT_CAPACITY];
    size_t object_count;
    uintptr_t current[ETR_MAX_CORES];
    uintptr_t excluded_actor;
    uint32_t next_id, session;
    uint64_t sequence, overwritten, object_drops;
    bool running;
} etr_recorder_t;

void etr_init(etr_recorder_t *r, etr_record_t *storage, size_t capacity);
void etr_start(etr_recorder_t *r);
void etr_task(etr_recorder_t *r, uint64_t now, uint8_t core, uint16_t type,
                       uintptr_t handle, const char *name, uint32_t priority, int64_t value);
void etr_queue(etr_recorder_t *r, uint64_t now, uint8_t core, uint16_t type,
                        uintptr_t handle, int64_t value, const char *name);
void etr_block(etr_recorder_t *r, uint64_t now, uint8_t core,
                        uintptr_t queue, int64_t value, const char *reason);
void etr_marker(etr_recorder_t *r, uint64_t now, uint8_t core,
                         const char *label, int64_t value);
void etr_definition(const etr_object_t *object, etr_record_t *record);

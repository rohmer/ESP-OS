#include "trace_recorder.h"
#include <string.h>

static void ETR_IRAM text_copy(char *dst, const char *src)
{
    size_t n = 0;
    if (src) {
        while (n < ETR_TEXT_SIZE - 1 && src[n]) { dst[n] = src[n]; ++n; }
        /* Do not leave a partial UTF-8 code point at the truncation boundary. */
        if (n == ETR_TEXT_SIZE - 1 && ((unsigned char)src[n] & 0xc0) == 0x80) {
            while (n && ((unsigned char)src[n] & 0xc0) == 0x80) --n;
        }
    }
    dst[n] = 0;
}

void etr_init(etr_recorder_t *r, etr_record_t *storage, size_t capacity)
{
    memset(r, 0, sizeof(*r));
    r->records = storage;
    r->capacity = capacity;
    r->next_id = 1;
}

void etr_start(etr_recorder_t *r)
{
    if (r->running) return;
    /* Old dictionary entries may be discarded only when no old events remain. */
    size_t n = 0;
    for (size_t i = 0; i < r->object_count; ++i) {
        if (r->objects[i].active) r->objects[n++] = r->objects[i];
    }
    r->object_count = n;
    r->count = r->head = 0;
    r->sequence = 0;
    r->overwritten = r->object_drops = 0;
    if (++r->session == 0) ++r->session;
    r->running = true;
}

static etr_object_t *ETR_IRAM find_object(etr_recorder_t *r, uintptr_t handle, uint8_t kind)
{
    if (!handle) return NULL;
    for (size_t i = r->object_count; i; --i) {
        etr_object_t *o = &r->objects[i - 1];
        if (o->active && o->handle == handle && o->kind == kind) return o;
    }
    return NULL;
}

static void ETR_IRAM emit(etr_recorder_t *r, uint64_t now, uint8_t core,
                          uint16_t type, uint32_t object, uint32_t related,
                          int64_t value, const char *text)
{
    if (!r->running) return;
    etr_record_t *e = &r->records[r->head];
    memset(e, 0, sizeof(*e));
    e->timestamp_us = now;
    e->sequence = ++r->sequence;
    e->type = type;
    e->core = core;
    e->object_id = object;
    e->related_id = related;
    e->value = value;
    text_copy(e->text, text);
    r->head = (r->head + 1) % r->capacity;
    if (r->count < r->capacity) ++r->count;
    else ++r->overwritten;
}

static etr_object_t *ETR_IRAM object(etr_recorder_t *r, uint64_t now, uint8_t core,
                                    uintptr_t handle, uint8_t kind, const char *name,
                                    int32_t value, bool fresh)
{
    etr_object_t *o = find_object(r, handle, kind);
    if (o && fresh) { o->active = false; o = NULL; }
    if (!o) {
        if (!handle || r->object_count == ETR_OBJECT_CAPACITY || !r->next_id) {
            if (r->running) { ++r->object_drops; ++r->sequence; }
            return NULL;
        }
        o = &r->objects[r->object_count++];
        memset(o, 0, sizeof(*o));
        o->handle = handle;
        o->id = r->next_id++;
        o->kind = kind;
        o->active = true;
        o->value = value;
        text_copy(o->name, name);
        emit(r, now, core, kind, o->id, 0, value, o->name);
    } else if (name) {
        text_copy(o->name, name);
    }
    return o;
}

void ETR_IRAM etr_task(etr_recorder_t *r, uint64_t now, uint8_t core, uint16_t type,
                       uintptr_t handle, const char *name, uint32_t priority, int64_t value)
{
    if (core >= ETR_MAX_CORES) return;
    if (type == 3) r->current[core] = handle;
    etr_object_t *o = NULL;
    /* A self-deleting FreeRTOS task still emits its final SWITCHED_OUT after
     * DELETE. That final event belongs to the retired identity, and must not
     * manufacture a new task merely because active is already false. */
    if (type == 4 || type == 2) {
        for (size_t i = r->object_count; i; --i) {
            etr_object_t *candidate = &r->objects[i - 1];
            if (candidate->kind == 1 && candidate->handle == handle) { o = candidate; break; }
        }
    }
    if (!o) o = object(r, now, core, handle, 1, name, (int32_t)priority, type == 1);
    if (!o) return;
    if (type != 1) emit(r, now, core, type, o->id, 0, value, NULL);
    if (type == 12) o->value = (int32_t)value;
    if (type == 2) {
        o->active = false;
        for (size_t c = 0; c < ETR_MAX_CORES; ++c)
            if (r->current[c] == handle) r->current[c] = 0;
    }
}

static uint32_t ETR_IRAM actor(etr_recorder_t *r, uint8_t core)
{
    etr_object_t *o = find_object(r, r->current[core], 1);
    return o ? o->id : 0;
}

void ETR_IRAM etr_queue(etr_recorder_t *r, uint64_t now, uint8_t core, uint16_t type,
                        uintptr_t handle, int64_t value, const char *name)
{
    if (core >= ETR_MAX_CORES) return;
    if (r->excluded_actor && r->current[core] == r->excluded_actor) return;
    /* Registry naming (value=-1) updates an existing definition. */
    bool fresh = type == 10 && value >= 0;
    etr_object_t *q = object(r, now, core, handle, 10, name,
                             value >= 0 ? (int32_t)value : 0, fresh);
    if (!q) return;
    if (type == 10) {
        if (!fresh) emit(r, now, core, 10, q->id, 0, q->value, q->name);
    } else if (type == 11) {
        emit(r, now, core, 11, q->id, 0, 0, NULL);
        q->active = false;
    } else emit(r, now, core, type, actor(r, core), q->id, value, NULL);
}

void ETR_IRAM etr_block(etr_recorder_t *r, uint64_t now, uint8_t core,
                        uintptr_t queue, int64_t value, const char *reason)
{
    if (core >= ETR_MAX_CORES) return;
    if (r->excluded_actor && r->current[core] == r->excluded_actor) return;
    etr_object_t *q = queue ? object(r, now, core, queue, 10, NULL, 0, false) : NULL;
    emit(r, now, core, 6, actor(r, core), q ? q->id : 0, value, reason);
}

void ETR_IRAM etr_marker(etr_recorder_t *r, uint64_t now, uint8_t core,
                         const char *label, int64_t value)
{
    if (core < ETR_MAX_CORES) emit(r, now, core, 9, actor(r, core), 0, value, label);
}

void etr_definition(const etr_object_t *o, etr_record_t *e)
{
    memset(e, 0, sizeof(*e));
    e->type = o->kind;
    e->object_id = o->id;
    e->value = o->value;
    text_copy(e->text, o->name);
}

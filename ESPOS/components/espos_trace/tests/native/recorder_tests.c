#include "trace_recorder.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

static etr_recorder_t r;
static etr_record_t records[4];
static const etr_record_t *last(void)
{
    return &records[(r.head + r.capacity - 1) % r.capacity];
}

int main(void)
{
    etr_init(&r, records, 4);
    etr_start(&r);
    assert(r.session == 1 && sizeof(etr_record_t) == 64);
    etr_task(&r, 1, 0, 1, 0x100, "worker", 3, 3);
    uint32_t first_id = last()->object_id;
    etr_task(&r, 2, 0, 3, 0x100, "worker", 3, 0);
    etr_queue(&r, 3, 0, 10, 0x200, 8, NULL);
    uint32_t queue_id = last()->object_id;
    etr_queue(&r, 4, 0, 7, 0x200, 1, NULL);
    assert(last()->object_id == first_id && last()->related_id == queue_id);
    etr_marker(&r, 5, 0, "hello", -1234567890123LL);
    assert(r.overwritten == 1 && r.count == 4 && last()->value == -1234567890123LL);
    assert(r.objects[0].id == first_id && !strcmp(r.objects[0].name, "worker"));
    etr_record_t definition;
    etr_definition(&r.objects[0], &definition);
    assert(definition.sequence == 0 && definition.timestamp_us == 0 && definition.type == 1);
    etr_task(&r, 6, 0, 2, 0x100, "worker", 3, 0);
    size_t deleted_object_count = r.object_count;
    etr_task(&r, 6, 0, 4, 0x100, "worker", 3, 0);
    assert(last()->object_id == first_id && r.object_count == deleted_object_count);
    etr_task(&r, 7, 0, 1, 0x100, "new worker", 2, 2);
    assert(last()->object_id != first_id && r.objects[0].id == first_id);
    etr_task(&r, 8, 0, 3, 0x100, "new worker", 2, 0);
    r.excluded_actor = 0x100;
    uint64_t sequence = r.sequence;
    etr_queue(&r, 9, 0, 7, 0x200, 1, NULL);
    etr_block(&r, 9, 0, 0, 5, "delay");
    assert(r.sequence == sequence);
    etr_task(&r, 10, 0, 4, 0x100, "new worker", 2, 0);
    assert(r.sequence == sequence + 1); /* Recorder overhead stays visible. */
    r.excluded_actor = 0;
    etr_marker(&r, 11, 0, "abcdefghijklmnopqrstuv\xc3\xa9", 0);
    assert(!strcmp(last()->text, "abcdefghijklmnopqrstuv"));
    etr_start(&r);
    assert(r.session == 1); /* Idempotent: do not erase startup events. */
    r.running = false;
    size_t old_count = r.count;
    etr_task(&r, 12, 1, 1, 0x300, "while stopped", 1, 1);
    assert(r.count == old_count);
    etr_start(&r);
    assert(r.session == 2 && r.count == 0 && r.overwritten == 0);
    assert(r.object_count == 3); /* inactive old identity discarded; live retained */
    for (uintptr_t i = 1; i < ETR_OBJECT_CAPACITY + 5; ++i)
        etr_task(&r, 13 + i, 0, 1, 0x1000 + i, "many", 1, 1);
    assert(r.object_drops > 0 && r.object_count == ETR_OBJECT_CAPACITY);
    sequence = r.sequence;
    etr_task(&r, 999, 0, 3, 0x100, "new worker", 2, 0);
    assert(last()->sequence == sequence + 1);
    puts("trace recorder: fixed records, ring overwrite, IDs, dictionary, UTF-8, exclusions, session and drops passed");
    return 0;
}

#include <grasp/freertos/Task.h>
#include <esp_heap_caps.h>
#include <cassert>

void body(void*) {}

int main() {
    using namespace grasp;
    using namespace grasp::FreeRTOS;
    fake_heap_caps_reset(); fake_task_reset();
    auto preferred = Task::create(body, nullptr, {.stackBytes=4096, .stackPlacement=Placement::PreferExternal});
    assert(preferred);
    assert(preferred.stackRegion() == Region::Internal);
    assert(fake_heap_caps_external_attempts == 0);
    preferred.reset();

    fake_heap_caps_reset(); fake_task_reset();
    auto required = Task::create(body, nullptr, {.stackBytes=4096, .stackPlacement=Placement::RequireExternal});
    assert(!required && fake_task_create_calls == 0);
    assert(fake_heap_caps_external_attempts == 0);

    fake_heap_caps_reset(); fake_task_reset();
    auto bad_core = Task::create(body, nullptr, {.stackBytes=4096, .affinity=2});
    assert(!bad_core && fake_task_create_calls == 0);
    auto bad_priority = Task::create(body, nullptr, {.stackBytes=4096, .priority=configMAX_PRIORITIES});
    assert(!bad_priority && fake_task_create_calls == 0);
    assert(fake_heap_caps_internal_attempts == 0);
}

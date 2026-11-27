#include "FakeRtos.h"
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <unordered_set>

namespace {
using Clock=std::chrono::steady_clock;
const auto start=Clock::now();
struct TaskDeleted {};
std::mutex registryMutex;
std::unordered_set<TaskHandle_t> registry;
thread_local TaskHandle_t current=nullptr;
}
struct FakeTask {
    std::mutex mutex;
    std::condition_variable cv;
    std::thread worker;
    std::uint32_t notifications=0;
    bool deleted=false;
    bool suspended=false;
    bool finished=false;
    BaseType_t core=0;
};
struct FakeSemaphore { std::recursive_timed_mutex mutex; };

std::uint32_t fake::millis() {
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count());
}
extern "C" int64_t esp_timer_get_time() {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
}
extern "C" TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t entry,const char*,configSTACK_DEPTH_TYPE,
    void* argument,UBaseType_t,StackType_t*,StaticTask_t* control,BaseType_t core) {
    if (!entry || !control || fake::failTaskCreate)return nullptr;
    auto* task=new FakeTask;task->core=core>=0&&core<configNUMBER_OF_CORES?core:0;
    {std::lock_guard<std::mutex> lock(registryMutex);registry.insert(task);}
    try {
        task->worker=std::thread([=] {
            current=task;
            try { entry(argument); }
            catch (const TaskDeleted&) {}
            catch (...) {std::fputs("ASPECT_FAKE_UNHANDLED_TASK_EXCEPTION\n",stderr);std::abort();}
            {std::lock_guard<std::mutex> lock(task->mutex);task->finished=true;}
            current=nullptr;task->cv.notify_all();
        });
    } catch (...) {
        {std::lock_guard<std::mutex> lock(registryMutex);registry.erase(task);}
        delete task;return nullptr;
    }
    control->opaque=task;++fake::liveTasks;++fake::taskCreates;return task;
}
extern "C" TaskHandle_t xTaskCreateStatic(TaskFunction_t entry,const char* name,configSTACK_DEPTH_TYPE depth,
    void* argument,UBaseType_t priority,StackType_t* stack,StaticTask_t* control) {
    return xTaskCreateStaticPinnedToCore(entry,name,depth,argument,priority,stack,control,tskNO_AFFINITY);
}
extern "C" void xTaskNotifyGive(TaskHandle_t task) {
    if (!task)return;
    std::lock_guard<std::mutex> registryLock(registryMutex);
    if (!registry.count(task)) {++fake::staleNotifications;return;}
    {std::lock_guard<std::mutex> lock(task->mutex);++task->notifications;}
    task->cv.notify_all();
}
extern "C" std::uint32_t ulTaskNotifyTake(BaseType_t clear,TickType_t timeout) {
    if (!current)return 0;
    auto* task=current;std::unique_lock<std::mutex> lock(task->mutex);
    const auto ready=[&]{return task->notifications>0 || task->deleted;};
    if (timeout==portMAX_DELAY)task->cv.wait(lock,ready);
    else if (!task->cv.wait_for(lock,std::chrono::milliseconds(timeout),ready))return 0;
    if (task->deleted)throw TaskDeleted{};
    const auto result=task->notifications;
    if (clear)task->notifications=0;else if (task->notifications)--task->notifications;
    return result;
}
extern "C" void vTaskDelay(TickType_t ticks) {
    if (!current) {std::this_thread::sleep_for(std::chrono::milliseconds(ticks==portMAX_DELAY?1:ticks));return;}
    auto* task=current;std::unique_lock<std::mutex> lock(task->mutex);
    task->cv.wait_for(lock,std::chrono::milliseconds(ticks==portMAX_DELAY?1:ticks),[&]{return task->deleted;});
    if (task->deleted)throw TaskDeleted{};
}
extern "C" void vTaskSuspend(TaskHandle_t handle) {
    auto* task=handle?handle:current;if (!task)return;
    std::unique_lock<std::mutex> lock(task->mutex);
    if (task==current) {
        task->suspended=true;task->cv.notify_all();
        task->cv.wait(lock,[&]{return task->deleted;});throw TaskDeleted{};
    }
    task->cv.wait(lock,[&]{return task->suspended || task->finished;});
}
extern "C" void vTaskDelete(TaskHandle_t handle) {
    auto* task=handle?handle:current;if (!task)return;
    if (task==current) {std::fputs("ASPECT_FAKE_UNSAFE_SELF_DELETE\n",stderr);std::abort();}
    {std::lock_guard<std::mutex> lock(task->mutex);task->deleted=true;}
    task->cv.notify_all();if (task->worker.joinable())task->worker.join();
    {std::lock_guard<std::mutex> lock(registryMutex);registry.erase(task);}
    ++fake::taskJoins;--fake::liveTasks;delete task;
}
extern "C" TaskHandle_t xTaskGetCurrentTaskHandle() {return current;}
extern "C" TaskHandle_t xTaskGetCurrentTaskHandleForCore(BaseType_t core) {
    std::lock_guard<std::mutex> registryLock(registryMutex);
    for (auto* task:registry) {
        std::lock_guard<std::mutex> lock(task->mutex);
        if (task->core==core && !task->suspended && !task->finished)return task;
    }
    return nullptr;
}
extern "C" UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) {return 123;}
extern "C" void fakeTaskYield() {std::this_thread::yield();}
extern "C" SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t* control) {
    if (!control || fake::failSemaphoreCreate)return nullptr;
    auto* result=new FakeSemaphore;control->opaque=result;++fake::liveSemaphores;return result;
}
extern "C" SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* control) {return xSemaphoreCreateRecursiveMutexStatic(control);}
extern "C" BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t semaphore,TickType_t timeout) {
    if (!semaphore)return pdFALSE;
    if (timeout==portMAX_DELAY) {semaphore->mutex.lock();return pdTRUE;}
    return semaphore->mutex.try_lock_for(std::chrono::milliseconds(timeout))?pdTRUE:pdFALSE;
}
extern "C" BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t semaphore) {
    if (!semaphore) return pdFALSE;
    semaphore->mutex.unlock();
    return pdTRUE;
}
extern "C" BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore,TickType_t timeout) {return xSemaphoreTakeRecursive(semaphore,timeout);}
extern "C" BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore) {return xSemaphoreGiveRecursive(semaphore);}
extern "C" void vSemaphoreDelete(SemaphoreHandle_t semaphore) {if (semaphore){delete semaphore;--fake::liveSemaphores;}}

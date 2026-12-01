#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
namespace espos {
enum class TaskState { Running, StopRequested, Completed };
struct TaskInfo {std::uint64_t id{};char name[16]{};TaskState state{TaskState::Running};std::uint32_t stack_bytes{};unsigned priority{};int core=-1;std::uint64_t period{},executions{};};
class TaskScheduler {
public:
    std::array<TaskInfo,64> tasks{};std::size_t count{};
    static TaskScheduler& instance(){static TaskScheduler value;return value;}
    std::size_t snapshot(TaskInfo* output,std::size_t capacity)const{std::copy_n(tasks.begin(),std::min(count,capacity),output);return count;}
};
}

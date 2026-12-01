#pragma once
#include <espos/CronSchedule.h>
#include "esp_err.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
namespace espos::cron {
enum class JobState { Scheduled, Queued, Running, Paused, Stopped };
struct JobInfo {
    std::uint64_t id{};char name[32]{};Schedule schedule{};JobState state{JobState::Scheduled};
    bool callback_running{},awaiting_clock{};std::uint64_t runs{},skipped_runs{},next_due_us{};
    std::int64_t next_due_utc{};int last_error{};
};
struct ServiceInfo {bool started=true;int observed_core=0;unsigned observed_priority=20,workers=2;std::size_t capacity=64;};
class Scheduler {
public:
    std::array<JobInfo,64> jobs{};std::size_t count{};std::uint64_t lastId{};const char* lastAction{};unsigned commands{};
    static Scheduler& instance(){static Scheduler value;return value;}
    ServiceInfo service_info()const{return {};}
    std::size_t snapshot(JobInfo* output,std::size_t capacity)const{std::copy_n(jobs.begin(),std::min(count,capacity),output);return count;}
    int command(std::uint64_t id,const char* action){lastId=id;lastAction=action;++commands;for(std::size_t i=0;i<count;++i)if(jobs[i].id==id){if(jobs[i].state==JobState::Stopped&&action[0]!='s')return ESP_ERR_INVALID_STATE;return ESP_OK;}return ESP_ERR_NOT_FOUND;}
    int pause(std::uint64_t id){return command(id,"pause");}int resume(std::uint64_t id){return command(id,"resume");}int stop(std::uint64_t id){return command(id,"stop");}
};
}

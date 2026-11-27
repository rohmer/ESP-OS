#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace espos::trace {

enum class EventType : std::uint8_t {
    TaskCreate = 1, TaskDelete, SwitchIn, SwitchOut, Ready, Blocked,
    QueueSend, QueueReceive, Marker, QueueCreate, QueueDelete, Priority
};

struct CaptureHeader {
    std::uint64_t session = 0;
    std::uint32_t timestamp_hz = 1000000;
    std::uint32_t cores = 1;
    std::uint64_t capacity = 0;
};

struct Event {
    std::uint64_t session = 0, sequence = 0, timestamp_us = 0;
    std::uint32_t core = 0;
    EventType type = EventType::Marker;
    std::uint64_t object_id = 0, related_id = 0;
    std::int64_t value = 0;
    std::string text;
    // Local incarnation key, distinguishing a deleted task from handle reuse.
    std::uint64_t task_key = 0;
};

struct Task {
    std::uint64_t key = 0, object_id = 0, generation = 0;
    std::string name;
    std::int64_t priority = 0;
    std::uint64_t created_us = 0, deleted_us = 0;
    bool has_creation = false, has_deletion = false, idle = false, metadata_only = true;
};

struct Queue {
    std::uint64_t object_id = 0;
    std::string name;
    std::int64_t value = 0;
};

struct LossMarker {
    std::uint64_t timestamp_us = 0, missing_events = 0;
    std::string reason;
    std::uint64_t begin_us = 0, end_us = 0, resume_sequence = 0;
};

struct RunSpan {
    std::uint64_t begin_us = 0, end_us = 0, task_key = 0, object_id = 0;
    std::uint32_t core = 0;
    bool known = false, idle = false;
};

struct CoreStats {
    std::uint32_t core = 0;
    std::uint64_t busy_us = 0, idle_us = 0, unknown_us = 0;
    // Explicitly excludes unknown intervals; inspect known_percent as well.
    double busy_percent_of_known = 0, known_percent = 0;
};

struct TaskStats {
    std::uint64_t task_key = 0, object_id = 0, runtime_us = 0, segments = 0;
    std::string name;
};

struct Analysis {
    std::uint64_t begin_us = 0, end_us = 0;
    std::vector<RunSpan> spans;
    std::vector<CoreStats> cores;
    std::vector<TaskStats> tasks;
    std::vector<LossMarker> losses;
};

struct Diagnostics {
    std::uint64_t ordinary_lines = 0, malformed_lines = 0, unsupported_versions = 0;
    std::uint64_t oversized_lines = 0, ignored_session_records = 0, duplicate_events = 0;
    std::uint64_t sequence_gaps = 0, missing_events = 0;
    std::uint64_t device_overwritten = 0, device_object_drops = 0, host_evicted = 0;
    std::uint64_t session_restarts = 0;
    std::uint64_t host_metadata_drops = 0;
    std::string last_error;
};

class TraceModel {
public:
    explicit TraceModel(std::size_t max_events = 250000);
    // Accepts arbitrary serial/file chunks; ordinary ESP console output is ignored.
    void feed(std::string_view bytes);
    // Completes a file/connection: accepts a final unterminated complete record.
    void finish();
    void clear();
    bool load(const std::filesystem::path& path, std::string& error);
    bool save(const std::filesystem::path& path, std::string& error) const;

    bool has_header() const noexcept { return has_header_; }
    const CaptureHeader& header() const noexcept { return header_; }
    const std::deque<Event>& events() const noexcept { return events_; }
    const std::vector<Task>& tasks() const noexcept { return tasks_; }
    const std::unordered_map<std::uint64_t, Queue>& queues() const noexcept { return queues_; }
    const Diagnostics& diagnostics() const noexcept { return diagnostics_; }
    const Task* find_task(std::uint64_t key) const noexcept;
    std::uint64_t first_timestamp() const noexcept;
    std::uint64_t last_timestamp() const noexcept;
    Analysis analyze(std::uint64_t begin_us, std::uint64_t end_us) const;
    Analysis analyze() const { return analyze(first_timestamp(), last_timestamp()); }
    std::size_t max_events() const noexcept { return max_events_; }

private:
    void line(std::string_view value);
    void error(std::string message, bool unsupported = false);
    void begin_session(const CaptureHeader& header);
    void accept(Event event);
    std::uint64_t task_for(std::uint64_t object, bool create, bool metadata,
                           std::uint64_t timestamp, std::string_view name, std::int64_t priority,
                           bool retired = false);
    void prune_metadata();
    void queue_definition(const Event& event);

    std::size_t max_events_;
    bool has_header_ = false, discarding_line_ = false;
    CaptureHeader header_;
    Diagnostics diagnostics_;
    std::string pending_;
    std::deque<Event> events_;
    // Monotone queues keep the retained time range O(1), including SMP timestamps.
    std::deque<std::pair<std::uint64_t, std::uint64_t>> minimum_times_, maximum_times_;
    std::vector<Task> tasks_;
    std::vector<LossMarker> losses_;
    std::unordered_map<std::uint64_t, std::size_t> active_tasks_, task_indexes_;
    std::unordered_map<std::uint64_t, std::uint64_t> generations_;
    std::unordered_map<std::uint64_t, Queue> queues_;
    std::uint64_t last_sequence_ = 0, next_task_key_ = 1;
};

const char* event_name(EventType type) noexcept;
// Safe single-line UTF-8 for UI labels, including truncated device UTF-8 text.
std::string display_text(std::string_view value);
std::string demo_trace();

} // namespace espos::trace

#include "TraceModel.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <unordered_set>

namespace espos::trace {
namespace {
constexpr std::size_t max_line_bytes = 512;
constexpr std::size_t max_tasks = 4096;
constexpr std::string_view host_eviction_comment = "# ESPOS_TRACE_HOST_EVICTED=";

template<class T> bool number(std::string_view text, T& value)
{
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

std::vector<std::string_view> fields(std::string_view text)
{
    std::vector<std::string_view> result;
    std::size_t start = 0;
    for (;;) {
        const auto end = text.find(',', start);
        if (result.size() == 13) return {};
        result.push_back(text.substr(start, end == text.npos ? text.npos : end - start));
        if (end == text.npos) return result;
        start = end + 1;
    }
}

int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool unhex(std::string_view text, std::string& output)
{
    if (text.size() > 62 || text.size() % 2) return false;
    output.clear();
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const auto high = nibble(text[i]), low = nibble(text[i + 1]);
        if (high < 0 || low < 0) return false;
        output.push_back(static_cast<char>((high << 4) | low));
    }
    return true;
}

std::string hex(std::string_view text)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string output;
    output.reserve(text.size() * 2);
    for (unsigned char c : text) { output += digits[c >> 4]; output += digits[c & 15]; }
    return output;
}

std::string without_ansi(std::string_view text)
{
    std::string output;
    output.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\x1b' && i + 1 < text.size() && text[i + 1] == '[') {
            i += 2;
            while (i < text.size() && !(text[i] >= '@' && text[i] <= '~')) ++i;
        } else output += text[i];
    }
    return output;
}

bool idle_name(std::string_view name, std::int64_t priority)
{
    if (priority != 0 || name.substr(0, 4) != "IDLE") return false;
    return std::all_of(name.begin() + 4, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool task_event(EventType type)
{
    return type == EventType::TaskCreate || type == EventType::TaskDelete ||
        type == EventType::SwitchIn || type == EventType::SwitchOut || type == EventType::Ready ||
        type == EventType::Blocked || type == EventType::Priority || type == EventType::QueueSend ||
        type == EventType::QueueReceive || type == EventType::Marker;
}

void write_event(std::ostream& output, const Event& event)
{
    output << "@ETR,1,E," << event.session << ',' << event.sequence << ',' << event.timestamp_us << ','
           << event.core << ',' << static_cast<unsigned>(event.type) << ',' << event.object_id << ','
           << event.related_id << ',' << event.value << ',' << hex(event.text) << '\n';
}
}

TraceModel::TraceModel(std::size_t max_events) : max_events_(std::max<std::size_t>(1, max_events)) {}

void TraceModel::clear()
{
    has_header_ = discarding_line_ = false;
    header_ = {}; diagnostics_ = {}; pending_.clear(); events_.clear(); tasks_.clear(); losses_.clear();
    minimum_times_.clear(); maximum_times_.clear();
    active_tasks_.clear(); task_indexes_.clear(); generations_.clear();
    queues_.clear();
    last_sequence_ = 0; next_task_key_ = 1;
}

void TraceModel::error(std::string message, bool unsupported)
{
    ++diagnostics_.malformed_lines;
    if (unsupported) ++diagnostics_.unsupported_versions;
    diagnostics_.last_error = std::move(message);
}

void TraceModel::feed(std::string_view bytes)
{
    for (char c : bytes) {
        if (c == '\n') {
            if (!discarding_line_) line(pending_);
            pending_.clear(); discarding_line_ = false;
        } else if (!discarding_line_) {
            if (pending_.size() == max_line_bytes) {
                ++diagnostics_.oversized_lines;
                if (pending_.find("@ETR") != std::string::npos) error("Trace record exceeds 512 bytes");
                else ++diagnostics_.ordinary_lines;
                pending_.clear(); discarding_line_ = true;
            } else pending_ += c;
        }
    }
}

void TraceModel::finish()
{
    if (!discarding_line_ && !pending_.empty()) line(pending_);
    pending_.clear(); discarding_line_ = false;
}

void TraceModel::begin_session(const CaptureHeader& header)
{
    const auto restarts = diagnostics_.session_restarts + (has_header_ ? 1 : 0);
    header_ = header; has_header_ = true;
    diagnostics_ = {}; diagnostics_.session_restarts = restarts;
    events_.clear(); tasks_.clear(); losses_.clear(); active_tasks_.clear(); task_indexes_.clear(); generations_.clear();
    minimum_times_.clear(); maximum_times_.clear();
    queues_.clear();
    last_sequence_ = 0; next_task_key_ = 1;
}

void TraceModel::line(std::string_view input)
{
    const auto clean = without_ansi(input);
    std::string_view text(clean);
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    if (text.substr(0, host_eviction_comment.size()) == host_eviction_comment) {
        std::uint64_t count{};
        if (has_header_ && number(text.substr(host_eviction_comment.size()), count))
            diagnostics_.host_evicted = std::max(diagnostics_.host_evicted, count);
        return;
    }
    const auto marker = text.find("@ETR");
    if (marker == text.npos) { if (!text.empty()) ++diagnostics_.ordinary_lines; return; }
    text.remove_prefix(marker);
    const auto f = fields(text);
    if (f.size() < 3 || f[0] != "@ETR") { error("Malformed trace prefix"); return; }
    std::uint32_t version{};
    if (!number(f[1], version)) { error("Malformed trace version"); return; }
    if (version != 1) { error("Unsupported trace format version", true); return; }
    if (f[2] == "H") {
        CaptureHeader header;
        if (f.size() != 7 || !number(f[3], header.session) || !number(f[4], header.timestamp_hz) ||
            !number(f[5], header.cores) || !number(f[6], header.capacity) ||
            header.timestamp_hz != 1000000 || header.cores == 0 || header.cores > 64 || header.capacity == 0) {
            error("Invalid capture header (expected microsecond time and 1-64 cores)"); return;
        }
        if (has_header_ && header.session == header_.session) {
            if (header.timestamp_hz != header_.timestamp_hz || header.cores != header_.cores || header.capacity != header_.capacity)
                error("Capture geometry changed within one session");
        } else begin_session(header);
        return;
    }
    std::uint64_t session{};
    if (f.size() < 4 || !number(f[3], session)) { error("Missing capture session"); return; }
    if (!has_header_ || session != header_.session) { ++diagnostics_.ignored_session_records; return; }
    if (f[2] == "S") {
        std::uint64_t overwritten{}, object_drops{};
        if (f.size() != 6 || !number(f[4], overwritten) || !number(f[5], object_drops)) {
            error("Invalid capture status"); return;
        }
        diagnostics_.device_overwritten = std::max(diagnostics_.device_overwritten, overwritten);
        diagnostics_.device_object_drops = std::max(diagnostics_.device_object_drops, object_drops);
        return;
    }
    if (f[2] != "E") { error("Unknown trace record kind"); return; }
    Event event;
    std::uint32_t type{};
    event.session = session;
    if (f.size() != 12 || !number(f[4], event.sequence) || !number(f[5], event.timestamp_us) ||
        !number(f[6], event.core) || !number(f[7], type) || !number(f[8], event.object_id) ||
        !number(f[9], event.related_id) || !number(f[10], event.value) || !unhex(f[11], event.text) ||
        event.core >= header_.cores || type < 1 || type > 12) {
        error("Invalid trace event fields"); return;
    }
    event.type = static_cast<EventType>(type);
    if (!event.sequence) {
        if (event.timestamp_us) { error("Out-of-band definitions must have timestamp zero"); return; }
        if (event.type == EventType::TaskCreate) {
            task_for(event.object_id, false, true, 0, event.text, event.value);
        } else if (event.type == EventType::QueueCreate) queue_definition(event);
        else error("Only task/queue definitions may have sequence zero");
        return;
    }
    accept(std::move(event));
}

void TraceModel::queue_definition(const Event& event)
{
    if (!event.object_id) return;
    const auto existing = queues_.find(event.object_id);
    if (existing == queues_.end() && queues_.size() >= max_tasks) { ++diagnostics_.host_metadata_drops; return; }
    auto& queue = queues_[event.object_id];
    queue.object_id = event.object_id; queue.value = event.value;
    if (!event.text.empty()) queue.name = event.text;
}

std::uint64_t TraceModel::task_for(std::uint64_t object, bool create, bool metadata,
                                 std::uint64_t timestamp, std::string_view name, std::int64_t priority, bool retired)
{
    if (!object) return 0;
    auto active = active_tasks_.find(object);
    if ((metadata || retired) && active == active_tasks_.end()) {
        // Exports include inactive dictionary entries for older ring records.
        // A repeated definition does not establish a new task incarnation.
        for (auto it = tasks_.rbegin(); it != tasks_.rend(); ++it) if (it->object_id == object) {
            if (metadata) {
                if (!name.empty()) it->name.assign(name);
                it->priority = priority; it->idle = idle_name(it->name, priority);
            }
            return it->key;
        }
    }
    if (active != active_tasks_.end()) {
        auto& task = tasks_[active->second];
        if (!create || task.metadata_only) {
            if (metadata || create) {
                if (!name.empty()) task.name.assign(name);
                task.priority = priority; task.idle = idle_name(task.name, priority);
            }
            if (create) { task.created_us = timestamp; task.has_creation = true; task.metadata_only = false; }
            return task.key;
        }
    }
    if (tasks_.size() >= max_tasks) { ++diagnostics_.host_metadata_drops; return 0; }
    Task task;
    task.key = next_task_key_++; task.object_id = object;
    task.generation = ++generations_[object];
    task.name = name.empty() ? "Task " + std::to_string(object) : std::string(name);
    task.priority = priority; task.idle = idle_name(task.name, priority);
    task.metadata_only = metadata;
    task.has_creation = create; task.created_us = create ? timestamp : 0;
    const auto index = tasks_.size();
    active_tasks_[object] = index; task_indexes_[task.key] = index;
    tasks_.push_back(std::move(task));
    return tasks_.back().key;
}

void TraceModel::accept(Event event)
{
    if (last_sequence_ && event.sequence <= last_sequence_) { ++diagnostics_.duplicate_events; return; }
    if (event.sequence != last_sequence_ + 1) {
        const auto missing = event.sequence - last_sequence_ - 1;
        ++diagnostics_.sequence_gaps; diagnostics_.missing_events += missing;
        const auto before = events_.empty() ? event.timestamp_us : events_.back().timestamp_us;
        losses_.push_back({event.timestamp_us, missing, last_sequence_ ? "Missing event sequence" : "Capture starts after sequence 1", std::min(before, event.timestamp_us),
                           std::max(before, event.timestamp_us), event.sequence});
    }
    last_sequence_ = event.sequence;
    if (event.type == EventType::QueueCreate) queue_definition(event);
    else if (event.type == EventType::QueueDelete) queues_.erase(event.object_id);
    if (task_event(event.type)) {
        const bool create = event.type == EventType::TaskCreate;
        event.task_key = task_for(event.object_id, create, false, event.timestamp_us,
                                  create ? std::string_view(event.text) : std::string_view{}, event.value,
                                  event.type == EventType::SwitchOut || event.type == EventType::TaskDelete);
        if (auto index = task_indexes_.find(event.task_key); index != task_indexes_.end()) {
            auto& task = tasks_[index->second];
            task.metadata_only = false;
            if (event.type == EventType::Priority) {
                task.priority = event.value; task.idle = idle_name(task.name, task.priority);
            }
            if (event.type == EventType::TaskDelete) {
                if (!task.has_deletion) task.deleted_us = event.timestamp_us;
                task.has_deletion = true; active_tasks_.erase(event.object_id);
            }
        }
    }
    while (!minimum_times_.empty() && minimum_times_.back().second >= event.timestamp_us) minimum_times_.pop_back();
    while (!maximum_times_.empty() && maximum_times_.back().second <= event.timestamp_us) maximum_times_.pop_back();
    minimum_times_.emplace_back(event.sequence, event.timestamp_us);
    maximum_times_.emplace_back(event.sequence, event.timestamp_us);
    events_.push_back(std::move(event));
    if (events_.size() > max_events_) {
        const auto removed = events_.front().sequence;
        events_.pop_front(); ++diagnostics_.host_evicted;
        if (!minimum_times_.empty() && minimum_times_.front().first == removed) minimum_times_.pop_front();
        if (!maximum_times_.empty() && maximum_times_.front().first == removed) maximum_times_.pop_front();
        if (diagnostics_.host_evicted % 512 == 0) {
            const auto oldest = first_timestamp();
            losses_.erase(std::remove_if(losses_.begin(), losses_.end(), [&](const LossMarker& loss) {
                return loss.end_us < oldest;
            }), losses_.end());
            // With no archived incarnations, every dictionary row is live;
            // scanning the entire retained history cannot reclaim anything.
            if (tasks_.size() > active_tasks_.size()) prune_metadata();
        }
    }
}

void TraceModel::prune_metadata()
{
    std::unordered_set<std::uint64_t> needed;
    for (const auto& event : events_) if (event.task_key) needed.insert(event.task_key);
    for (const auto& item : active_tasks_) needed.insert(tasks_[item.second].key);
    tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(), [&](const Task& task) {
        return !needed.count(task.key);
    }), tasks_.end());
    task_indexes_.clear(); active_tasks_.clear(); generations_.clear();
    for (std::size_t i = 0; i < tasks_.size(); ++i) {
        const auto& task = tasks_[i]; task_indexes_[task.key] = i;
        generations_[task.object_id] = std::max(generations_[task.object_id], task.generation);
        if (!task.has_deletion) active_tasks_[task.object_id] = i;
    }
}

const Task* TraceModel::find_task(std::uint64_t key) const noexcept
{
    const auto item = task_indexes_.find(key);
    return item == task_indexes_.end() ? nullptr : &tasks_[item->second];
}

std::uint64_t TraceModel::first_timestamp() const noexcept
{
    return minimum_times_.empty() ? 0 : minimum_times_.front().second;
}

std::uint64_t TraceModel::last_timestamp() const noexcept
{
    return maximum_times_.empty() ? 0 : maximum_times_.front().second;
}

Analysis TraceModel::analyze(std::uint64_t begin, std::uint64_t end) const
{
    Analysis result; result.begin_us = begin; result.end_us = std::max(begin, end);
    if (!has_header_ || end <= begin) return result;
    struct State { std::uint64_t cursor{}, key{}, object{}, unknown_until{}, barrier{}; bool known{}, idle{}; };
    std::vector<State> states(header_.cores);
    for (std::uint32_t core = 0; core < header_.cores; ++core) {
        states[core].cursor = begin; result.cores.push_back({core});
    }
    const auto first = first_timestamp(), last = last_timestamp();
    for (auto& state : states) state.cursor = std::min(begin, first);
    const auto advance = [&](std::uint32_t core, std::uint64_t until) {
        auto& state = states[core];
        if (until <= state.cursor) return;
        const auto start = std::max(begin, state.cursor), stop = std::min(end, until);
        if (stop > start) {
            RunSpan span{start, stop, state.key, state.object, core, state.known, state.idle};
            if (!span.known) { span.task_key = span.object_id = 0; span.idle = false; }
            result.spans.push_back(span);
        }
        state.cursor = until;
    };
    struct Action { std::uint64_t time, sequence; const Event* event; const LossMarker* loss; };
    std::vector<Action> actions;
    actions.reserve(events_.size() + losses_.size());
    for (const auto& event : events_) actions.push_back({event.timestamp_us, event.sequence, &event, nullptr});
    for (const auto& loss : losses_) actions.push_back({loss.begin_us, loss.resume_sequence, nullptr, &loss});
    std::stable_sort(actions.begin(), actions.end(), [](const Action& left, const Action& right) {
        if (left.time != right.time) return left.time < right.time;
        if (left.sequence != right.sequence) return left.sequence < right.sequence;
        return left.loss && !right.loss;
    });
    for (const auto& action : actions) {
        if (action.time > end) break;
        if (action.loss) {
            const auto& loss = *action.loss;
            for (std::uint32_t core = 0; core < header_.cores; ++core) {
                advance(core, loss.begin_us);
                auto& state = states[core]; state.known = false; state.key = state.object = 0;
                state.unknown_until = std::max(state.unknown_until, loss.end_us);
                state.barrier = std::max(state.barrier, loss.resume_sequence);
            }
            if (loss.end_us >= begin && loss.begin_us <= end) result.losses.push_back(loss);
            continue;
        }
        const auto& event = *action.event;
        auto& state = states[event.core];
        if (event.type == EventType::SwitchIn) {
            advance(event.core, event.timestamp_us);
            state.known = event.task_key != 0 && event.timestamp_us >= state.unknown_until && event.sequence >= state.barrier;
            state.key = event.task_key; state.object = event.object_id;
            const auto* task = find_task(event.task_key); state.idle = task && task->idle;
        } else if (event.type == EventType::SwitchOut) {
            if (state.known && event.task_key && event.task_key != state.key) state.known = false;
            advance(event.core, event.timestamp_us);
            state.known = false; state.key = state.object = 0;
        } else if (event.type == EventType::TaskDelete || event.type == EventType::Blocked) {
            // Another core may delete a running task; its execution becomes uncertain immediately.
            for (std::uint32_t core = 0; core < header_.cores; ++core) if (states[core].key == event.task_key) {
                advance(core, event.timestamp_us); states[core].known = false; states[core].key = states[core].object = 0;
            }
        } else if (event.type == EventType::TaskCreate && state.object == event.object_id && state.key != event.task_key) {
            advance(event.core, event.timestamp_us); state.known = false; state.key = state.object = 0;
        }
    }
    for (std::uint32_t core = 0; core < header_.cores; ++core) {
        advance(core, std::min(end, last));
        states[core].known = false;
        advance(core, end);
    }
    std::map<std::uint64_t, TaskStats> totals;
    for (const auto& span : result.spans) {
        const auto length = span.end_us - span.begin_us;
        auto& core = result.cores[span.core];
        if (!span.known) core.unknown_us += length;
        else {
            if (span.idle) core.idle_us += length; else core.busy_us += length;
            auto& stats = totals[span.task_key];
            stats.task_key = span.task_key; stats.object_id = span.object_id;
            const auto* task = find_task(span.task_key); stats.name = task ? task->name : "Unknown task";
            stats.runtime_us += length; ++stats.segments;
        }
    }
    for (auto& core : result.cores) {
        const auto known = core.busy_us + core.idle_us;
        core.busy_percent_of_known = known ? 100.0 * static_cast<double>(core.busy_us) / static_cast<double>(known) : 0;
        core.known_percent = 100.0 * static_cast<double>(known) / static_cast<double>(end - begin);
    }
    for (auto& item : totals) result.tasks.push_back(std::move(item.second));
    std::sort(result.tasks.begin(), result.tasks.end(), [](const TaskStats& a, const TaskStats& b) { return a.runtime_us > b.runtime_us; });
    std::sort(result.spans.begin(), result.spans.end(), [](const RunSpan& a, const RunSpan& b) {
        return a.core != b.core ? a.core < b.core : a.begin_us < b.begin_us;
    });
    return result;
}

bool TraceModel::load(const std::filesystem::path& path, std::string& error_text)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) { error_text = "Cannot open trace file"; return false; }
    TraceModel loaded(max_events_);
    char buffer[8192];
    while (input.read(buffer, sizeof(buffer)) || input.gcount()) loaded.feed(std::string_view(buffer, static_cast<std::size_t>(input.gcount())));
    loaded.finish();
    if (input.bad()) { error_text = "Cannot read trace file"; return false; }
    if (!loaded.has_header()) { error_text = "File contains no supported ESPOS trace header"; return false; }
    *this = std::move(loaded); error_text.clear(); return true;
}

bool TraceModel::save(const std::filesystem::path& path, std::string& error_text) const
{
    if (!has_header_) { error_text = "No trace capture to save"; return false; }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) { error_text = "Cannot create trace file"; return false; }
    output << "@ETR,1,H," << header_.session << ',' << header_.timestamp_hz << ',' << header_.cores << ',' << header_.capacity << '\n';
    if (diagnostics_.host_evicted) output << host_eviction_comment << diagnostics_.host_evicted << '\n';
    std::unordered_set<std::uint64_t> announced;
    for (const auto& event : events_) {
        const auto* task = find_task(event.task_key);
        if (task && !announced.count(task->key) && event.type != EventType::TaskCreate) {
            Event metadata; metadata.session = header_.session; metadata.type = EventType::TaskCreate;
            metadata.object_id = task->object_id; metadata.value = task->priority; metadata.text = task->name;
            write_event(output, metadata); announced.insert(task->key);
        }
        write_event(output, event);
        if (task && event.type == EventType::TaskCreate) {
            announced.insert(task->key);
            if (event.text != task->name || event.value != task->priority) {
                Event metadata; metadata.session = header_.session; metadata.type = EventType::TaskCreate;
                metadata.object_id = task->object_id; metadata.value = task->priority; metadata.text = task->name;
                write_event(output, metadata);
            }
        }
    }
    // Dictionary entries can arrive before their first event (late serial attachment).
    for (const auto& active : active_tasks_) {
        const auto& task = tasks_[active.second];
        if (!announced.count(task.key)) {
            Event metadata; metadata.session = header_.session; metadata.type = EventType::TaskCreate;
            metadata.object_id = task.object_id; metadata.value = task.priority; metadata.text = task.name;
            write_event(output, metadata);
        }
    }
    for (const auto& item : queues_) {
        Event metadata; metadata.session = header_.session; metadata.type = EventType::QueueCreate;
        metadata.object_id = item.first; metadata.value = item.second.value; metadata.text = item.second.name;
        write_event(output, metadata);
    }
    output << "@ETR,1,S," << header_.session << ',' << diagnostics_.device_overwritten << ',' << diagnostics_.device_object_drops << '\n';
    output.close();
    if (!output) { error_text = "Cannot finish writing trace file"; return false; }
    error_text.clear(); return true;
}

const char* event_name(EventType type) noexcept
{
    switch (type) {
        case EventType::TaskCreate: return "Task create"; case EventType::TaskDelete: return "Task delete";
        case EventType::SwitchIn: return "Switch in"; case EventType::SwitchOut: return "Switch out";
        case EventType::Ready: return "Ready"; case EventType::Blocked: return "Blocked";
        case EventType::QueueSend: return "Queue send"; case EventType::QueueReceive: return "Queue receive";
        case EventType::Marker: return "Marker"; case EventType::QueueCreate: return "Queue create";
        case EventType::QueueDelete: return "Queue delete"; case EventType::Priority: return "Priority";
    }
    return "Unknown";
}

std::string display_text(std::string_view value)
{
    std::string output;
    for (std::size_t i = 0; i < value.size();) {
        const auto c = static_cast<unsigned char>(value[i]);
        if (c < 0x20 || c == 0x7f) { output += ' '; ++i; continue; }
        if (c < 0x80) { output += static_cast<char>(c); ++i; continue; }
        const std::size_t width = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        bool valid = width && i + width <= value.size();
        if (valid) {
            for (std::size_t n = 1; n < width; ++n) valid = valid && (static_cast<unsigned char>(value[i+n]) & 0xc0) == 0x80;
            const auto next = static_cast<unsigned char>(value[i+1]);
            if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) || (c == 0xf0 && next < 0x90) || (c == 0xf4 && next > 0x8f)) valid = false;
        }
        if (valid) { output.append(value.substr(i, width)); i += width; }
        else { output += "\xef\xbf\xbd"; ++i; }
    }
    return output;
}

std::string demo_trace()
{
    std::ostringstream output;
    output << "@ETR,1,H,1,1000000,2,4096\n";
    const auto metadata = [&](std::uint64_t id, const char* name, std::int64_t priority) {
        Event event; event.session = 1; event.type = EventType::TaskCreate; event.object_id = id; event.text = name; event.value = priority;
        write_event(output, event);
    };
    metadata(1, "IDLE0", 0); metadata(2, "IDLE1", 0); metadata(3, "lvgl_ui", 3); metadata(4, "network", 5);
    std::vector<Event> events;
    const auto add = [&](std::uint64_t time, std::uint32_t core, EventType type, std::uint64_t id, const char* text = "") {
        Event event; event.session = 1; event.timestamp_us = time; event.core = core; event.type = type; event.object_id = id; event.text = text;
        events.push_back(std::move(event));
    };
    add(0, 0, EventType::SwitchIn, 1); add(0, 1, EventType::SwitchIn, 2);
    for (std::uint64_t frame = 0; frame < 12; ++frame) {
        const auto base = frame * 10000;
        add(base + 500, 0, EventType::SwitchIn, 3);
        add(base + 1000, 1, EventType::SwitchIn, 4);
        add(base + 3000, 0, EventType::SwitchIn, 1);
        add(base + 4500, 1, EventType::SwitchIn, 2);
        add(base + 5000, 0, EventType::Marker, 0, "frame complete");
    }
    add(120000, 0, EventType::Marker, 0, "capture end");
    std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.timestamp_us < b.timestamp_us; });
    std::uint64_t sequence = 0;
    for (auto& event : events) { event.sequence = ++sequence; write_event(output, event); }
    output << "@ETR,1,S,1,0,0\n";
    return output.str();
}

} // namespace espos::trace

#include "TraceModel.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>

using namespace espos::trace;

namespace {
std::size_t assertions = 0;
void check(bool value, const char* expression, int line)
{
    ++assertions;
    if (!value) throw std::runtime_error(std::string("line ") + std::to_string(line) + ": " + expression);
}
#define CHECK(expression) check(!!(expression), #expression, __LINE__)

std::string hex(std::string_view text)
{
    constexpr char alphabet[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : text) { out += alphabet[c >> 4]; out += alphabet[c & 15]; }
    return out;
}

std::string event(std::uint64_t sequence, std::uint64_t time, std::uint32_t core,
                  EventType type, std::uint64_t object = 0, std::int64_t value = 0,
                  std::string_view text = "", std::uint64_t session = 7)
{
    return "@ETR,1,E," + std::to_string(session) + ',' + std::to_string(sequence) + ',' +
        std::to_string(time) + ',' + std::to_string(core) + ',' + std::to_string(static_cast<int>(type)) + ',' +
        std::to_string(object) + ",0," + std::to_string(value) + ',' + hex(text) + '\n';
}

std::string header(std::uint32_t cores = 1, std::uint64_t session = 7)
{
    return "@ETR,1,H," + std::to_string(session) + ",1000000," + std::to_string(cores) + ",4096\n";
}

void coverage(const Analysis& analysis)
{
    for (const auto& core : analysis.cores) {
        CHECK(core.busy_us + core.idle_us + core.unknown_us == analysis.end_us - analysis.begin_us);
        std::uint64_t cursor = analysis.begin_us;
        for (const auto& span : analysis.spans) if (span.core == core.core) {
            CHECK(span.begin_us == cursor);
            CHECK(span.end_us > span.begin_us);
            if (span.known) CHECK(span.task_key != 0);
            else CHECK(span.task_key == 0);
            cursor = span.end_us;
        }
        CHECK(cursor == analysis.end_us);
    }
}

void parse_chunks()
{
    TraceModel model;
    const auto input = std::string("I (0) trace: \x1b[32m") + header(2) + "\x1b[0mI (10) boot: starting\n" +
        event(0, 0, 0, EventType::TaskCreate, 5, 2, "worker") +
        event(1, 123456789012345ULL, 1, EventType::SwitchIn, 5) +
        "@ETR,1,E,7,2,123456789012355,1,9,0,0,-9223372036854775808,\r\n" +
        "@ETR,1,S,7,4,2";
    for (char c : input) model.feed(std::string_view(&c, 1));
    model.finish();
    CHECK(model.has_header()); CHECK(model.header().cores == 2);
    CHECK(model.events().size() == 2); CHECK(model.tasks().size() == 1);
    CHECK(model.events().back().value == (std::numeric_limits<std::int64_t>::min)());
    CHECK(model.first_timestamp() == 123456789012345ULL);
    CHECK(model.last_timestamp() == 123456789012355ULL);
    CHECK(model.diagnostics().ordinary_lines == 1); CHECK(model.diagnostics().malformed_lines == 0);
    CHECK(model.diagnostics().device_overwritten == 4); CHECK(model.diagnostics().device_object_drops == 2);
    CHECK(model.tasks().front().name == "worker"); CHECK(!model.tasks().front().has_creation);
}

void malformed_records()
{
    TraceModel model;
    model.feed(header());
    const std::string bad[] = {
        "@ETR,2,H,8,1000000,1,4096\n", "@ETR,x,E,7\n", "@ETR,1,Z,7\n",
        "@ETR,1,H,7,1000,1,4096\n", "@ETR,1,H,7,1000000,0,4096\n",
        "@ETR,1,H,7,1000000,65,4096\n", "@ETR,1,H,7,1000000,1,0\n",
        "@ETR,1,E,7,1,1,0,3,1,0,0,0\n", "@ETR,1,E,7,1,1,0,3,1,0,0,zz\n",
        "@ETR,1,E,7,1,1,1,3,1,0,0,\n", "@ETR,1,E,7,1,1,0,13,1,0,0,\n",
        "@ETR,1,E,7,18446744073709551616,1,0,3,1,0,0,\n",
        "@ETR,1,E,7,1,1,0,3,1,0,9223372036854775808,\n",
        "@ETR,1,E,7,1,1,0,3,1,0,0,,extra\n", "@ETR,1,E,7,0,0,0,9,0,0,0,\n",
        "@ETR,1,S,7,-1,0\n", "@ETR,1,H,7,1000000,2,4096\n",
        "@ETR,1,E,7,0,1,0,1,1,0,0,\n"
    };
    for (const auto& text : bad) model.feed(text);
    CHECK(model.diagnostics().malformed_lines == std::size(bad));
    CHECK(model.diagnostics().unsupported_versions == 1); CHECK(model.events().empty());
    model.feed("@ETR,1,E,7,1,1,0,9,0,0,0," + std::string(64, 'a') + '\n');
    CHECK(model.diagnostics().malformed_lines == std::size(bad) + 1);
    model.feed("@ETR" + std::string(1024 * 1024, 'x') + '\n');
    model.feed(std::string(1024 * 1024, 'x') + '\n');
    CHECK(model.diagnostics().oversized_lines == 2);
    model.feed("@ETR,1,E,7,1,1"); model.finish();
    CHECK(model.diagnostics().malformed_lines == std::size(bad) + 3);
    model.feed(event(1, 1, 0, EventType::Marker));
    CHECK(model.events().size() == 1);
    model.feed(event(2, 2, 0, EventType::Marker, 0, 0, "", 999));
    CHECK(model.diagnostics().ignored_session_records == 1);
}

void single_core_timing()
{
    TraceModel model;
    model.feed(header() + event(0, 0, 0, EventType::TaskCreate, 1, 0, "IDLE0") +
        event(0, 0, 0, EventType::TaskCreate, 2, 3, "worker") +
        event(1, 0, 0, EventType::SwitchIn, 1) +
        event(2, 10, 0, EventType::SwitchOut, 1) +
        event(3, 10, 0, EventType::SwitchIn, 2) +
        event(4, 70, 0, EventType::Blocked, 2) +
        event(5, 80, 0, EventType::SwitchIn, 1) + event(6, 100, 0, EventType::Marker));
    const auto all = model.analyze(); coverage(all);
    CHECK(all.cores[0].busy_us == 60); CHECK(all.cores[0].idle_us == 30);
    CHECK(all.cores[0].unknown_us == 10); CHECK(std::abs(all.cores[0].known_percent - 90) < .001);
    const auto clipped = model.analyze(20, 120); coverage(clipped);
    CHECK(clipped.cores[0].busy_us == 50); CHECK(clipped.cores[0].idle_us == 20);
    CHECK(clipped.cores[0].unknown_us == 30);
    const auto before = model.analyze(0, 5); coverage(before); CHECK(before.cores[0].idle_us == 5);
    const auto reversed = model.analyze(100, 10); CHECK(reversed.spans.empty());
}

void smp_ordering()
{
    TraceModel model;
    model.feed(header(2) + event(1, 0, 0, EventType::TaskCreate, 1, 1, "a") +
        event(2, 0, 1, EventType::TaskCreate, 2, 2, "b") +
        event(3, 5, 0, EventType::SwitchIn, 1) + event(4, 0, 1, EventType::SwitchIn, 2) +
        event(5, 20, 0, EventType::SwitchOut, 1) + event(6, 10, 1, EventType::SwitchOut, 2) +
        event(7, 30, 0, EventType::Marker));
    const auto a = model.analyze(); coverage(a);
    CHECK(a.cores[0].busy_us == 15); CHECK(a.cores[0].unknown_us == 15);
    CHECK(a.cores[1].busy_us == 10); CHECK(a.cores[1].unknown_us == 20);
    CHECK(model.diagnostics().sequence_gaps == 0); CHECK(model.first_timestamp() == 0);
    TraceModel mismatch;
    mismatch.feed(header() + event(1, 0, 0, EventType::SwitchIn, 1) +
        event(2, 10, 0, EventType::SwitchOut, 2) + event(3, 20, 0, EventType::Marker));
    const auto unknown = mismatch.analyze(); coverage(unknown);
    CHECK(unknown.cores[0].busy_us == 0); CHECK(unknown.cores[0].unknown_us == 20);
    TraceModel cross_delete;
    cross_delete.feed(header(2) + event(1, 0, 0, EventType::SwitchIn, 9) +
        event(2, 10, 1, EventType::TaskDelete, 9) + event(3, 20, 1, EventType::Marker));
    const auto deleted = cross_delete.analyze(); coverage(deleted);
    CHECK(deleted.cores[0].busy_us == 10); CHECK(deleted.cores[0].unknown_us == 10);
}

void losses_and_sessions()
{
    TraceModel model;
    model.feed(header(2) + event(1, 0, 0, EventType::SwitchIn, 1) +
        event(2, 0, 1, EventType::SwitchIn, 2) + event(3, 20, 0, EventType::Marker) +
        event(5, 40, 0, EventType::SwitchIn, 1) + event(6, 100, 0, EventType::Marker));
    auto a = model.analyze(); coverage(a);
    CHECK(a.cores[0].busy_us == 80); CHECK(a.cores[0].unknown_us == 20);
    CHECK(a.cores[1].busy_us == 20); CHECK(a.cores[1].unknown_us == 80);
    CHECK(a.losses.size() == 1); CHECK(a.losses[0].missing_events == 1);
    CHECK(model.diagnostics().sequence_gaps == 1); CHECK(model.diagnostics().missing_events == 1);
    model.feed(header(2) + event(0, 0, 0, EventType::TaskCreate, 1, 2, "late metadata") +
        event(0, 0, 0, EventType::TaskCreate, 1, 2, "late metadata"));
    CHECK(model.events().size() == 5); CHECK(model.tasks().size() == 2);
    CHECK(!model.tasks()[0].has_creation); CHECK(model.tasks()[0].name == "late metadata");
    model.feed(event(6, 100, 0, EventType::Marker)); CHECK(model.diagnostics().duplicate_events == 1);
    model.feed("@ETR,1,S,7,8,3\n@ETR,1,S,7,6,1\n");
    CHECK(model.diagnostics().device_overwritten == 8); CHECK(model.diagnostics().device_object_drops == 3);
    CHECK(model.diagnostics().host_evicted == 0);
    model.feed(header(1, 8) + event(1, 2, 0, EventType::SwitchIn, 4, 0, "", 8));
    CHECK(model.diagnostics().session_restarts == 1); CHECK(model.events().size() == 1);
    CHECK(model.diagnostics().missing_events == 0); CHECK(model.diagnostics().device_overwritten == 0);
    CHECK(model.tasks().size() == 1); CHECK(model.header().session == 8);
    model.clear(); CHECK(!model.has_header()); CHECK(model.events().empty()); CHECK(model.tasks().empty());
    model.feed(header() + event(50, 100, 0, EventType::Marker));
    CHECK(model.diagnostics().missing_events == 49); CHECK(model.analyze(0, 200).cores[0].unknown_us == 200);
}

void task_reuse_and_retention()
{
    TraceModel model;
    model.feed(header() + event(1, 0, 0, EventType::TaskCreate, 9, 1, "first") +
        event(2, 0, 0, EventType::SwitchIn, 9) + event(3, 10, 0, EventType::TaskDelete, 9) +
        event(4, 10, 0, EventType::TaskCreate, 9, 2, "second") +
        event(5, 20, 0, EventType::SwitchIn, 9) + event(6, 40, 0, EventType::Marker));
    CHECK(model.tasks().size() == 2); CHECK(model.tasks()[0].key != model.tasks()[1].key);
    CHECK(model.tasks()[0].has_deletion); CHECK(model.tasks()[1].generation == 2);
    const auto a = model.analyze(); coverage(a);
    CHECK(a.cores[0].busy_us == 30); CHECK(a.cores[0].unknown_us == 10);
    CHECK(a.tasks.size() == 2); CHECK(a.tasks[0].name == "second"); CHECK(a.tasks[0].runtime_us == 20);
    model.feed(event(7, 41, 0, EventType::TaskDelete, 9) +
        event(0, 0, 0, EventType::TaskCreate, 9, 2, "second") +
        event(0, 0, 0, EventType::TaskCreate, 9, 2, "second"));
    CHECK(model.tasks().size() == 2); CHECK(model.tasks()[1].has_deletion);
    CHECK(model.tasks()[1].deleted_us == 41); CHECK(model.events().size() == 7);
    model.feed(event(8, 42, 0, EventType::SwitchOut, 9));
    CHECK(model.tasks().size() == 2); CHECK(model.events().back().task_key == model.tasks()[1].key);
    CHECK(model.tasks()[1].deleted_us == 41);
    TraceModel bounded(3);
    bounded.feed(header() + event(1, 0, 0, EventType::SwitchIn, 4) + event(2, 40, 0, EventType::Marker) +
        event(3, 20, 0, EventType::Marker) + event(4, 10, 0, EventType::Marker) +
        event(5, 30, 0, EventType::SwitchIn, 4) + event(6, 50, 0, EventType::Marker));
    CHECK(bounded.events().size() == 3); CHECK(bounded.diagnostics().host_evicted == 3);
    CHECK(bounded.first_timestamp() == 10); CHECK(bounded.last_timestamp() == 50);
    const auto retained = bounded.analyze(); coverage(retained);
    CHECK(retained.cores[0].busy_us == 20); CHECK(retained.cores[0].unknown_us == 20);
    // At high task churn the metadata dictionary stays bounded and reports unavailable names.
    TraceModel churn(2); churn.feed(header());
    for (std::uint64_t n = 1; n <= 5000; ++n) {
        churn.feed(event(n * 2 - 1, n * 2, 0, EventType::TaskCreate, n, 1, "ephemeral"));
        churn.feed(event(n * 2, n * 2 + 1, 0, EventType::TaskDelete, n));
    }
    CHECK(churn.tasks().size() < 1024); CHECK(churn.events().size() == 2);
    CHECK(churn.diagnostics().host_evicted == 9998);
    TraceModel actors;
    actors.feed(header() + event(0, 0, 0, EventType::TaskCreate, 6, 1, "actor") +
        event(1, 1, 0, EventType::Marker, 6, 1, "marker") +
        event(2, 2, 0, EventType::QueueSend, 6) + event(3, 3, 0, EventType::QueueReceive, 6));
    CHECK(actors.tasks().size() == 1);
    for (const auto& e : actors.events()) CHECK(e.task_key == actors.tasks()[0].key);
}

void serialization(const std::filesystem::path& directory)
{
    const auto trace = directory / "model-roundtrip.etrace";
    TraceModel model;
    model.feed(header() + event(0, 0, 0, EventType::TaskCreate, 9, 1, "first") +
        event(1, 0, 0, EventType::SwitchIn, 9) + event(2, 10, 0, EventType::TaskDelete, 9) +
        event(3, 20, 0, EventType::TaskCreate, 9, 2, "second") +
        event(4, 20, 0, EventType::SwitchIn, 9) + event(5, 40, 0, EventType::Marker) +
        "@ETR,1,S,7,23,2\n");
    std::string error;
    CHECK(model.save(trace, error)); CHECK(error.empty());
    TraceModel loaded; CHECK(loaded.load(trace, error));
    CHECK(loaded.events().size() == model.events().size()); CHECK(loaded.tasks().size() == 2);
    CHECK(loaded.tasks()[0].name == "first"); CHECK(loaded.tasks()[1].name == "second");
    CHECK(loaded.analyze().cores[0].busy_us == model.analyze().cores[0].busy_us);
    CHECK(loaded.diagnostics().device_overwritten == 23); CHECK(loaded.diagnostics().device_object_drops == 2);
    CHECK(!loaded.load(directory / "does-not-exist.etrace", error)); CHECK(loaded.events().size() == 5);
    const auto invalid = directory / "invalid.etrace";
    { std::ofstream output(invalid); output << "ordinary text\n@ETR,9,H,1,1000000,1,10\n"; }
    CHECK(!loaded.load(invalid, error)); CHECK(loaded.events().size() == 5);
    TraceModel bounded(5); bounded.feed(demo_trace());
    CHECK(bounded.save(trace, error)); TraceModel bounded_reload(5); CHECK(bounded_reload.load(trace, error));
    CHECK(bounded_reload.diagnostics().host_evicted == bounded.diagnostics().host_evicted);
    CHECK(bounded_reload.events().size() == 5); CHECK(!bounded_reload.tasks().empty());
    CHECK(bounded_reload.tasks().front().name != "Task 1");
    TraceModel empty; CHECK(!empty.save(trace, error));
    TraceModel dictionary;
    dictionary.feed(header() + event(0, 0, 0, EventType::TaskCreate, 1, 3, "metadata-only") +
        event(0, 0, 0, EventType::QueueCreate, 5, 4, "work queue"));
    CHECK(dictionary.events().empty()); CHECK(dictionary.queues().size() == 1);
    CHECK(dictionary.save(trace, error)); CHECK(loaded.load(trace, error));
    CHECK(loaded.events().empty()); CHECK(loaded.tasks().size() == 1);
    CHECK(loaded.tasks()[0].name == "metadata-only"); CHECK(!loaded.tasks()[0].has_creation);
    CHECK(loaded.queues().at(5).name == "work queue"); CHECK(loaded.queues().at(5).value == 4);
    dictionary.feed(event(1, 0, 0, EventType::QueueDelete, 5)); CHECK(dictionary.queues().empty());
    dictionary.feed(event(2, 1, 0, EventType::TaskCreate, 1, 1, "original name") +
        event(0, 0, 0, EventType::TaskCreate, 1, 2, "current name"));
    CHECK(dictionary.save(trace, error)); CHECK(loaded.load(trace, error));
    CHECK(loaded.tasks()[0].name == "current name"); CHECK(loaded.tasks()[0].priority == 2);
}

void utf8_and_demo(const std::filesystem::path& directory)
{
    CHECK(display_text("caf\xc3\xa9") == "caf\xc3\xa9");
    CHECK(display_text("a\n\tb") == "a  b");
    CHECK(display_text(std::string("\xf0\x9f", 2)) == "\xef\xbf\xbd\xef\xbf\xbd");
    CHECK(display_text(std::string("\xc0\xaf", 2)) == "\xef\xbf\xbd\xef\xbf\xbd");
    CHECK(display_text(std::string("\xed\xa0\x80", 3)) == "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd");
    TraceModel demo; demo.feed(demo_trace()); demo.finish();
    CHECK(demo.diagnostics().malformed_lines == 0); CHECK(demo.diagnostics().missing_events == 0);
    CHECK(demo.header().cores == 2); CHECK(demo.tasks().size() == 4);
    const auto analysis = demo.analyze(); coverage(analysis);
    CHECK(analysis.end_us - analysis.begin_us == 120000);
    CHECK(analysis.cores[0].busy_us == 30000); CHECK(analysis.cores[1].busy_us == 42000);
    CHECK(analysis.cores[0].known_percent == 100); CHECK(analysis.cores[1].known_percent == 100);
    CHECK(analysis.cores[0].busy_percent_of_known == 25); CHECK(analysis.cores[1].busy_percent_of_known == 35);
    std::ofstream fixture(directory / "demo.etrace", std::ios::binary); fixture << demo_trace();
}

void capture_file(const std::filesystem::path& path, bool firmware)
{
    const auto start = std::chrono::steady_clock::now();
    TraceModel model; std::string error;
    CHECK(model.load(path, error));
    const auto loaded = std::chrono::steady_clock::now();
    const auto analysis = model.analyze(); coverage(analysis);
    const auto analyzed = std::chrono::steady_clock::now();
    CHECK(model.diagnostics().malformed_lines == 0);
    CHECK(model.events().size() <= model.max_events());
    if (firmware) {
        CHECK(model.header().cores == 2); CHECK(model.header().capacity == 128);
        CHECK(model.events().size() == 128); CHECK(model.diagnostics().device_overwritten > 0);
        CHECK(model.diagnostics().device_object_drops == 0); CHECK(model.diagnostics().host_evicted == 0);
        CHECK(model.diagnostics().ordinary_lines > 0); CHECK(model.diagnostics().missing_events > 0);
        for (const auto* name : {"main", "IDLE0", "IDLE1", "trace_consumer", "trace_producer"})
            CHECK(std::any_of(model.tasks().begin(), model.tasks().end(), [&](const Task& t) { return t.name == name; }));
        for (unsigned core = 0; core < 2; ++core)
            CHECK(std::any_of(model.events().begin(), model.events().end(), [&](const Event& e) { return e.core == core && e.type == EventType::SwitchIn; }));
        CHECK(std::any_of(model.events().begin(), model.events().end(), [](const Event& e) {
            return e.type == EventType::Marker && e.text == "force overwrite" && e.value >= 0 && e.value < 160 && e.task_key != 0;
        }));
        const bool end_marker = std::any_of(model.events().begin(), model.events().end(), [](const Event& e) {
            return e.type == EventType::Marker && e.text == "snapshot complete" && e.value == 42;
        });
        // Even the final marker may be dropped by the deliberate nonblocking
        // SMP hook. Require an explicit in-stream loss when it is absent.
        if (!end_marker) CHECK(model.diagnostics().sequence_gaps > 1);
        CHECK(std::any_of(model.queues().begin(), model.queues().end(), [](const auto& q) { return q.second.name == "smoke queue"; }));
    }
    const auto milliseconds = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::cout << "Capture: " << model.events().size() << " events, " << model.tasks().size() << " tasks, " << model.queues().size()
              << " queues, missing=" << model.diagnostics().missing_events << ", device_overwritten="
              << model.diagnostics().device_overwritten << ", host_evicted=" << model.diagnostics().host_evicted
              << ", load_ms=" << milliseconds(start, loaded) << ", analysis_ms=" << milliseconds(loaded, analyzed) << '\n';
    for (const auto& core : analysis.cores)
        std::cout << "CPU" << core.core << ": busy_us=" << core.busy_us << ", idle_us=" << core.idle_us << ", unknown_us=" << core.unknown_us << '\n';
}
}

int main(int argc, char** argv)
{
    try {
        if (argc == 3 && (std::string_view(argv[1]) == "--verify-firmware" || std::string_view(argv[1]) == "--profile")) {
            capture_file(std::filesystem::u8path(argv[2]), std::string_view(argv[1]) == "--verify-firmware");
            std::cout << "Trace capture: " << assertions << " checks passed\n"; return EXIT_SUCCESS;
        }
        if (argc != 1) throw std::runtime_error("Usage: TraceModelTests [--verify-firmware|--profile CAPTURE]");
        const auto directory = std::filesystem::current_path();
        parse_chunks(); malformed_records(); single_core_timing(); smp_ordering();
        losses_and_sessions(); task_reuse_and_retention(); serialization(directory); utf8_and_demo(directory);
        std::cout << "Trace model: " << assertions << " checks passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Trace model test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}

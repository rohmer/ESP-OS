#include "ngram_trie/esp_runtime.h"
#include "ngram_trie/benchmark_startup.h"

#include "ngram_bench_cases.h"

#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "espos/TaskScheduler.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <inttypes.h>
#include <type_traits>

namespace ngram_trie {
namespace {

constexpr char tag[] = "ngram_bench";
constexpr int rounds = 3;
constexpr std::uint32_t stack_bytes = 6144;
DRAM_ATTR espos::TaskId benchmark_task = espos::invalid_task_id;
DRAM_ATTR std::atomic<esp_err_t> result_status{ESP_ERR_INVALID_STATE};
DRAM_ATTR esp_err_t poll_error = ESP_OK;
constexpr auto sample_capacity = std::max(std::size(keyboard_parity::kPrefixCases),
                                          std::size(keyboard_parity::kAutocorrectCases)) * rounds;
// One serialized finite job owns this bounded timing workspace. Keep growing
// generated case lists off its small FreeRTOS stack without introducing a heap.
DRAM_ATTR std::array<std::int64_t, sample_capacity> samples;

void PrintHeap(const char* stage)
{
    constexpr auto internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    constexpr auto external = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    ESP_LOGI(tag, "%s heap bytes internal free=%zu largest=%zu min=%zu, psram free=%zu largest=%zu min=%zu",
             stage, heap_caps_get_free_size(internal), heap_caps_get_largest_free_block(internal),
             heap_caps_get_minimum_free_size(internal), heap_caps_get_free_size(external),
             heap_caps_get_largest_free_block(external), heap_caps_get_minimum_free_size(external));
}

template <typename Cases, typename Call, typename Check>
esp_err_t Measure(espos::TaskContext& task, const char* name, const Cases& cases, Call query, Check check)
{
    if constexpr (std::extent_v<Cases> == 0) return ESP_OK;
    for (const auto& input : cases) {
        if (task.stop_requested()) return ESP_ERR_INVALID_STATE;
        query(input);
    }
    std::size_t index = 0;
    std::size_t failures = 0;
    for (int round = 0; round < rounds; ++round) {
        for (const auto& input : cases) {
            if (task.stop_requested()) return ESP_ERR_INVALID_STATE;
            const auto start = esp_timer_get_time();
            query(input);
            samples[index++] = esp_timer_get_time() - start;
            if (round == 0 && !check(input)) {
                if (failures < 5) ESP_LOGE(tag, "%s mismatch: %s", name, input.name);
                ++failures;
            }
        }
        if (!task.delay(1)) return ESP_ERR_INVALID_STATE;
    }

    std::sort(samples.begin(), samples.begin() + index);
    const auto percentile = [&](std::size_t percent) {
        return samples[(index * percent + 99) / 100 - 1];
    };
    ESP_LOGI(tag, "%s parity %zu/%zu; warmed microseconds p50=%" PRId64 " p95=%" PRId64
                 " p99=%" PRId64 " max=%" PRId64 " (%zu queries)", name, std::size(cases) - failures,
             std::size(cases), percentile(50), percentile(95), percentile(99), samples[index - 1], index);
    return failures == 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t Run(espos::TaskContext& task, bool prefer_psram)
{
    // The UI may already be using DefaultPredictor's single-caller workspace.
    // Borrow the same immutable partition/cache through a separate workspace;
    // close it before publishing completion so application rollback is safe.
    FlashPredictor predictor;
    PrintHeap("before mapping");
    auto start = esp_timer_get_time();
    auto status = predictor.Open(prefer_psram);
    auto load_time = esp_timer_get_time() - start;
    if (status != ESP_OK) {
        ESP_LOGE(tag, "trie startup failed: %s", esp_err_to_name(status));
        return status;
    }

    ESP_LOGI(tag, "mapped=%zu bytes nodes=%lu open_us=%" PRId64 " scratch=%zu bytes region=%s",
             predictor.MappedBytes(), static_cast<unsigned long>(predictor.Trie().NodeCount()), load_time,
             predictor.ScratchBytes(), predictor.UsesPsram() ? "PSRAM" : "internal RAM");
    PrintHeap("after mapping and scratch allocation");

    constexpr char digits[] = "0123456789ABCDEF";
    char sha256[65]{};
    for (std::size_t i = 0; i < 32; ++i) {
        sha256[i * 2] = digits[predictor.ModelHash()[i] >> 4];
        sha256[i * 2 + 1] = digits[predictor.ModelHash()[i] & 0x0f];
    }
    if (std::string_view(sha256) != keyboard_parity::kModelSha256) {
        ESP_LOGE(tag, "model does not match the GBUTest fixture: %s", sha256);
        return ESP_ERR_INVALID_RESPONSE;
    }

    std::array<Suggestion, kSuggestionCount> suggestions;
    std::size_t count = 0;
    status = Measure(task, "prefix", keyboard_parity::kPrefixCases, [&](const auto& test) {
        count = predictor.SuggestFolded(test.prefix, test.previous, test.older, suggestions.data());
    }, [&](const auto& test) {
        if (count != static_cast<std::size_t>(test.count)) return false;
        for (std::size_t index = 0; index < count; ++index)
            if (suggestions[index].Word() != test.words[index]) return false;
        return true;
    });
    if (status != ESP_OK) return status;

    AutocorrectResult result;
    bool applied = false;
    status = Measure(task, "autocorrect", keyboard_parity::kAutocorrectCases, [&](const auto& test) {
        applied = predictor.Autocorrect(test.typed, result, test.previous, test.older, 0.0);
    }, [&](const auto& test) {
        const std::string_view expected(test.word);
        if (expected.empty()) return !applied;
        return applied && result.word == expected && std::abs(result.probability - test.probability) <= 1e-10;
    });
    if (status != ESP_OK) return status;
    PrintHeap("after queries");
    ESP_LOGI(tag, "benchmark task stack reserved=%u bytes minimum free=%u bytes", static_cast<unsigned>(stack_bytes),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    return ESP_OK;
}

void BenchmarkTask(espos::TaskContext& task, void* parameter)
{
    const auto result = task.stop_requested() ? ESP_ERR_INVALID_STATE : Run(task, parameter != nullptr);
    result_status.store(result);
}

} // namespace

esp_err_t start_benchmark(bool prefer_psram)
{
    if (benchmark_task != espos::invalid_task_id) return ESP_ERR_INVALID_STATE;
    static bool requested_psram = true;
    espos::TaskOptions options;
    options.name = "ngram_bench";
    options.stack_bytes = stack_bytes;
    options.priority = tskIDLE_PRIORITY + 2;
    espos::TaskId task_id{};
    poll_error = ESP_OK;
    result_status.store(ESP_ERR_NOT_FINISHED);
    const auto result = espos::TaskScheduler::instance().create(options, BenchmarkTask,
        prefer_psram ? &requested_psram : nullptr, task_id);
    if (result != ESP_OK) {
        result_status.store(result);
        return result;
    }
    benchmark_task = task_id;
    return ESP_OK;
}

esp_err_t benchmark_status()
{
    if (poll_error != ESP_OK) return poll_error;
    if (benchmark_task == espos::invalid_task_id) return result_status.load();
    auto& scheduler = espos::TaskScheduler::instance();
    const auto joined = scheduler.join(benchmark_task, 0);
    if (joined == ESP_ERR_TIMEOUT) return ESP_ERR_NOT_FINISHED;
    if (joined != ESP_OK) { poll_error = joined; return joined; }
    const auto released = scheduler.release(benchmark_task);
    if (released != ESP_OK) { poll_error = released; return released; }
    benchmark_task = espos::invalid_task_id;
    poll_error = ESP_OK;
    // The scheduler can skip an invocation if it was stopped before entry.
    if (result_status.load() == ESP_ERR_NOT_FINISHED) result_status.store(ESP_ERR_INVALID_STATE);
    return result_status.load();
}

esp_err_t stop_benchmark(std::uint32_t timeout_ms)
{
    if (benchmark_task == espos::invalid_task_id) return ESP_OK;
    auto& scheduler = espos::TaskScheduler::instance();
    auto result = scheduler.request_stop(benchmark_task);
    if (result != ESP_OK) return result;
    const auto ticks = (std::uint64_t{timeout_ms} * configTICK_RATE_HZ + 999u) / 1000u;
    const auto maximum = std::uint64_t{portMAX_DELAY} - 1u;
    result = scheduler.join(benchmark_task, static_cast<TickType_t>(ticks > maximum ? maximum : ticks));
    if (result != ESP_OK) return result;
    result = scheduler.release(benchmark_task);
    if (result != ESP_OK) return result;
    benchmark_task = espos::invalid_task_id;
    poll_error = ESP_OK;
    if (result_status.load() == ESP_ERR_NOT_FINISHED) result_status.store(ESP_ERR_INVALID_STATE);
    return ESP_OK;
}

void StartTrieBenchmark(bool prefer_psram)
{
    const auto result = start_benchmark(prefer_psram);
    if (result != ESP_OK)
        ESP_LOGE(tag, "could not create the benchmark task: %s", esp_err_to_name(result));
}

} // namespace ngram_trie

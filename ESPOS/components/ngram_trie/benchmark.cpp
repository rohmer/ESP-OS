#include "ngram_trie/esp_runtime.h"

#include "ngram_bench_cases.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "espos/TaskScheduler.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <inttypes.h>
#include <type_traits>

namespace ngram_trie {
namespace {

constexpr char tag[] = "ngram_bench";
constexpr int rounds = 3;
constexpr std::uint32_t stack_bytes = 6144;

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
bool Measure(espos::TaskContext& task, const char* name, const Cases& cases, Call query, Check check)
{
    if (std::size(cases) == 0) return true;
    for (const auto& input : cases) {
        if (task.stop_requested()) return false;
        query(input);
    }
    std::array<std::int64_t, std::extent_v<Cases> * rounds> samples;
    std::size_t index = 0;
    std::size_t failures = 0;
    for (int round = 0; round < rounds; ++round) {
        for (const auto& input : cases) {
            if (task.stop_requested()) return false;
            const auto start = esp_timer_get_time();
            query(input);
            samples[index++] = esp_timer_get_time() - start;
            if (round == 0 && !check(input)) {
                if (failures < 5) ESP_LOGE(tag, "%s mismatch: %s", name, input.name);
                ++failures;
            }
        }
        if (!task.delay(1)) return false;
    }

    std::sort(samples.begin(), samples.end());
    const auto percentile = [&](std::size_t percent) {
        return samples[(index * percent + 99) / 100 - 1];
    };
    ESP_LOGI(tag, "%s parity %zu/%zu; warmed microseconds p50=%" PRId64 " p95=%" PRId64
                 " p99=%" PRId64 " max=%" PRId64 " (%zu queries)", name, std::size(cases) - failures,
             std::size(cases), percentile(50), percentile(95), percentile(99), samples[index - 1], index);
    return true;
}

void Run(espos::TaskContext& task, bool prefer_psram)
{
    auto& predictor = DefaultPredictor();
    PrintHeap("before mapping");
    auto start = esp_timer_get_time();
    auto status = predictor.Open(prefer_psram);
    auto load_time = esp_timer_get_time() - start;
    if (status != ESP_OK) {
        ESP_LOGE(tag, "trie startup failed: %s", esp_err_to_name(status));
        return;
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
        return;
    }

    std::array<Suggestion, kSuggestionCount> suggestions;
    std::size_t count = 0;
    if (!Measure(task, "prefix", keyboard_parity::kPrefixCases, [&](const auto& test) {
        count = predictor.SuggestFolded(test.prefix, test.previous, test.older, suggestions.data());
    }, [&](const auto& test) {
        if (count != static_cast<std::size_t>(test.count)) return false;
        for (std::size_t index = 0; index < count; ++index)
            if (suggestions[index].Word() != test.words[index]) return false;
        return true;
    })) return;

    AutocorrectResult result;
    bool applied = false;
    if (!Measure(task, "autocorrect", keyboard_parity::kAutocorrectCases, [&](const auto& test) {
        applied = predictor.Autocorrect(test.typed, result, test.previous, test.older, 0.0);
    }, [&](const auto& test) {
        const std::string_view expected(test.word);
        if (expected.empty()) return !applied;
        return applied && result.word == expected && std::abs(result.probability - test.probability) <= 1e-10;
    })) return;
    PrintHeap("after queries");
    ESP_LOGI(tag, "benchmark task stack reserved=%u bytes minimum free=%u bytes", static_cast<unsigned>(stack_bytes),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
}

void BenchmarkTask(espos::TaskContext& task, void* parameter)
{
    if (!task.stop_requested()) Run(task, parameter != nullptr);
}

} // namespace

void StartTrieBenchmark(bool prefer_psram)
{
    static bool requested_psram = true;
    espos::TaskOptions options;
    options.name = "ngram_bench";
    options.stack_bytes = stack_bytes;
    options.priority = tskIDLE_PRIORITY + 2;
    espos::TaskId task_id{};
    const auto result = espos::TaskScheduler::instance().create(options, BenchmarkTask,
        prefer_psram ? &requested_psram : nullptr, task_id);
    if (result != ESP_OK) {
        ESP_LOGE(tag, "could not create the benchmark task: %s", esp_err_to_name(result));
    }
}

} // namespace ngram_trie

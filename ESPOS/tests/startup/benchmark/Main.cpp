#include "ngram_trie/benchmark_startup.h"
#include "espos/TaskScheduler.h"
#include "Fake.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
unsigned checks;
#define CHECK(value) do { ++checks; if (!(value)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #value); std::abort(); } } while (false)
auto& scheduler() { return espos::TaskScheduler::instance(); }
void reset() {
    CHECK(ngram_trie::stop_benchmark(0) == ESP_OK);
    fake::state = {};
    scheduler().reset();
}
void lifecycle() {
    CHECK(ngram_trie::benchmark_status() == ESP_ERR_INVALID_STATE);
    reset();
    CHECK(ngram_trie::start_benchmark(true) == ESP_OK);
    CHECK(ngram_trie::benchmark_status() == ESP_ERR_NOT_FINISHED);
    CHECK(ngram_trie::start_benchmark(false) == ESP_ERR_INVALID_STATE);
    scheduler().run(false); // Query callback returned, native task not yet joined.
    CHECK(fake::state.live_predictors == 0 && fake::state.opened == 1 && fake::state.closed == 1);
    CHECK(fake::state.preferred_psram && fake::state.default_predictor_calls == 0);
    CHECK(ngram_trie::benchmark_status() == ESP_ERR_NOT_FINISHED && scheduler().releases == 0);
    scheduler().finish();
    CHECK(ngram_trie::benchmark_status() == ESP_OK && scheduler().releases == 1);
    CHECK(ngram_trie::benchmark_status() == ESP_OK && scheduler().releases == 1);
    CHECK(ngram_trie::stop_benchmark(0) == ESP_OK);
}
void parity() {
    for (unsigned variant = 0; variant < 4; ++variant) {
        reset();
        if (variant == 0) fake::state.open_result = ESP_ERR_NO_MEM;
        if (variant == 1) fake::state.hash_mismatch = true;
        if (variant == 2) fake::state.prefix_mismatch = true;
        if (variant == 3) fake::state.correction_mismatch = true;
        CHECK(ngram_trie::start_benchmark(false) == ESP_OK);
        scheduler().run();
        CHECK(ngram_trie::benchmark_status() == (variant == 0 ? ESP_ERR_NO_MEM : ESP_ERR_INVALID_RESPONSE));
        CHECK(fake::state.live_predictors == 0 && fake::state.default_predictor_calls == 0);
        CHECK(!fake::state.preferred_psram);
    }
}
void failures() {
    reset();
    scheduler().create_error = ESP_ERR_NO_MEM;
    CHECK(ngram_trie::start_benchmark(true) == ESP_ERR_NO_MEM);
    CHECK(ngram_trie::benchmark_status() == ESP_ERR_NO_MEM && !scheduler().active);

    reset();
    CHECK(ngram_trie::start_benchmark(true) == ESP_OK);
    scheduler().join_error = ESP_FAIL;
    CHECK(ngram_trie::benchmark_status() == ESP_FAIL);
    scheduler().join_error = ESP_OK;
    scheduler().run();
    CHECK(ngram_trie::benchmark_status() == ESP_FAIL); // Terminal control error is stable.
    CHECK(ngram_trie::start_benchmark(true) == ESP_ERR_INVALID_STATE);
    CHECK(ngram_trie::stop_benchmark(0) == ESP_OK && !scheduler().active);

    reset();
    CHECK(ngram_trie::start_benchmark(false) == ESP_OK);
    scheduler().run();
    scheduler().release_error = ESP_FAIL;
    CHECK(ngram_trie::benchmark_status() == ESP_FAIL && scheduler().active);
    CHECK(ngram_trie::stop_benchmark(0) == ESP_FAIL);
    CHECK(ngram_trie::start_benchmark(false) == ESP_ERR_INVALID_STATE);
    scheduler().release_error = ESP_OK;
    CHECK(ngram_trie::stop_benchmark(0) == ESP_OK && !scheduler().active);

    reset();
    CHECK(ngram_trie::start_benchmark(false) == ESP_OK);
    scheduler().stop_error = ESP_FAIL;
    CHECK(ngram_trie::stop_benchmark(5000) == ESP_FAIL && scheduler().active);
    scheduler().stop_error = ESP_OK;
    scheduler().finish_on_join = true;
    CHECK(ngram_trie::stop_benchmark(5000) == ESP_OK && !scheduler().active);
}
void cancellation() {
    reset();
    CHECK(ngram_trie::start_benchmark(true) == ESP_OK);
    CHECK(ngram_trie::stop_benchmark(0) == ESP_ERR_TIMEOUT && scheduler().active);
    CHECK(ngram_trie::start_benchmark(true) == ESP_ERR_INVALID_STATE);
    scheduler().run();
    CHECK(fake::state.opened == 0); // Cancelled before query callback entered.
    CHECK(ngram_trie::stop_benchmark(0) == ESP_OK);
    CHECK(ngram_trie::benchmark_status() == ESP_ERR_INVALID_STATE);

    reset();
    fake::state.cancel_on_delay = true;
    CHECK(ngram_trie::start_benchmark(false) == ESP_OK);
    scheduler().run();
    CHECK(ngram_trie::benchmark_status() == ESP_ERR_INVALID_STATE);
    CHECK(fake::state.opened == 1 && fake::state.closed == 1 && fake::state.live_predictors == 0);
}
void inline_completion() {
    reset();
    scheduler().inline_completion = true;
    CHECK(ngram_trie::start_benchmark(true) == ESP_OK);
    CHECK(ngram_trie::benchmark_status() == ESP_OK && scheduler().releases == 1);
    CHECK(fake::state.live_predictors == 0 && fake::state.default_predictor_calls == 0);
    ngram_trie::StartTrieBenchmark(false); // Legacy runtime entry point still schedules the finite job.
    CHECK(ngram_trie::benchmark_status() == ESP_OK && scheduler().creates == 2 && scheduler().releases == 2);
}
}
int main(int argc, char** argv) {
    CHECK(argc == 2);
    if (!std::strcmp(argv[1], "lifecycle")) lifecycle();
    else if (!std::strcmp(argv[1], "parity")) parity();
    else if (!std::strcmp(argv[1], "failures")) failures();
    else if (!std::strcmp(argv[1], "cancellation")) cancellation();
    else if (!std::strcmp(argv[1], "inline")) inline_completion();
    else CHECK(false);
    std::printf("Benchmark %s: %u checks passed\n", argv[1], checks);
}

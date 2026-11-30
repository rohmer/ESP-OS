#pragma once

#include <cstdint>
#include "esp_err.h"

namespace ngram_trie {

// Available only when ESPOS_NGRAM_BENCH_CASES selects a generated GBU header.
// Lifecycle APIs require task context, external serialization and an owning
// caller other than the benchmark task. No caller pointers are retained.
esp_err_t start_benchmark(bool prefer_psram);

// Polls the finite task, joins/releases its scheduler record after completion.
// NOT_FINISHED means pending. ESP_OK means model hash, prefix and autocorrect
// parity all passed; native/model/parity errors are reported unchanged.
// Calling before start returns INVALID_STATE. This probe is not a health task.
esp_err_t benchmark_status();

// Request cooperative cancellation, then join/release before dependencies may
// be closed. Idempotent. Timeout retains ownership for retry and blocks restart.
esp_err_t stop_benchmark(std::uint32_t timeout_ms = 5000);

// Compatibility entry point used by the pinned runtime's StartTrieRuntime().
void StartTrieBenchmark(bool prefer_psram);

} // namespace ngram_trie

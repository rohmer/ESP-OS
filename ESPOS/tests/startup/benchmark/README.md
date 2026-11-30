# Managed finite GBU benchmark contracts

These tests compile the production `components/ngram_trie/benchmark.cpp` against
narrow SDK/predictor/scheduler fakes. They verify real task completion before
readiness, stable native errors, complete model/prefix/autocorrect parity,
workspace isolation from the UI predictor, cancellation, retained ownership on
timeout or release failure, and completion before the create call returns.

```sh
cmake -S ESPOS/tests/startup/benchmark -B build/startup-benchmark -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-benchmark --config Release
ctest --test-dir build/startup-benchmark -C Release --output-on-failure
```

The firmware feature remains selected by `ESPOS_NGRAM_BENCH_CASES`; the generated
header supplies the expected model hash and query results. Aspect's Full-profile
application service starts it, waits for joined finite completion, and cancels
and joins it during rollback before its trie prerequisites can be released.
Latency statistics retain the existing three warmed rounds. A mismatch now
returns `ESP_ERR_INVALID_RESPONSE` instead of only logging it. Model-open errors
propagate unchanged. This host fixture does not measure device latency or real
model parity; use generated desktop reference vectors on the board for that.

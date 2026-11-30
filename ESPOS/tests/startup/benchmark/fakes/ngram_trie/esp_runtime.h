#pragma once
#include "Fake.h"
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace ngram_trie {
inline constexpr std::size_t kSuggestionCount = 3;
struct Suggestion { std::string_view word; std::string_view Word() const { return word; } };
struct AutocorrectResult { std::string_view word; double probability = 0; };
struct Model { unsigned NodeCount() const { return 42; } };
class FlashPredictor {
public:
    FlashPredictor() { ++fake::state.live_predictors; }
    ~FlashPredictor() { if (open_) ++fake::state.closed; --fake::state.live_predictors; }
    esp_err_t Open(bool prefer) {
        ++fake::state.opened; fake::state.preferred_psram = prefer;
        open_ = fake::state.open_result == ESP_OK;
        return fake::state.open_result;
    }
    std::size_t MappedBytes() const { return 65536; }
    Model Trie() const { return {}; }
    std::size_t ScratchBytes() const { return 1000; }
    bool UsesPsram() const { return fake::state.preferred_psram; }
    const std::uint8_t* ModelHash() const {
        static std::uint8_t hash[32]{}; hash[0] = fake::state.hash_mismatch ? 1 : 0; return hash;
    }
    std::size_t SuggestFolded(std::string_view, std::string_view, std::string_view, Suggestion* output) {
        output[0].word = fake::state.prefix_mismatch ? "bad" : "the"; return 1;
    }
    bool Autocorrect(std::string_view, AutocorrectResult& output, std::string_view, std::string_view, double) {
        output.word = fake::state.correction_mismatch ? "bad" : "the"; output.probability = .9; return true;
    }
private:
    bool open_ = false;
};
inline FlashPredictor& DefaultPredictor() {
    ++fake::state.default_predictor_calls;
    static FlashPredictor predictor; return predictor;
}
}

#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "tokenizer.h"

// Guesses, from a fixed word-frequency list, whether a piece ends at the
// position the user has typed up to. It never learns, so the same prefix
// always gives the same answer.
class Predictor {
public:
    struct Word {
        std::string text;
        double count;
        uint64_t ends; // bit n set = a piece ends after n characters
    };

    explicit Predictor(const Tokenizer& tokenizer);

    // Share (0..1) of the words starting with `prefix`, weighted by frequency,
    // that have a piece boundary right after it. -1 if no word matches.
    double boundaryChance(std::string_view prefix) const;

    const std::vector<Word>& words() const { return words_; } // sorted by text

    Predictor(const Predictor&) = delete; // prefixes_ points into words_
    Predictor& operator=(const Predictor&) = delete;

private:
    struct Weight {
        double total = 0, ending = 0;
    };
    std::vector<Word> words_;
    std::unordered_map<std::string_view, Weight> prefixes_;
};

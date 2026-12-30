#pragma once
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Splits words into subword pieces: always the longest vocabulary token that
// matches at the current position, or a single character if none does.
class Tokenizer {
public:
    Tokenizer(); // loads the built-in vocabulary

    std::vector<std::string> segment(std::string_view word) const;

    // Length of the piece at the start of `text` (at least 1 if text is non-empty).
    size_t longestMatch(std::string_view text) const;

    // True if some token is longer than `text` and starts with it.
    bool canGrow(std::string_view text) const;

    // Position in the vocabulary file (0 = most common), or -1 if not a token.
    int rank(std::string_view token) const;

    const std::vector<std::string>& tokens() const { return tokens_; }

private:
    std::vector<std::string> tokens_;
    std::unordered_map<std::string, int> rank_;
    std::unordered_set<std::string> properPrefixes_;
    size_t maxLen_ = 1;
};

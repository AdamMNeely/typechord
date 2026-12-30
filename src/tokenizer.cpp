#include "tokenizer.h"

#include <algorithm>
#include <sstream>

static const char kVocab[] = {
#include "vocab.inc" // data/vocab.txt as numbers, made by CMake
    0};

Tokenizer::Tokenizer() {
    std::istringstream in(kVocab);
    std::string token;
    while (in >> token) {
        if (!rank_.emplace(token, static_cast<int>(tokens_.size())).second)
            continue; // listed twice: the first position counts
        tokens_.push_back(token);
        maxLen_ = std::max(maxLen_, token.size());
        for (size_t n = 1; n < token.size(); ++n)
            properPrefixes_.insert(token.substr(0, n));
    }
}

size_t Tokenizer::longestMatch(std::string_view text) const {
    for (size_t n = std::min(maxLen_, text.size()); n > 1; --n)
        if (rank_.contains(std::string(text.substr(0, n))))
            return n;
    return std::min<size_t>(1, text.size());
}

std::vector<std::string> Tokenizer::segment(std::string_view word) const {
    std::vector<std::string> pieces;
    while (!word.empty()) {
        const size_t n = longestMatch(word);
        pieces.emplace_back(word.substr(0, n));
        word.remove_prefix(n);
    }
    return pieces;
}

bool Tokenizer::canGrow(std::string_view text) const {
    return properPrefixes_.contains(std::string(text));
}

int Tokenizer::rank(std::string_view token) const {
    const auto it = rank_.find(std::string(token));
    return it == rank_.end() ? -1 : it->second;
}

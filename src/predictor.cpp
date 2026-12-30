#include "predictor.h"

#include <algorithm>
#include <sstream>

static const char kWords[] = {
#include "words.inc" // data/words.txt as numbers, made by CMake
    0};

Predictor::Predictor(const Tokenizer& tokenizer) {
    std::istringstream in(kWords);
    std::string text;
    double count;
    while (in >> text >> count) {
        if (text.size() > 63)
            continue;
        uint64_t ends = 0;
        size_t at = 0;
        for (const auto& piece : tokenizer.segment(text)) {
            at += piece.size();
            ends |= uint64_t{1} << at;
        }
        words_.push_back({text, count, ends});
    }
    std::sort(words_.begin(), words_.end(),
              [](const Word& a, const Word& b) { return a.text < b.text; });
    // Add up every prefix once here, so a key press is a single lookup.
    for (const Word& w : words_)
        for (size_t n = 1; n <= w.text.size(); ++n) {
            Weight& weight = prefixes_[std::string_view(w.text).substr(0, n)];
            weight.total += w.count;
            if (w.ends >> n & 1)
                weight.ending += w.count;
        }
}

double Predictor::boundaryChance(std::string_view prefix) const {
    if (prefix.empty() || prefix.size() > 63)
        return -1;
    const auto it = prefixes_.find(prefix);
    return it == prefixes_.end() ? -1 : it->second.ending / it->second.total;
}

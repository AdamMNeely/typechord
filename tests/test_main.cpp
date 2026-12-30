#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "state.h"

static int failures = 0;
static long checks = 0;

static void fail(const std::string& what) {
    if (++failures <= 25)
        std::printf("FAIL: %s\n", what.c_str());
}

// A macro so that the message is only built when a check fails. There are
// millions of checks, and building every message took most of the test time.
#define check(ok, what) (++checks, (ok) ? void() : fail(what))

static const Tokenizer tokenizer;
static const Predictor predictor(tokenizer);

struct Run {
    std::vector<WordReport> words;
    std::vector<Key> keys; // key in use while each word was typed
};

static WordAccumulator engineFor(Key home, bool bridging = true) {
    EngineOptions o;
    o.home = home;
    o.bridge = bridging;
    return {tokenizer, predictor, o};
}

static Run play(WordAccumulator& e, const std::string& text) {
    Run run;
    Key during = e.key();
    int last = e.lastHeard();
    for (const char c : text) {
        if (!e.buffer().empty())
            during = e.key();
        for (const auto& ev : e.type(c))
            if (ev.kind == SoundEvent::Melody) {
                check(last < 0 || ev.notes[0] % 12 != last % 12, "same note twice in " + text);
                last = ev.notes[0];
            } else if (ev.kind == SoundEvent::Chord) {
                run.words.push_back(e.report());
                run.keys.push_back(during);
            }
    }
    return run;
}

static std::set<int> classes(const std::vector<int>& notes) {
    std::set<int> s;
    for (const int n : notes)
        s.insert(n % 12);
    return s;
}

static void checkWord(const WordReport& r, const std::string& where) {
    const std::string id = where + " '" + r.word + "'";
    check(r.chord.size() >= 3 && r.chord.size() <= 4, id + " chord size");
    check(r.played.size() == r.pieces.size(), id + " one note per piece");
    check(r.solo.size() == r.played.size(), id + " solo size");
    for (size_t i = 0; i < r.played.size(); ++i)
        check(r.played[i] == r.solo[i] || r.played[i] == companionNote(r.solo[i], r.key),
              id + " swapped note is related");
    for (const int n : r.played) {
        check(r.key.contains(n), id + " melody in scale");
        check(n >= kMelodyLow && n <= kMelodyHigh, id + " melody range");
    }
    for (size_t i = 0; i < r.chord.size(); ++i) {
        const int n = r.chord[i];
        check(r.key.contains(n), id + " chord in scale");
        check(n >= kChordLow && n <= kChordHigh, id + " chord range");
        for (size_t j = 0; j < i; ++j)
            check(consonant(n, r.chord[j]) && n != r.chord[j], id + " chord clash");
    }
}

static void testSegmentation() {
    using V = std::vector<std::string>;
    check((tokenizer.segment("attack") == V{"at", "ta", "ck"}), "attack segmentation");
    check((tokenizer.segment("x") == V{"x"}), "x segmentation");
    check((tokenizer.segment("return") == V{"return"}), "return segmentation");
    check(tokenizer.segment("").empty(), "empty segmentation");
}

static void testRepeats(Key home) {
    auto a = engineFor(home, false);
    const auto twice = play(a, "attack attack ").words;
    auto b = engineFor(home, false);
    const auto later = play(b, "Some other words. Then attack? attack! ").words;
    for (const auto& r : {twice[1], later[4], later[5]})
        check(r.word == "attack" && r.pieces == twice[0].pieces && r.solo == twice[0].solo,
              "attack melody repeats in " + home.name());
    check(classes(twice[0].chord) == classes(twice[1].chord), "attack chord repeats");
}

static void testEveryWord(Key home) {
    auto e = engineFor(home, false);
    std::vector<std::string> all = tokenizer.tokens();
    for (const auto& w : predictor.words())
        all.push_back(w.text);
    for (const char* w : {"i", "a", "x", "7", "don't", "well-known", "-", "internationalization"})
        all.push_back(w);
    for (const auto& w : all) {
        const auto r = play(e, w + " ").words.at(0);
        checkWord(r, home.name());
        check(r.pieces == tokenizer.segment(w), w + " live pieces match segmentation");
        const auto question = play(e, w + "?").words.at(0);
        checkWord(question, home.name() + " ?");
        check(question.chord.back() % 12 != home.tonic, home.name() + " " + w + "? unresolved top");
        const auto full = play(e, w + ".").words.at(0);
        checkWord(full, home.name() + " .");
        const Role bass = home.roleOf(full.chord.front() % 12);
        check(bass == Role::Root || bass == Role::Fifth, home.name() + " " + w + ". bass");
    }
}

static void testBridging(Key home) {
    auto e = engineFor(home);
    std::set<int> visited;
    std::vector<std::string> list;
    for (size_t i = 0; i < predictor.words().size(); i += 7)
        list.push_back(predictor.words()[i].text);
    const char* endings[] = {". ", "! ", "? ", "\n", ". ", ".\n"};
    Key expected = home;
    for (size_t i = 0; i + 1 < list.size(); i += 2) {
        const std::string text = list[i] + " " + list[i + 1] + endings[i / 2 % 6];
        const Run run = play(e, text);
        check(run.words.size() == 2, "two words in " + text);
        const auto &first = run.words[0], &last = run.words[1];
        for (const auto& r : run.words) {
            checkWord(r, "bridge " + home.name());
            check(r.key == expected, "no key change mid-sentence: " + text);
            auto inC = engineFor({0, home.scale}, false);
            check(play(inC, r.word + " ").words.at(0).degrees == r.degrees,
                  "degrees do not depend on the key: " + r.word);
        }
        check(first.nextKey == first.key, "no bridge at a plain space");
        if (!(last.nextKey == last.key)) {
            check(last.nextKey.contains(last.played.back()), "pivot shared");
            for (const int n : last.chord)
                check(last.nextKey.contains(n), "cadence chord shared: " + text);
            const int moved =
                std::abs(stepsFromHome(last.nextKey, home) - stepsFromHome(last.key, home));
            check(moved == 1, "moves one fifth");
        }
        expected = last.nextKey;
        check(e.key() == expected, "bridge applied after " + text);
        visited.insert(stepsFromHome(expected, home));
        check(std::abs(stepsFromHome(expected, home)) <= 2, "within 2 steps of home");
    }
    check(visited.size() >= 3, "bridging actually moves around");
}

static void testEndings(Key home) {
    const auto keyAfter = [&](const char* text) {
        auto e = engineFor(home);
        play(e, text);
        return e.key();
    };
    check(!(keyAfter("working. ") == home), "full stop changes the key");
    check(keyAfter("working\n") == keyAfter("working. "), "enter works like a full stop");
    check(keyAfter("working.\n") == keyAfter("working. "), "full stop then enter moves once");
    check(keyAfter("working? ") == home, "question mark stays");
}

static void testDotInsideCode(Key home) {
    for (const char* text : {"foo.bar ", "done!=x ", "e.g "}) {
        auto e = engineFor(home);
        play(e, text);
        check(e.key() == home, std::string("no bridge inside ") + text);
    }
}

static void testGuessesPlayOnce(Key home) {
    for (const char* w : {"in", "ing", "singing", "into", "international", "then", "the", "thz"}) {
        auto e = engineFor(home);
        size_t heard = 0;
        for (const char c : std::string(w) + " ")
            for (const auto& ev : e.type(c))
                heard += ev.kind == SoundEvent::Melody;
        check(heard == e.report().pieces.size(), std::string(w) + " plays each piece once");
    }
}

static void testBackspace(Key home) {
    auto straight = engineFor(home);
    const auto want = play(straight, "singing ").words[0];
    auto edited = engineFor(home);
    play(edited, "singxq");
    edited.backspace();
    edited.backspace();
    const auto got = play(edited, "ing ").words[0];
    check(got.word == "singing" && got.pieces == want.pieces && got.chord == want.chord &&
              got.played == want.played,
          "backspace and retype matches typing straight through");

    auto empty = engineFor(home);
    for (int i = 0; i < 3; ++i)
        empty.backspace();
    check(play(empty, " ").words.empty(), "nothing plays for an empty word");
}

// How well early guesses do, over the word list weighted by frequency.
static void reportGuesses() {
    for (const double threshold : {0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 2.0}) {
        double right = 0, wrong = 0, late = 0, total = 0;
        for (const auto& w : predictor.words()) {
            size_t start = 0;
            for (const auto& p : tokenizer.segment(w.text)) {
                total += w.count;
                bool early = false;
                for (size_t n = 1; n <= p.size() && !early; ++n) {
                    const std::string tail = p.substr(0, n);
                    const bool certain = n == p.size() && !tokenizer.canGrow(tail);
                    const bool guess =
                        certain || (tokenizer.longestMatch(tail) == n &&
                                    predictor.boundaryChance(w.text.substr(0, start + n)) >= threshold);
                    if (guess) {
                        early = true;
                        (n == p.size() ? right : wrong) += w.count;
                    }
                }
                if (!early)
                    late += w.count;
                start += p.size();
            }
        }
        std::printf("guess threshold %.1f: on time %.1f%%, wrong piece %.1f%%, late %.1f%%\n",
                    threshold, 100 * right / total, 100 * wrong / total, 100 * late / total);
    }
}

// Usage: typechord_tests SCALE FIRST_TONIC LAST_TONIC, or "guesses".
// ctest runs one process per part so they can go in parallel.
int main(int argc, char** argv) {
    testSegmentation();
    if (argc == 2 && std::string(argv[1]) == "guesses") {
        reportGuesses();
    } else if (argc == 4 && findScale(argv[1])) {
        for (int tonic = std::stoi(argv[2]); tonic <= std::stoi(argv[3]); ++tonic) {
            const Key home{tonic, findScale(argv[1])};
            testRepeats(home);
            testEveryWord(home);
            testBridging(home);
            testEndings(home);
            testDotInsideCode(home);
            testGuessesPlayOnce(home);
            testBackspace(home);
        }
    } else {
        std::printf("usage: typechord_tests SCALE FIRST_TONIC LAST_TONIC | guesses\n");
        return 2;
    }
    std::printf("%ld checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

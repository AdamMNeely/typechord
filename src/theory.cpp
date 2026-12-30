#include "theory.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

static const std::array<const char*, 12> kNames = {"C",  "C#", "D",  "Eb", "E",  "F",
                                                   "F#", "G",  "Ab", "A",  "Bb", "B"};

const std::vector<Scale>& allScales() {
    static const std::vector<Scale> scales = {
        // Roughly from bright to dark: this is the order the hotkeys step through.
        // Each needs a fifth (7), which cadences rest on.
        {"major-pentatonic", {0, 2, 4, 7, 9}},
        {"major", {0, 2, 4, 5, 7, 9, 11}},
        {"lydian", {0, 2, 4, 6, 7, 9, 11}},
        {"mixolydian", {0, 2, 4, 5, 7, 9, 10}},
        {"egyptian", {0, 2, 5, 7, 10}},
        {"dorian", {0, 2, 3, 5, 7, 9, 10}},
        {"kumoi", {0, 2, 3, 7, 9}},
        {"minor-pentatonic", {0, 3, 5, 7, 10}},
        {"blues", {0, 3, 5, 6, 7, 10}},
        {"minor", {0, 2, 3, 5, 7, 8, 10}},
        {"harmonic-minor", {0, 2, 3, 5, 7, 8, 11}},
        {"hirajoshi", {0, 2, 3, 7, 8}},
        {"insen", {0, 1, 5, 7, 10}},
        {"phrygian", {0, 1, 3, 5, 7, 8, 10}},
        {"spanish", {0, 1, 4, 5, 7, 8, 10}},
    };
    return scales;
}

const Scale* findScale(std::string_view name) {
    for (const auto& s : allScales())
        if (s.name == name)
            return &s;
    return nullptr;
}

bool Key::contains(int midi) const {
    const int step = ((midi - tonic) % 12 + 12) % 12;
    return std::find(scale->steps.begin(), scale->steps.end(), step) != scale->steps.end();
}

Role Key::roleOf(int pitchClass) const {
    switch (((pitchClass - tonic) % 12 + 12) % 12) {
    case 0: return Role::Root;
    case 3:
    case 4: return Role::Third;
    case 7: return Role::Fifth;
    default: return Role::Ext;
    }
}

std::string Key::name() const { return std::string(kNames[tonic]) + " " + scale->name; }

uint32_t hashText(std::string_view text) {
    uint32_t h = 2166136261u; // FNV-1a
    for (const unsigned char c : text)
        h = (h ^ c) * 16777619u;
    // Extra mixing: FNV alone leaves short strings too similar.
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    return h ^ h >> 16;
}

Tone toneFor(std::string_view piece, int vocabRank, const Scale& scale) {
    const uint32_t h = hashText(piece);
    const auto vowels = std::count_if(piece.begin(), piece.end(), [](char c) {
        return std::string_view("aeiou").find(c) != std::string_view::npos;
    });
    const bool vowelHeavy = vowels * 2 >= static_cast<long>(piece.size());
    const bool common = vocabRank >= 0 && vocabRank < 128;

    // Common and vowel-heavy pieces mostly land on the tonic triad; the rest
    // mostly add colour.
    const Key key{0, &scale};
    std::vector<int> triad, others;
    for (int d = 0; d < key.size(); ++d)
        (key.roleOf(key.pitchClass(d)) == Role::Ext ? others : triad).push_back(d);
    const bool useTriad = h % 100 < (vowelHeavy || common ? 75u : 40u);
    const auto& pool = useTriad ? triad : others;
    const int degree = pool[(h >> 8) % pool.size()];

    Tone tone;
    tone.degree = degree;
    tone.role = key.roleOf(key.pitchClass(degree));
    tone.octaveOffset = (h >> 20) % 4 == 0 ? 1 : 0;
    tone.velocity = (vowelHeavy ? 0.82f : 0.70f) + static_cast<float>((h >> 24) % 8) * 0.01f;
    return tone;
}

int melodyCentre(const Key& key) {
    // Seven semitones above the tonic, with the tonic taken from G3..F#4.
    return (key.tonic >= 7 ? 48 : 60) + key.tonic + 7;
}

int melodyNote(const Tone& tone, const Key& key, int previous) {
    int note = key.pitchClass(tone.degree);
    while (note < previous - 6)
        note += 12;
    // An upward octave offset only applies when it keeps the leap within an octave.
    if (tone.octaveOffset > 0 && note < previous)
        note += 12;
    while (note < kMelodyLow)
        note += 12;
    while (note > kMelodyHigh)
        note -= 12;
    return note;
}

bool consonant(int a, int b) {
    const int d = std::abs(a - b) % 12;
    return d != 1 && d != 11 && d != 6;
}

namespace {

bool fits(int pc, const std::vector<int>& chosen) {
    return std::all_of(chosen.begin(), chosen.end(), [&](int c) { return consonant(pc, c); });
}

bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// Nearest allowed pitch class to `pc` that is new and clashes with nothing, or -1.
int snap(int pc, const std::vector<int>& allowed, const std::vector<int>& chosen) {
    int best = -1, bestDistance = 99;
    for (const int a : allowed) {
        const int d = std::abs(a - pc) % 12;
        const int distance = std::min(d, 12 - d);
        if (distance < bestDistance && !has(chosen, a) && fits(a, chosen)) {
            best = a;
            bestDistance = distance;
        }
    }
    return best;
}

// Best placement of the pitch classes in the chord register, or empty if the
// constraints can't be met. `bass` / `top` of -1 mean "anything"; notTop bans
// a pitch class from the top voice.
std::vector<int> voice(const std::vector<int>& pcs, int preferredBass, int bass, int notTop,
                       double centre) {
    std::vector<int> positions;
    for (int n = kChordLow; n <= kChordHigh; ++n)
        if (has(pcs, n % 12))
            positions.push_back(n);
    const int count = std::max<int>(3, static_cast<int>(pcs.size()));

    std::vector<int> best;
    double bestCost = 1e9;
    for (unsigned mask = 0; mask < 1u << positions.size(); ++mask) {
        if (__builtin_popcount(mask) != count)
            continue;
        std::vector<int> notes;
        for (size_t i = 0; i < positions.size(); ++i)
            if (mask >> i & 1)
                notes.push_back(positions[i]);
        if (bass >= 0 && notes.front() % 12 != bass)
            continue;
        if (notTop >= 0 && notes.back() % 12 == notTop)
            continue;
        if (!std::all_of(pcs.begin(), pcs.end(), [&](int pc) {
                return std::any_of(notes.begin(), notes.end(), [&](int n) { return n % 12 == pc; });
            }))
            continue;

        double sum = 0;
        for (const int n : notes)
            sum += n;
        const double mid = sum / count;
        double cost = std::abs(mid - centre) + 0.5 * std::abs(mid - kChordCentre);
        for (size_t i = 1; i < notes.size(); ++i)
            if (notes[i] - notes[i - 1] < 3)
                cost += i == 1 ? 4 : 2; // close seconds are muddy, worst in the bass
        if (notes.front() % 12 != preferredBass)
            cost += 3;
        if (cost < bestCost) {
            bestCost = cost;
            best = notes;
        }
    }
    return best;
}

// Used when the word's own notes don't fit in the chord register above a
// required bass: tries every clean set of allowed notes and keeps the one that
// covers the most, and the most important, of the word's notes.
std::vector<int> closestPlaceable(const std::vector<int>& wanted, const std::vector<int>& allowed,
                                  int bass, int notTop, double centre) {
    std::vector<int> best;
    int bestScore = -1;
    for (unsigned mask = 1; mask < 1u << allowed.size(); ++mask) {
        std::vector<int> pcs;
        bool clean = true;
        for (size_t i = 0; i < allowed.size() && clean; ++i)
            if (mask >> i & 1) {
                clean = fits(allowed[i], pcs);
                pcs.push_back(allowed[i]);
            }
        if (!clean || pcs.size() < 2 || pcs.size() > 4 || (bass >= 0 && !has(pcs, bass)))
            continue;
        int score = 0;
        for (size_t i = 0; i < wanted.size() && i < 8; ++i)
            if (has(pcs, wanted[i]))
                score += 1 << (8 - i);
        if (score <= bestScore)
            continue;
        auto notes = voice(pcs, bass >= 0 ? bass : wanted.front(), bass, notTop, centre);
        if (!notes.empty()) {
            best = notes;
            bestScore = score;
        }
    }
    return best;
}

} // namespace

int companionNote(int note, const Key& key) {
    std::vector<int> scale;
    for (int d = 0; d < key.size(); ++d)
        scale.push_back(key.pitchClass(d));
    int other = snap((note + 7) % 12, scale, {note % 12});
    if (other < 0)
        return note; // the tests check that this never happens
    while (other < note - 6 || other < kMelodyLow)
        other += 12;
    return other > kMelodyHigh ? other - 12 : other;
}

std::vector<int> buildChord(const std::vector<ChordTone>& pieces, const Key& key, const Key& next,
                            Ending ending, double& centre) {
    if (pieces.empty())
        return {};

    std::vector<int> allowed;
    for (int d = 0; d < key.size(); ++d)
        if (ending != Ending::Full || next.contains(key.pitchClass(d)))
            allowed.push_back(key.pitchClass(d));

    // Candidates in priority order, first piece first.
    std::vector<int> wanted{pieces.front().midi % 12};
    if (pieces.size() >= 8) {
        const auto [low, high] = std::minmax_element(
            pieces.begin(), pieces.end(),
            [](const ChordTone& a, const ChordTone& b) { return a.midi < b.midi; });
        wanted.insert(wanted.end(), {high->midi % 12, low->midi % 12, pieces.back().midi % 12});
    } else {
        std::vector<int> rest;
        for (size_t i = 1; i < pieces.size(); ++i)
            rest.push_back(pieces[i].midi % 12);
        std::stable_sort(rest.begin(), rest.end(),
                         [&](int a, int b) { return key.roleOf(a) < key.roleOf(b); });
        wanted.insert(wanted.end(), rest.begin(), rest.end());
    }

    // Bass choices for a full stop: tonic or fifth, whichever the word already has.
    std::vector<int> basses{-1};
    if (ending == Ending::Full) {
        const int tonic = key.tonic, fifth = (key.tonic + 7) % 12;
        basses.clear();
        if (has(wanted, fifth) && !has(wanted, tonic))
            basses = {fifth, tonic};
        else
            basses = {tonic, fifth};
        std::erase_if(basses, [&](int b) { return !has(allowed, b); });
        // Last resort when changing key in a sparse scale: the few shared notes
        // may not fit above either, so rest on any of them.
        basses.push_back(-1);
    }

    for (const int bass : basses) {
        std::vector<int> pcs;
        if (bass >= 0)
            pcs.push_back(bass);
        for (const int pc : wanted) {
            if (pcs.size() == 4)
                break;
            if (has(pcs, pc))
                continue;
            const int use = has(allowed, pc) && fits(pc, pcs) ? pc : snap(pc, allowed, pcs);
            if (use >= 0)
                pcs.push_back(use);
        }
        if (pcs.size() == 1) { // thin chord: add the fifth, or the closest clean tone to it
            const int extra = snap((pcs[0] + 7) % 12, allowed, pcs);
            if (extra >= 0)
                pcs.push_back(extra);
        }
        const int notTop = ending == Ending::Question ? key.tonic : -1;
        auto notes = voice(pcs, pcs.front(), bass, notTop, centre);
        if (notes.empty())
            notes = closestPlaceable(wanted, allowed, bass, notTop, centre);
        if (!notes.empty()) {
            double sum = 0;
            for (const int n : notes)
                sum += n;
            centre = sum / static_cast<double>(notes.size());
            return notes;
        }
    }
    return {}; // the tests check that this never happens
}

int stepsFromHome(const Key& key, const Key& home) {
    const int fifths = ((key.tonic - home.tonic + 12) * 7) % 12; // 7 is its own inverse mod 12
    return fifths > 6 ? fifths - 12 : fifths;
}

Key bridge(const Key& current, const Key& home, int pivot, uint32_t wordHash) {
    const Key up{(current.tonic + 7) % 12, current.scale};
    const Key down{(current.tonic + 5) % 12, current.scale};
    const int steps = stepsFromHome(current, home);
    const bool upFits = up.contains(pivot), downFits = down.contains(pivot);

    if (upFits && downFits) {
        const bool goUp = steps == 0 ? (wordHash & 1) != 0 : steps < 0;
        return goUp ? up : down;
    }
    if (upFits && steps < 2)
        return up;
    if (downFits && steps > -2)
        return down;
    return current;
}

std::string noteName(int midi) {
    return kNames[midi % 12] + std::to_string(midi / 12 - 1);
}

int parseTonic(std::string_view name) {
    if (name.empty() || name.size() > 2)
        return -1;
    static const std::string_view letters = "C D EF G A B";
    const char letter = static_cast<char>(name[0] & ~0x20);
    const auto at = letters.find(letter);
    if (letter < 'A' || letter > 'G' || at == std::string_view::npos)
        return -1;
    int tonic = static_cast<int>(at);
    if (name.size() == 2) {
        if (name[1] == '#')
            ++tonic;
        else if (name[1] == 'b')
            --tonic;
        else
            return -1;
    }
    return (tonic + 12) % 12;
}

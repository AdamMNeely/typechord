#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

enum class Role { Root, Fifth, Third, Ext }; // in chord-filling order

struct Scale {
    std::string name;
    std::vector<int> steps; // semitones above the tonic
};

const std::vector<Scale>& allScales();
const Scale* findScale(std::string_view name);

// A scale placed on a tonic (0 = C .. 11 = B).
struct Key {
    int tonic = 0;
    const Scale* scale = nullptr;

    int size() const { return static_cast<int>(scale->steps.size()); }
    int pitchClass(int degree) const { return (tonic + scale->steps[degree]) % 12; }
    bool contains(int midi) const;
    Role roleOf(int pitchClass) const;
    std::string name() const;
    bool operator==(const Key& o) const { return tonic == o.tonic && scale == o.scale; }
};

// What a piece means musically. Holds no fixed pitches, so it works in any key.
struct Tone {
    int degree;
    Role role;
    int octaveOffset; // 0 or +1
    float velocity;   // 0..1
};

uint32_t hashText(std::string_view text);
Tone toneFor(std::string_view piece, int vocabRank, const Scale& scale);

// Melody range is C4..C6. Every word starts from melodyCentre().
constexpr int kMelodyLow = 60, kMelodyHigh = 84;
constexpr int kChordLow = 48, kChordHigh = 67;
constexpr double kChordCentre = 57.0;
int melodyCentre(const Key& key);
int melodyNote(const Tone& tone, const Key& key, int previous);

// The note a lone piece on `note` would be harmonised with (its fifth, or the
// closest clean scale tone), placed as near to `note` as the range allows.
int companionNote(int note, const Key& key);

// False for semitones and tritones, in any octave.
bool consonant(int a, int b);

enum class Ending { Word, Full, Question };

struct ChordTone {
    int midi; // the piece's melody pitch
};

// Builds the 3-4 note chord for a word, lowest note first. For Ending::Full
// only notes shared with `next` are used. `centre` is the previous chord's
// centre, used to keep the voicing close; it is updated.
std::vector<int> buildChord(const std::vector<ChordTone>& pieces, const Key& key,
                            const Key& next, Ending ending, double& centre);

// The key after a sentence that ended on `pivot`. Moves at most one fifth, and
// only to a key containing the pivot, within 2 steps of home.
Key bridge(const Key& current, const Key& home, int pivot, uint32_t wordHash);
int stepsFromHome(const Key& key, const Key& home); // signed, in fifths

std::string noteName(int midi);
int parseTonic(std::string_view name); // -1 if invalid

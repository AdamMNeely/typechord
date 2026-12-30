#pragma once
#include <string>
#include <vector>

#include "predictor.h"
#include "theory.h"
#include "tokenizer.h"

struct SoundEvent {
    enum Kind { Melody, Chord, Tick } kind;
    std::vector<int> notes;
    float velocity;
    int delayMs;
};

struct EngineOptions {
    Key home;
    bool bridge = true;
    bool keyTick = false;
    double guessThreshold = 0.6; // chosen from the table the "guesses" test prints
};

// Everything known about the last finished word, for logging and tests.
struct WordReport {
    std::string word;
    std::vector<std::string> pieces;
    std::vector<int> degrees;
    std::vector<int> solo;   // melody notes if only this word had been typed
    std::vector<int> played; // melody notes actually heard
    std::vector<int> chord;
    Key key;     // key the word was played in
    Key nextKey; // key after the cadence, if the sentence really ends here
    bool cadence = false;
};

// Turns key presses into sound events. Does no I/O.
class WordAccumulator {
public:
    WordAccumulator(const Tokenizer& tokenizer, const Predictor& predictor, EngineOptions options);

    std::vector<SoundEvent> type(char c); // letters, digits, punctuation, ' ', '\n'
    std::vector<SoundEvent> backspace();
    void reset(); // forget the current word silently
    void forgetReport(); // wipe the last finished word
    void setScale(const Scale* scale); // starts again from the home key

    const std::string& buffer() const { return buffer_; }
    const Key& key() const { return key_; }
    const WordReport& report() const { return report_; } // valid after a word ends
    int lastHeard() const { return heard_; }             // last melody note, or -1

private:
    struct Piece {
        std::string text;
        Tone tone;
        int midi;   // pitch used for the chord
        int played; // solo melody pitch; differs from midi only after a wrong guess
        int playedDegree;
        int heard; // played, or its companion if played would repeat the last note
    };

    void addChar(char c, std::vector<SoundEvent>& out);
    void commit(size_t length, std::vector<SoundEvent>& out);
    int sound(const Tone& tone, std::vector<SoundEvent>& out);
    Tone toneOf(const std::string& piece) const;
    std::vector<SoundEvent> finish(Ending ending, bool enter);
    void clearWord();

    const Tokenizer& tokenizer_;
    const Predictor& predictor_;
    EngineOptions options_;

    std::string buffer_;
    std::vector<Piece> pieces_;
    size_t tailStart_ = 0; // buffer_ from here on is not committed yet
    int tailPlayed_ = -1;  // note already played for the tail by a guess, or -1
    int tailDegree_ = -1;  // and its scale degree
    int previous_;         // last solo pitch, or where the word starts from

    // Context from earlier words only affects these. The word's own melody and
    // chord are worked out as if it had been typed alone.
    int heard_ = -1;          // last melody note heard, in any word
    int heardBeforeWord_ = -1;

    Key key_, pendingKey_;
    int pivot_ = -1;        // set right after a change of key
    int pendingPivot_ = -1;
    double chordCentre_ = kChordCentre;
    WordReport report_;
};

#include "state.h"

#include <cctype>

#include "privacy.h"

constexpr int kStaggerMs = 30;

WordAccumulator::WordAccumulator(const Tokenizer& tokenizer, const Predictor& predictor,
                                 EngineOptions options)
    : tokenizer_(tokenizer), predictor_(predictor), options_(options), key_(options.home),
      pendingKey_(options.home) {
    clearWord();
}

void WordAccumulator::clearWord() {
    wipe(buffer_);
    for (auto& p : pieces_)
        wipe(p.text);
    pieces_.clear();
    tailStart_ = 0;
    tailPlayed_ = -1;
    previous_ = pivot_ >= 0 ? pivot_ : melodyCentre(key_);
    heardBeforeWord_ = heard_;
}

void WordAccumulator::reset() { clearWord(); }

void WordAccumulator::setScale(const Scale* scale) {
    options_.home.scale = scale;
    key_ = pendingKey_ = options_.home;
    pivot_ = pendingPivot_ = -1;
    clearWord();
}

void WordAccumulator::forgetReport() {
    wipe(report_.word);
    for (auto& p : report_.pieces)
        wipe(p);
    report_ = {};
}

Tone WordAccumulator::toneOf(const std::string& piece) const {
    Tone tone = toneFor(piece, tokenizer_.rank(piece), *key_.scale);
    // Same note as the piece before it: step up the scale instead. Compared by
    // degree, not pitch, so a word keeps its shape in every key.
    if (!pieces_.empty() && tone.degree == pieces_.back().playedDegree) {
        tone.degree = (tone.degree + 1) % key_.size();
        tone.role = key_.roleOf(key_.pitchClass(tone.degree));
        tone.octaveOffset = 0;
    }
    return tone;
}

int WordAccumulator::sound(const Tone& tone, std::vector<SoundEvent>& out) {
    const int note = melodyNote(tone, key_, previous_);
    int delay = 0;
    for (const auto& e : out)
        if (e.kind == SoundEvent::Melody)
            delay += kStaggerMs;
    // The same note twice in a row (in any octave) sounds like a stutter, so
    // play its companion instead. The solo melody carries on unchanged.
    heard_ = heard_ >= 0 && heard_ % 12 == note % 12 ? companionNote(note, key_) : note;
    out.push_back({SoundEvent::Melody, {heard_}, tone.velocity, delay});
    return note;
}

void WordAccumulator::commit(size_t length, std::vector<SoundEvent>& out) {
    Piece piece;
    piece.text = buffer_.substr(tailStart_, length);
    piece.tone = toneOf(piece.text);
    piece.midi = melodyNote(piece.tone, key_, previous_);
    // If a guess already played something here, it stands in for this piece.
    const bool guessed = tailPlayed_ >= 0;
    piece.played = guessed ? tailPlayed_ : sound(piece.tone, out);
    piece.playedDegree = guessed ? tailDegree_ : piece.tone.degree;
    piece.heard = heard_; // nothing else has sounded since this piece did
    previous_ = piece.played;
    pieces_.push_back(piece);
    tailStart_ += length;
    tailPlayed_ = -1;
}

void WordAccumulator::addChar(char c, std::vector<SoundEvent>& out) {
    buffer_ += c;
    // Commit every piece that no further typing can change.
    while (tailStart_ < buffer_.size()) {
        const std::string tail = buffer_.substr(tailStart_);
        if (tokenizer_.canGrow(tail))
            break;
        commit(tokenizer_.longestMatch(tail), out);
    }
    // The tail could still grow. Play it now if it probably won't.
    const std::string tail = buffer_.substr(tailStart_);
    if (!tail.empty() && tailPlayed_ < 0 && tokenizer_.longestMatch(tail) == tail.size() &&
        predictor_.boundaryChance(buffer_) >= options_.guessThreshold) {
        const Tone tone = toneOf(tail);
        tailPlayed_ = sound(tone, out);
        tailDegree_ = tone.degree;
    }
}

std::vector<SoundEvent> WordAccumulator::type(char c) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<SoundEvent> out;
    const bool space = c == ' ' || c == '\n';

    // A '.' or '!' only ends a sentence if whitespace follows it. In "foo.bar"
    // or "a != b" the key stays where it was.
    if (space && !(pendingKey_ == key_)) {
        key_ = pendingKey_;
        pivot_ = pendingPivot_;
        clearWord();
    }

    if (std::isalnum(static_cast<unsigned char>(c)) || c == '\'' || c == '-') {
        pendingKey_ = key_;
        if (options_.keyTick)
            out.push_back({SoundEvent::Tick, {}, 0.25f, 0});
        addChar(c, out);
        return out;
    }
    switch (c) {
    case ' ':
    case ',':
    case ';':
    case ':': return finish(Ending::Word, false);
    case '.':
    case '!': return finish(Ending::Full, false);
    case '\n': return finish(Ending::Full, true);
    case '?': return finish(Ending::Question, false);
    default: return finish(Ending::Word, false); // brackets, quotes, operators
    }
}

std::vector<SoundEvent> WordAccumulator::backspace() {
    pendingKey_ = key_;
    std::vector<SoundEvent> out{{SoundEvent::Tick, {}, 0.5f, 0}};
    if (buffer_.empty())
        return out;
    // Replaying the shorter word silently gives exactly the state that typing
    // it directly would have.
    std::string shorter = buffer_.substr(0, buffer_.size() - 1);
    heard_ = heardBeforeWord_;
    clearWord();
    std::vector<SoundEvent> silent;
    for (const char c : shorter)
        addChar(c, silent);
    wipe(shorter);
    return out;
}

std::vector<SoundEvent> WordAccumulator::finish(Ending ending, bool enter) {
    std::vector<SoundEvent> out;
    if (buffer_.empty())
        return out;
    while (tailStart_ < buffer_.size())
        commit(tokenizer_.longestMatch(std::string_view(buffer_).substr(tailStart_)), out);

    const int last = pieces_.back().heard;
    Key next = key_;
    if (ending == Ending::Full && options_.bridge)
        next = bridge(key_, options_.home, last, hashText(buffer_));

    std::vector<ChordTone> tones;
    report_ = {};
    for (const auto& p : pieces_) {
        tones.push_back({p.midi});
        report_.pieces.push_back(p.text);
        report_.degrees.push_back(p.tone.degree);
        report_.solo.push_back(p.played);
        report_.played.push_back(p.heard);
    }
    const auto chord = buildChord(tones, key_, next, ending, chordCentre_);
    out.push_back({SoundEvent::Chord, chord, 0.7f, 0});

    report_.word = buffer_;
    report_.chord = chord;
    report_.key = key_;
    report_.nextKey = next;
    report_.cadence = ending != Ending::Word;

    pivot_ = -1;
    pendingKey_ = next;
    pendingPivot_ = last;
    if (enter && !(next == key_)) { // Enter is its own whitespace
        key_ = next;
        pivot_ = last;
    }
    clearWord();
    return out;
}

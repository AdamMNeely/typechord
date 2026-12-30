#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "state.h"

constexpr int kSampleRate = 48000;

// The first of each is the default.
enum class Instrument {
    Pluck, Bell, MusicBox, Organ, Flute, Chip, Marimba, Kalimba, Guitar, Harpsichord, Strings,
    Choir, Brass, Glass
};
enum class Effect {
    None, Echo, Reverb, Chorus, Tremolo, Cathedral, Phaser, Spin, Underwater, Lofi, Fuzz
};
constexpr int kInstruments = 14, kEffects = 11;
extern const std::array<const char*, kInstruments> kInstrumentNames;
extern const std::array<const char*, kEffects> kEffectNames;

// Two-voice synth: melody and chord. render() never allocates or locks, so it
// is safe in an audio callback. One thread may call the other functions while
// another calls render().
class Synth {
public:
    Synth(float melodyVolume, float chordVolume);
    void play(const SoundEvent& event);
    void render(float* stereo, int frames);

    // Applies to notes started from now on.
    void setInstrument(Instrument i) { instrument_ = i; }
    void setEffect(Effect e) { effect_ = e; }
    Instrument instrument() const { return instrument_; }
    Effect effect() const { return effect_; }

private:
    enum class Sound : uint8_t { Melody, Chord, ReleaseChords, Tick };
    struct Command {
        Sound sound;
        Instrument instrument;
        float frequency;
        float velocity;
        int delay; // samples
    };
    struct Voice {
        Sound sound = Sound::Melody;
        Instrument instrument = Instrument::Pluck;
        double phase = 0, phase2 = 0;
        float frequency = 0, velocity = 0, pan = 0.5f;
        float level = 0;      // envelope
        float sustain = 0;    // level the decay heads for; fades slowly for melody
        float brightness = 0; // decays separately, for tones that start bright
        int age = 0;          // samples since the start
        float low1 = 0, low2 = 0;         // low-pass filter memory
        std::array<float, 8> partials{};  // strength of each harmonic, for the choir
        enum { Off, Attack, Decay, Release } stage = Off;
    };
    // Envelope and tone settings, converted to per-sample steps.
    struct Shape {
        float attack, decay, sustain, ring, release, bright, gain;
        int hold; // samples before release starts, 0 = until the next note
    };

    bool push(const Command& command);
    void start(const Command& command);
    float sample(Voice& voice) const;
    const Shape& shapeOf(const Voice& v) const;
    void applyEffect(float& left, float& right);
    float delayed(int channel, float samplesAgo) const;

    std::array<Command, 256> queue_{};
    std::atomic<unsigned> head_{0}, tail_{0};
    std::atomic<Instrument> instrument_{Instrument::Pluck};
    std::atomic<Effect> effect_{Effect::None};

    // Everything below belongs to the render thread.
    std::array<std::array<Shape, 2>, kInstruments> shapes_; // [instrument][is chord]
    std::array<Command, 64> waiting_{};                     // delayed notes
    int waitingCount_ = 0;
    std::array<Voice, 24> voices_; // first half melody, second half chords
    float tickLevel_ = 0, tickPhase_ = 0;
    float melodyVolume_, chordVolume_;

    Effect running_ = Effect::None;
    static constexpr int kDelaySize = 1 << 15; // 0.68 s
    std::array<std::vector<float>, 2> delay_;  // echo and chorus, one per side
    int delayAt_ = 0;
    double wobble_ = 0; // slow phase for the moving effects
    struct Comb {
        std::vector<float> line;
        size_t at = 0;
        float dull = 0;
    };
    std::array<std::array<Comb, 4>, 2> combs_;     // reverb
    std::array<std::array<Comb, 8>, 2> bigCombs_;  // cathedral
    std::array<std::array<Comb, 2>, 2> allpasses_; // both
    std::array<std::array<float, 8>, 2> memory_{}; // small filters, per side
    std::array<float, 2> held_{};                  // lofi: the sample being repeated
    int holdCount_ = 0;

    template <size_t N>
    float reverberate(std::array<Comb, N>& combs, int side, float in, float feedback, float dull);
    void clearEffects();
};

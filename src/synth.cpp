#include "synth.h"

#include <algorithm>
#include <cmath>
#include <numbers>

const std::array<const char*, kInstruments> kInstrumentNames = {
    "pluck",   "bell",   "music-box",   "organ",   "flute", "chip",  "marimba",
    "kalimba", "guitar", "harpsichord", "strings", "choir", "brass", "glass"};
const std::array<const char*, kEffects> kEffectNames = {
    "none",   "echo", "reverb",     "chorus", "tremolo", "cathedral",
    "phaser", "spin", "underwater", "lofi",   "fuzz"};

namespace {

// Times in seconds; `sustain` is a level. A melody note rings until the next
// one starts. If none comes, it fades to about 5% of its sustain level over
// `ring` seconds. Chords let go after `hold`.
struct Settings {
    float attack, decay, sustain, ring, release, hold;
    float bright; // how long the bright start lasts
    float gain;   // evens out loudness between instruments
};
constexpr Settings kSettings[kInstruments][2] = {
    // melody, chord
    {{0.005f, 0.120f, 0.45f, 5.0f, 0.080f, 0, 0.10f, 0.32f},
     {0.020f, 0.250f, 0.50f, 0, 0.450f, 1.1f, 0.35f, 0.15f}}, // pluck
    {{0.002f, 0.500f, 0.35f, 4.0f, 0.150f, 0, 0.60f, 0.180f},
     {0.004f, 0.700f, 0.35f, 0, 0.700f, 1.2f, 0.80f, 0.090f}}, // bell
    {{0.001f, 0.350f, 0.15f, 2.5f, 0.200f, 0, 0.12f, 0.230f},
     {0.002f, 0.500f, 0.25f, 0, 0.600f, 1.0f, 0.20f, 0.135f}}, // music box
    {{0.015f, 0.100f, 0.80f, 8.0f, 0.070f, 0, 1.0f, 0.250f},
     {0.040f, 0.100f, 0.80f, 0, 0.250f, 1.1f, 1.0f, 0.135f}}, // organ
    {{0.045f, 0.200f, 0.75f, 6.0f, 0.100f, 0, 1.0f, 0.195f},
     {0.120f, 0.300f, 0.75f, 0, 0.500f, 1.1f, 1.0f, 0.110f}}, // flute
    {{0.002f, 0.090f, 0.35f, 3.0f, 0.040f, 0, 1.0f, 0.290f},
     {0.004f, 0.200f, 0.40f, 0, 0.150f, 0.9f, 1.0f, 0.150f}}, // chip
    {{0.002f, 0.300f, 0.08f, 1.2f, 0.150f, 0, 0.06f, 0.225f},
     {0.003f, 0.450f, 0.10f, 0, 0.300f, 0.9f, 0.08f, 0.155f}}, // marimba
    {{0.001f, 0.450f, 0.20f, 2.5f, 0.200f, 0, 0.09f, 0.180f},
     {0.002f, 0.600f, 0.25f, 0, 0.500f, 1.1f, 0.12f, 0.130f}}, // kalimba
    {{0.002f, 0.500f, 0.35f, 3.5f, 0.090f, 0, 0.70f, 0.155f},
     {0.004f, 0.700f, 0.35f, 0, 0.400f, 1.2f, 0.90f, 0.105f}}, // guitar
    {{0.001f, 0.400f, 0.35f, 3.0f, 0.060f, 0, 0.80f, 0.175f},
     {0.002f, 0.600f, 0.35f, 0, 0.200f, 1.1f, 1.00f, 0.110f}}, // harpsichord
    {{0.050f, 0.200f, 0.80f, 7.0f, 0.180f, 0, 1.0f, 0.320f},
     {0.160f, 0.300f, 0.80f, 0, 0.650f, 1.2f, 1.0f, 0.180f}}, // strings
    {{0.055f, 0.200f, 0.80f, 7.0f, 0.200f, 0, 1.0f, 0.155f},
     {0.150f, 0.300f, 0.80f, 0, 0.650f, 1.2f, 1.0f, 0.085f}}, // choir
    {{0.030f, 0.180f, 0.65f, 5.0f, 0.090f, 0, 1.0f, 0.265f},
     {0.070f, 0.250f, 0.65f, 0, 0.300f, 1.0f, 1.0f, 0.150f}}, // brass
    {{0.025f, 0.600f, 0.50f, 6.0f, 0.350f, 0, 1.50f, 0.160f},
     {0.060f, 0.800f, 0.50f, 0, 0.900f, 1.2f, 1.50f, 0.115f}}, // glass
};
// Evens out loudness between effects, in the order of the Effect list.
constexpr float kEffectGain[kEffects] = {1,    1,     1,     1,    1,    1.1f,
                                         1.6f, 0.87f, 1.55f, 1.0f, 0.19f};
constexpr float kTickSeconds = 0.012f;
constexpr int kEchoSamples = kSampleRate * 32 / 100;
constexpr float kTiny = 1e-15f; // keeps fading echoes out of slow denormal maths

// Per-sample factor that falls to about 5% over `seconds`.
float fall(float seconds) { return std::exp(-3.0f / (seconds * kSampleRate)); }

float sine(double phase) {
    return static_cast<float>(std::sin(phase * 2.0 * std::numbers::pi));
}

void advance(double& phase, double step) {
    phase += step;
    phase -= std::floor(phase);
}

// Sawtooth with its sharp edge smoothed (polyBLEP), which avoids most of the
// harsh aliasing a plain one would have.
float saw(double phase, double step) {
    double out = 2 * phase - 1;
    if (phase < step) {
        const double t = phase / step;
        out -= 2 * t - t * t - 1;
    } else if (phase > 1 - step) {
        const double t = (phase - 1) / step;
        out -= t * t + 2 * t + 1;
    }
    return static_cast<float>(out);
}

// How far a one-pole low-pass filter moves per sample for a cutoff in Hz.
float cutoff(float hz) { return std::min(0.9f, 6.2832f * hz / kSampleRate); }

// Two low-pass filters in a row.
float soften(float in, float amount, float& low1, float& low2) {
    low1 += (in - low1) * amount;
    low2 += (low1 - low2) * amount;
    return low2;
}

} // namespace

Synth::Synth(float melodyVolume, float chordVolume)
    : melodyVolume_(melodyVolume), chordVolume_(chordVolume) {
    for (int i = 0; i < kInstruments; ++i)
        for (int chord = 0; chord < 2; ++chord) {
            const Settings& s = kSettings[i][chord];
            shapes_[i][chord] = {1.0f / (s.attack * kSampleRate),
                                 fall(s.decay),
                                 s.sustain,
                                 s.ring > 0 ? fall(s.ring) : 1.0f,
                                 fall(s.release),
                                 fall(s.bright),
                                 s.gain,
                                 static_cast<int>(s.hold * kSampleRate)};
        }
    // Unrelated lengths, slightly different per side, so the reverb sounds
    // smooth and wide rather than like separate echoes.
    static constexpr int comb[] = {1687, 1601, 2053, 2251}, allpass[] = {347, 113};
    static constexpr int bigComb[] = {2917, 3163, 3413, 3697, 3989, 4241, 4513, 4793};
    for (int side = 0; side < 2; ++side) {
        delay_[side].assign(kDelaySize, 0);
        for (int i = 0; i < 4; ++i)
            combs_[side][i].line.assign(comb[i] + side * 37, 0);
        for (int i = 0; i < 8; ++i)
            bigCombs_[side][i].line.assign(bigComb[i] + side * 41, 0);
        for (int i = 0; i < 2; ++i)
            allpasses_[side][i].line.assign(allpass[i] + side * 37, 0);
    }
}

bool Synth::push(const Command& command) {
    const unsigned head = head_.load(std::memory_order_relaxed);
    if (head - tail_.load(std::memory_order_acquire) == queue_.size())
        return false; // full: dropping a note beats blocking the typist
    queue_[head % queue_.size()] = command;
    head_.store(head + 1, std::memory_order_release);
    return true;
}

void Synth::play(const SoundEvent& event) {
    const int delay = event.delayMs * kSampleRate / 1000;
    if (event.kind == SoundEvent::Tick) {
        push({Sound::Tick, instrument_, 0, event.velocity, delay});
        return;
    }
    const bool chord = event.kind == SoundEvent::Chord;
    if (chord)
        push({Sound::ReleaseChords, instrument_, 0, 0, delay});
    for (const int note : event.notes) {
        const float frequency = 440.0f * std::exp2((static_cast<float>(note) - 69.0f) / 12.0f);
        push({chord ? Sound::Chord : Sound::Melody, instrument_, frequency, event.velocity, delay});
    }
}

const Synth::Shape& Synth::shapeOf(const Voice& v) const {
    return shapes_[static_cast<size_t>(v.instrument)][v.sound == Sound::Chord];
}

void Synth::start(const Command& command) {
    const size_t half = voices_.size() / 2;
    if (command.sound == Sound::Tick) {
        tickLevel_ = command.velocity;
        tickPhase_ = 0;
        return;
    }
    if (command.sound == Sound::ReleaseChords) {
        for (size_t i = half; i < voices_.size(); ++i)
            if (voices_[i].stage != Voice::Off)
                voices_[i].stage = Voice::Release;
        return;
    }
    if (command.sound == Sound::Melody)
        for (size_t i = 0; i < half; ++i)
            if (voices_[i].stage != Voice::Off)
                voices_[i].stage = Voice::Release;
    // Take the quietest voice of the right half: a silent one if there is any.
    const auto first = voices_.begin() + (command.sound == Sound::Chord ? half : 0);
    Voice& v = *std::min_element(first, first + half, [](const Voice& a, const Voice& b) {
        return (a.stage == Voice::Off ? 0 : a.level) < (b.stage == Voice::Off ? 0 : b.level);
    });
    if (v.stage == Voice::Off) {
        v.phase = v.phase2 = 0;
        v.level = v.low1 = v.low2 = 0;
    } // otherwise continue from the current level and phase, which avoids a click
    v.sound = command.sound;
    v.instrument = command.instrument;
    v.frequency = command.frequency;
    v.velocity = command.velocity;
    v.brightness = 1;
    v.sustain = shapeOf(v).sustain;
    v.age = 0;
    v.stage = Voice::Attack;
    if (v.instrument == Instrument::Choir) {
        // An "ah": harmonics near these two mouth resonances are strongest.
        float total = 0;
        for (size_t k = 0; k < v.partials.size(); ++k) {
            const float hz = v.frequency * static_cast<float>(k + 1);
            const float a = (hz - 750) / 260, b = (hz - 1200) / 320;
            v.partials[k] = std::exp(-a * a) + 0.6f * std::exp(-b * b) +
                            0.35f / static_cast<float>((k + 1) * (k + 1));
            total += v.partials[k] * v.partials[k];
        }
        for (float& p : v.partials) // same loudness at any pitch
            p /= std::sqrt(total);
    }
    // Low notes slightly left, high notes slightly right.
    v.pan = std::clamp(0.5f + 0.12f * std::log2(command.frequency / 330.0f), 0.3f, 0.7f);
}

float Synth::sample(Voice& v) const {
    const bool chord = v.sound == Sound::Chord;
    const Shape& shape = shapeOf(v);

    switch (v.stage) {
    case Voice::Attack:
        v.level += shape.attack;
        if (v.level >= 1) {
            v.level = 1;
            v.stage = Voice::Decay;
        }
        break;
    case Voice::Decay:
        v.sustain *= shape.ring;
        v.level = v.sustain + (v.level - v.sustain) * shape.decay;
        if (v.level < 0.0005f)
            v.stage = Voice::Off;
        break;
    case Voice::Release:
        v.level *= shape.release;
        if (v.level < 0.0005f) {
            v.stage = Voice::Off;
            v.level = 0;
        }
        break;
    case Voice::Off: return 0;
    }
    ++v.age;
    if (shape.hold > 0 && v.age > shape.hold && v.stage != Voice::Off)
        v.stage = Voice::Release;
    v.brightness *= shape.bright;

    double step = v.frequency / kSampleRate;
    float out = 0;
    switch (v.instrument) {
    case Instrument::Pluck:
        advance(v.phase, step);
        if (chord) {
            // Two slightly detuned sines, phase-modulated while the note is young.
            advance(v.phase2, step * 1.003);
            const float mod = sine(v.phase) * (0.05f + 0.13f * v.brightness);
            out = 0.6f * sine(v.phase + mod) + 0.4f * sine(v.phase2);
        } else {
            const float triangle = 4.0f * std::abs(static_cast<float>(v.phase) - 0.5f) - 1.0f;
            out = 0.6f * sine(v.phase) + 0.4f * triangle +
                  0.25f * v.brightness * sine(v.phase * 3.0);
        }
        break;
    case Instrument::Bell: // the second sine is out of tune on purpose: metal
        advance(v.phase, step);
        advance(v.phase2, step * (chord ? 2.0 : 3.5));
        out = sine(v.phase + sine(v.phase2) * v.brightness * (chord ? 0.14f : 0.28f));
        break;
    case Instrument::MusicBox:
        advance(v.phase, step);
        out = sine(v.phase) + 0.35f * v.brightness * sine(v.phase * 4.0) +
              0.15f * v.brightness * sine(v.phase * 9.0);
        break;
    case Instrument::Organ:
        advance(v.phase, step);
        out = 0.55f * sine(v.phase) + 0.28f * sine(v.phase * 2.0) + 0.17f * sine(v.phase * 3.0) +
              0.08f * sine(v.phase * 4.0);
        break;
    case Instrument::Flute: { // the wavering fades in, as a player would do it
        const float seconds = static_cast<float>(v.age) / kSampleRate;
        step *= 1.0 + 0.004 * std::min(1.0f, seconds / 0.5f) * sine(seconds * 5.2);
        advance(v.phase, step);
        out = 0.85f * sine(v.phase) + 0.16f * sine(v.phase * 2.0) + 0.05f * sine(v.phase * 3.0);
        break;
    }
    case Instrument::Chip: // square wave from its first few harmonics, so it never aliases
        advance(v.phase, step);
        for (int k = 1; k <= 9; k += 2)
            out += sine(v.phase * k) / static_cast<float>(k);
        out *= 0.8f;
        break;
    case Instrument::Marimba:
        advance(v.phase, step);
        out = sine(v.phase) + 0.45f * v.brightness * sine(v.phase * 4.0);
        break;
    case Instrument::Kalimba: // a metal tine: the overtone is far out of tune
        advance(v.phase, step);
        advance(v.phase2, step * 5.4);
        out = sine(v.phase) + 0.08f * sine(v.phase * 2.0) +
              0.35f * v.brightness * sine(v.phase2);
        break;
    case Instrument::Guitar: { // high harmonics die away first, as on a string
        advance(v.phase, step);
        const float keep = 0.30f + 0.60f * v.brightness;
        float strength = 1;
        for (int k = 1; k <= 8; ++k) {
            out += sine(v.phase * k) * strength / static_cast<float>(k);
            strength *= keep;
        }
        break;
    }
    case Instrument::Harpsichord: // a narrow pulse, made from two saws
        advance(v.phase, step);
        advance(v.phase2, step);
        out = saw(v.phase, step) - saw(std::fmod(v.phase + 0.18, 1.0), step);
        out = soften(out, cutoff(1800 + 5000 * v.brightness), v.low1, v.low2);
        break;
    case Instrument::Strings: { // two players, slightly out of tune
        const float seconds = static_cast<float>(v.age) / kSampleRate;
        step *= 1.0 + 0.003 * std::min(1.0f, seconds / 0.6f) * sine(seconds * 5.6);
        advance(v.phase, step);
        advance(v.phase2, step * 1.005);
        out = 0.5f * (saw(v.phase, step) + saw(v.phase2, step));
        out = soften(out, cutoff(500 + 2.5f * v.frequency), v.low1, v.low2);
        break;
    }
    case Instrument::Choir: {
        const float seconds = static_cast<float>(v.age) / kSampleRate;
        step *= 1.0 + 0.006 * std::min(1.0f, seconds / 0.7f) * sine(seconds * 4.8);
        advance(v.phase, step);
        for (size_t k = 0; k < v.partials.size(); ++k)
            out += v.partials[k] * sine(v.phase * static_cast<double>(k + 1));
        break;
    }
    case Instrument::Brass: // louder means brighter, which is what makes it brassy
        advance(v.phase, step);
        out = soften(saw(v.phase, step), cutoff(200 + 4.5f * v.frequency * v.level * v.level),
                     v.low1, v.low2);
        break;
    case Instrument::Glass:
        advance(v.phase, step);
        advance(v.phase2, step * 2.756);
        out = 0.9f * sine(v.phase) + 0.22f * v.brightness * sine(v.phase2) +
              0.10f * sine(v.phase * 2.0);
        break;
    }
    return out * v.level * v.velocity * shape.gain;
}

float Synth::delayed(int channel, float samplesAgo) const {
    const int whole = static_cast<int>(samplesAgo);
    const float part = samplesAgo - static_cast<float>(whole);
    const auto& line = delay_[channel];
    const float a = line[(delayAt_ - whole) & (kDelaySize - 1)];
    const float b = line[(delayAt_ - whole - 1) & (kDelaySize - 1)];
    return a + (b - a) * part;
}

template <size_t N>
float Synth::reverberate(std::array<Comb, N>& combs, int side, float in, float feedback,
                         float dull) {
    float wet = 0;
    for (Comb& c : combs) {
        float& slot = c.line[c.at];
        wet += slot;
        c.dull = slot * (1 - dull) + c.dull * dull; // high notes die away faster
        slot = in + kTiny + c.dull * feedback;
        c.at = (c.at + 1) % c.line.size();
    }
    wet /= static_cast<float>(N);
    for (Comb& c : allpasses_[side]) {
        float& slot = c.line[c.at];
        const float old = slot;
        slot = wet + old * 0.5f;
        wet = old - slot * 0.5f;
        c.at = (c.at + 1) % c.line.size();
    }
    return wet;
}

// Without this, echoes left over from an earlier use would come back.
void Synth::clearEffects() {
    const auto clear = [](auto& combs) {
        for (Comb& c : combs) {
            std::fill(c.line.begin(), c.line.end(), 0.0f);
            c.dull = 0;
        }
    };
    for (int side = 0; side < 2; ++side) {
        std::fill(delay_[side].begin(), delay_[side].end(), 0.0f);
        clear(combs_[side]);
        clear(bigCombs_[side]);
        clear(allpasses_[side]);
        memory_[side].fill(0);
        held_[side] = 0;
    }
}

void Synth::applyEffect(float& left, float& right) {
    switch (running_) {
    case Effect::None: return;
    case Effect::Echo: {
        const float fromLeft = delayed(0, kEchoSamples), fromRight = delayed(1, kEchoSamples);
        delayAt_ = (delayAt_ + 1) & (kDelaySize - 1);
        // Each repeat swaps sides.
        delay_[0][delayAt_] = left + 0.42f * fromRight + kTiny;
        delay_[1][delayAt_] = 0.42f * fromLeft + 0.3f * right + kTiny;
        left += 0.45f * fromLeft;
        right += 0.45f * fromRight;
        return;
    }
    case Effect::Reverb:
        left = 0.8f * left + 0.55f * reverberate(combs_[0], 0, left, 0.86f, 0.3f);
        right = 0.8f * right + 0.55f * reverberate(combs_[1], 1, right, 0.86f, 0.3f);
        return;
    case Effect::Cathedral:
        left = 0.6f * left + 0.9f * reverberate(bigCombs_[0], 0, left, 0.90f, 0.45f);
        right = 0.6f * right + 0.9f * reverberate(bigCombs_[1], 1, right, 0.90f, 0.45f);
        return;
    case Effect::Phaser: {
        advance(wobble_, 0.35 / kSampleRate);
        const float w = 3.1416f * (900 + 700 * sine(wobble_)) / kSampleRate;
        const float a = (1 - w) / (1 + w);
        float* const sides[] = {&left, &right};
        for (int side = 0; side < 2; ++side) {
            auto& m = memory_[side];
            float x = *sides[side] + 0.45f * m[4] + kTiny;
            for (int stage = 0; stage < 4; ++stage) {
                const float y = m[stage] - a * x;
                m[stage] = x + a * y;
                x = y;
            }
            m[4] = x;
            *sides[side] = 0.65f * (*sides[side] + x);
        }
        return;
    }
    case Effect::Spin: { // circles from ear to ear
        advance(wobble_, 0.5 / kSampleRate);
        const float middle = 0.5f * (left + right), place = 0.85f * sine(wobble_);
        left = middle * std::sqrt(1 - place) * 1.2f;
        right = middle * std::sqrt(1 + place) * 1.2f;
        return;
    }
    case Effect::Underwater: {
        advance(wobble_, 0.45 / kSampleRate);
        delayAt_ = (delayAt_ + 1) & (kDelaySize - 1);
        delay_[0][delayAt_] = left;
        delay_[1][delayAt_] = right;
        const float amount = cutoff(650 + 300 * sine(wobble_ * 1.0));
        left = soften(delayed(0, 500 + 260 * sine(wobble_)), amount, memory_[0][0], memory_[0][1]);
        right = soften(delayed(1, 500 + 260 * sine(wobble_ + 0.3)), amount, memory_[1][0],
                       memory_[1][1]);
        return;
    }
    case Effect::Lofi: { // fewer samples and coarser steps, like an old sampler
        if (++holdCount_ >= 7) {
            holdCount_ = 0;
            held_[0] = std::round(left * 90) / 90;
            held_[1] = std::round(right * 90) / 90;
        }
        const float amount = cutoff(3200);
        left = soften(held_[0], amount, memory_[0][0], memory_[0][1]);
        right = soften(held_[1], amount, memory_[1][0], memory_[1][1]);
        return;
    }
    case Effect::Fuzz: {
        const float amount = cutoff(3500);
        left = soften(std::tanh(left * 9), amount, memory_[0][0], memory_[0][1]);
        right = soften(std::tanh(right * 9), amount, memory_[1][0], memory_[1][1]);
        return;
    }
    case Effect::Chorus: {
        advance(wobble_, 0.7 / kSampleRate);
        delayAt_ = (delayAt_ + 1) & (kDelaySize - 1);
        delay_[0][delayAt_] = left;
        delay_[1][delayAt_] = right;
        const float a = delayed(0, 620.0f + 210.0f * sine(wobble_));
        const float b = delayed(1, 620.0f + 210.0f * sine(wobble_ + 0.25));
        left = 0.75f * left + 0.65f * a;
        right = 0.75f * right + 0.65f * b;
        return;
    }
    case Effect::Tremolo:
        advance(wobble_, 5.0 / kSampleRate);
        const float level = 0.90f + 0.42f * sine(wobble_);
        left *= level;
        right *= level;
        return;
    }
}

void Synth::render(float* stereo, int frames) {
    static const float tickFall = fall(kTickSeconds);
    const auto fire = [this](const Command& c) {
        if (c.delay > 0 && waitingCount_ < static_cast<int>(waiting_.size()))
            waiting_[waitingCount_++] = c;
        else
            start(c);
    };
    unsigned tail = tail_.load(std::memory_order_relaxed);
    const unsigned head = head_.load(std::memory_order_acquire);
    for (; tail != head; ++tail) {
        Command& command = queue_[tail % queue_.size()];
        fire(command);
        command = {}; // keep no record of what was played
    }
    tail_.store(tail, std::memory_order_release);

    if (const Effect wanted = effect_; wanted != running_) {
        running_ = wanted;
        clearEffects();
    }
    const float effectGain = kEffectGain[static_cast<size_t>(running_)];

    for (int i = 0; i < frames; ++i) {
        for (int w = 0; w < waitingCount_;) {
            if (--waiting_[w].delay <= 0) {
                start(waiting_[w]);
                waiting_[w] = waiting_[--waitingCount_];
            } else {
                ++w;
            }
        }
        float left = 0, right = 0;
        for (Voice& v : voices_) {
            if (v.stage == Voice::Off)
                continue;
            const float s = sample(v) * (v.sound == Sound::Chord ? chordVolume_ : melodyVolume_);
            left += s * (1 - v.pan) * 2;
            right += s * v.pan * 2;
        }
        if (tickLevel_ > 0.0005f) { // short, low, falling knock
            tickPhase_ += (90.0f + 160.0f * tickLevel_) / kSampleRate;
            const float s = sine(tickPhase_) * tickLevel_ * 0.25f;
            left += s;
            right += s;
            tickLevel_ *= tickFall;
        }
        applyEffect(left, right);
        stereo[2 * i] = std::tanh(left * effectGain);
        stereo[2 * i + 1] = std::tanh(right * effectGain);
    }
}

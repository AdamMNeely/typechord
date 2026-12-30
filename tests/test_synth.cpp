#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "synth.h"

static int failures = 0;

static void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

struct Level {
    float peak = 0, rms = 0;
    bool finite = true;
};

static Level run(Synth& synth, double seconds) {
    Level level;
    double sum = 0;
    long count = 0;
    std::vector<float> block(2 * 480);
    for (int i = 0; i < seconds * 100; ++i) {
        synth.render(block.data(), 480);
        for (const float s : block) {
            level.finite &= std::isfinite(s);
            level.peak = std::max(level.peak, std::abs(s));
            sum += s * s;
            ++count;
        }
    }
    level.rms = static_cast<float>(std::sqrt(sum / static_cast<double>(count)));
    return level;
}

enum Part { Both, MelodyOnly, ChordOnly };

static void typeSome(Synth& synth, Level& total, Part part = Both) {
    const int melody[] = {72, 76, 67, 84, 60, 74, 79, 69};
    for (int i = 0; i < 16; ++i) {
        if (part != ChordOnly)
            synth.play({SoundEvent::Melody, {melody[i % 8]}, 0.85f, 0});
        if (i % 3 == 2 && part != MelodyOnly)
            synth.play({SoundEvent::Chord, {48, 55, 60, 64}, 0.7f, 0});
        const Level l = run(synth, 0.15);
        total.peak = std::max(total.peak, l.peak);
        total.finite &= l.finite;
        total.rms += l.rms * l.rms / 16;
    }
}

static float loudness(int instrument, int effect, Part part) {
    Synth synth(1, 1);
    synth.setInstrument(static_cast<Instrument>(instrument));
    synth.setEffect(static_cast<Effect>(effect));
    Level level;
    typeSome(synth, level, part);
    return std::sqrt(level.rms);
}

static void testInstrument(int i) {
    const std::string instrument = kInstrumentNames[i];
    // Separately, so a quiet melody can't hide behind loud chords.
    const float melody = loudness(i, 0, MelodyOnly) / loudness(0, 0, MelodyOnly);
    const float chord = loudness(i, 0, ChordOnly) / loudness(0, 0, ChordOnly);
    std::printf("%s: melody %.2f, chords %.2f of default\n", instrument.c_str(), melody, chord);
    check(melody > 0.75f && melody < 1.3f, instrument + " melody level");
    check(chord > 0.75f && chord < 1.3f, instrument + " chord level");

    const float reference = loudness(0, 0, Both);
    for (int e = 0; e < kEffects; ++e) {
        const std::string name = instrument + " + " + kEffectNames[e];
        Synth synth(1, 1);
        synth.setInstrument(static_cast<Instrument>(i));
        synth.setEffect(static_cast<Effect>(e));
        Level level;
        typeSome(synth, level);
        const float ratio = std::sqrt(level.rms) / reference;
        std::printf("  %-24s peak %.2f  loudness %.2f\n", name.c_str(), level.peak, ratio);
        check(level.finite, name + " is finite");
        check(level.peak < 0.85f, name + " has headroom");
        check(ratio > 0.7f && ratio < 1.45f, name + " is about as loud as the default");
        run(synth, 25);
        const Level end = run(synth, 0.5);
        check(end.finite && end.peak < 0.001f, name + " dies away");
    }
}

// Changing sound while notes are ringing.
static void testSwitching() {
    Synth synth(1, 1);
    Level level;
    for (int i = 0; i < kInstruments * kEffects; ++i) {
        synth.setInstrument(static_cast<Instrument>(i % kInstruments));
        synth.setEffect(static_cast<Effect>(i % kEffects));
        typeSome(synth, level);
    }
    check(level.finite && level.peak < 0.95f, "switching while playing");
}

// Usage: typechord_synth_tests INSTRUMENT, or "switching". ctest runs them in
// parallel.
int main(int argc, char** argv) {
    const auto began = std::chrono::steady_clock::now();
    const std::string part = argc == 2 ? argv[1] : "";
    const auto it = std::find(kInstrumentNames.begin(), kInstrumentNames.end(), part);
    if (part == "switching") {
        testSwitching();
    } else if (it != kInstrumentNames.end()) {
        testInstrument(static_cast<int>(it - kInstrumentNames.begin()));
    } else {
        std::printf("usage: typechord_synth_tests INSTRUMENT | switching\n");
        return 2;
    }
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
    std::printf("%d failures, %.1f s\n", failures, took.count());
    return failures ? 1 : 0;
}

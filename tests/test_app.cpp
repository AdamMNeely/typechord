#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "app.h"
#include "paths.h"
#include "presets.h"
#include "privacy.h"

static int failures = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

static bool holds(int slot, Instrument i, Effect e, const char* scale) {
    const auto p = loadPreset(slot);
    return p && p->instrument == i && p->effect == e && p->scale->name == scale;
}

static void testPresets() {
    check(!loadPreset(1), "empty at first");
    check(savePreset(2, {Instrument::Glass, Effect::Cathedral, findScale("hirajoshi")}), "save 2");
    check(savePreset(3, {Instrument::Chip, Effect::None, findScale("blues")}), "save 3");
    check(holds(2, Instrument::Glass, Effect::Cathedral, "hirajoshi"), "load 2");
    check(holds(3, Instrument::Chip, Effect::None, "blues"), "load 3");
    check(!loadPreset(1), "1 is still empty");
    check(savePreset(2, {Instrument::Flute, Effect::Echo, findScale("dorian")}), "overwrite 2");
    check(holds(2, Instrument::Flute, Effect::Echo, "dorian"), "2 was replaced");
    check(holds(3, Instrument::Chip, Effect::None, "blues"), "3 was left alone");
    check(!savePreset(4, {Instrument::Flute, Effect::Echo, findScale("dorian")}) &&
              !loadPreset(0) && !loadPreset(4),
          "only three slots");
    std::ofstream(stateFolder() / "presets") << "1 = kazoo echo dorian\nrubbish\n";
    check(!loadPreset(1), "a damaged file is ignored");
}

static void testWipe() {
    std::string secret = "a word long enough to live on the heap";
    const char* where = secret.data();
    const size_t size = secret.size();
    wipe(secret);
    check(secret.empty() && secret.data() == where, "wipe empties in place");
    check(std::all_of(where, where + size, [](char c) { return c == 0; }), "wipe overwrites");
}

static void testApp() {
    const Tokenizer tokenizer;
    const Predictor predictor(tokenizer);
    Config config = loadConfig();
    WordAccumulator engine(tokenizer, predictor, config.engine);
    Synth synth(1, 1);
    int words = 0;
    App app(engine, synth, config, [&](const WordReport&) { ++words; });
    bool silent = false;
    app.systemSilent = [&] { return silent; };
    const auto type = [&](const std::string& text) {
        for (const char c : text)
            app.key({KeyAction::Type, c});
    };
    const auto wait = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };

    type("attack ");
    check(words == 1, "a finished word is reported");
    check(app.tick() == -1, "nothing pending between words");
    type("att");
    const int forget = app.tick();
    check(forget > 4000 && forget <= 5001, "an unfinished word is forgotten after 5 s");
    silent = true;
    type("a");
    check(engine.buffer().empty(), "going silent drops the word");
    type("secret ");
    check(words == 1, "nothing is played while the system says to be silent");
    silent = false;
    app.command(commandIndex("mute"));
    type("secret ");
    check(words == 1 && engine.buffer().empty(), "nothing is played while muted");
    app.command(commandIndex("unmute"));
    type("attack ");
    check(words == 2, "playing again");

    check(commandIndex("nonsense") == -1, "unknown command");
    app.command(-1);
    app.command(1000);
    app.command(commandIndex("instrument"));
    app.command(commandIndex("effect"));
    app.command(commandIndex("effect-back"));
    check(synth.instrument() == Instrument::Bell && synth.effect() == Effect::None,
          "forward and back");

    // A tap must only load, holding must only save.
    app.key({KeyAction::PresetDown, 0, 1});
    const int hold = app.tick();
    check(hold > 700 && hold <= 801, "waits for the hold");
    wait(100);
    app.key({KeyAction::PresetUp, 0, 1});
    check(app.tick() == -1 && !loadPreset(1), "a tap does not save");
    app.key({KeyAction::PresetDown, 0, 1});
    wait(850);
    check(app.tick() == -1 && holds(1, Instrument::Bell, Effect::None, "major-pentatonic"),
          "holding saves");
    app.command(commandIndex("defaults"));
    app.key({KeyAction::PresetUp, 0, 1});
    check(synth.instrument() == config.instrument, "letting go after saving does not load");
    app.key({KeyAction::PresetDown, 0, 1});
    app.key({KeyAction::PresetUp, 0, 1});
    check(synth.instrument() == Instrument::Bell, "a tap loads");
}

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() /
                     ("typechord-test-" + std::to_string(stamp));
    // Never the user's real settings or presets.
    setenv("XDG_STATE_HOME", dir.c_str(), 1);
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    testPresets();
    testWipe();
    testApp();
    std::filesystem::remove_all(dir);
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}

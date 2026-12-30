#pragma once
#include <string>

#include "state.h"
#include "synth.h"

struct Config {
    EngineOptions engine;
    Instrument instrument = Instrument::Pluck;
    Effect effect = Effect::None;
    float melodyVolume = 1.0f;
    float chordVolume = 1.0f;
    std::string layout; // XKB layout, empty = system default
    // Lower-case; matches anywhere in the window's app ID.
    std::vector<std::string> mutedApps = {"keepass", "bitwarden", "1password", "seahorse",
                                          "pinentry", "polkit"};
};

// Applies one "name = value" setting. Returns an error message, or "" if fine.
std::string applySetting(Config& config, const std::string& name, const std::string& value);

// Defaults plus ~/.config/typechord/config if it exists. Problems go to stderr.
Config loadConfig();

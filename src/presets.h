#pragma once
#include <optional>
#include <string>

#include "synth.h"
#include "theory.h"

constexpr int kPresets = 3;

struct Preset {
    Instrument instrument;
    Effect effect;
    const Scale* scale;
};

// Presets live in ~/.local/state/typechord/presets, one per line:
//   1 = flute echo dorian
// The file is read on every use, so it can also be edited by hand.
std::optional<Preset> loadPreset(int slot); // empty if unused or unreadable
bool savePreset(int slot, const Preset& preset);

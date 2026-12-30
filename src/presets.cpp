#include "presets.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using Slots = std::array<std::optional<Preset>, kPresets>;

static std::filesystem::path presetFile() {
    if (const char* state = std::getenv("XDG_STATE_HOME"); state && *state)
        return std::filesystem::path(state) / "typechord/presets";
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home ? home : "") / ".local/state/typechord/presets";
}

static Slots readAll() {
    Slots slots;
    std::ifstream in(presetFile());
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        int slot = 0;
        std::string equals, instrument, effect, scale;
        words >> slot >> equals >> instrument >> effect >> scale;
        const auto i = std::find(kInstrumentNames.begin(), kInstrumentNames.end(), instrument);
        const auto e = std::find(kEffectNames.begin(), kEffectNames.end(), effect);
        const Scale* s = findScale(scale);
        if (slot >= 1 && slot <= kPresets && equals == "=" && i != kInstrumentNames.end() &&
            e != kEffectNames.end() && s)
            slots[slot - 1] = Preset{static_cast<Instrument>(i - kInstrumentNames.begin()),
                                     static_cast<Effect>(e - kEffectNames.begin()), s};
    }
    return slots;
}

std::optional<Preset> loadPreset(int slot) {
    return slot >= 1 && slot <= kPresets ? readAll()[slot - 1] : std::nullopt;
}

bool savePreset(int slot, const Preset& preset) {
    if (slot < 1 || slot > kPresets)
        return false;
    Slots slots = readAll();
    slots[slot - 1] = preset;

    const auto file = presetFile();
    auto fresh = file;
    fresh += ".new";
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    // Write a new file and swap it in, so a crash can't lose the other slots.
    std::ofstream out(fresh);
    for (int n = 0; n < kPresets; ++n)
        if (const auto& p = slots[n])
            out << n + 1 << " = " << kInstrumentNames[static_cast<size_t>(p->instrument)] << " "
                << kEffectNames[static_cast<size_t>(p->effect)] << " " << p->scale->name << "\n";
    out.close();
    if (!out)
        return false;
    std::filesystem::rename(fresh, file, error);
    return !error;
}

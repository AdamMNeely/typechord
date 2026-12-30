#include "app.h"

#include <algorithm>
#include <iostream>
#include <utility>

#include "presets.h"

// An unfinished word is forgotten after this long without a key press.
constexpr auto kForgetAfter = std::chrono::seconds(5);
// Holding a preset key this long saves; letting go sooner loads.
constexpr auto kHoldToSave = std::chrono::milliseconds(800);

const std::vector<NamedCommand> kCommands = {
    {"mute", KeyAction::Mute},
    {"unmute", KeyAction::Unmute},
    {"toggle", KeyAction::ToggleMute},
    {"instrument", KeyAction::NextInstrument},
    {"instrument-back", KeyAction::PreviousInstrument},
    {"effect", KeyAction::NextEffect},
    {"effect-back", KeyAction::PreviousEffect},
    {"scale", KeyAction::NextScale},
    {"scale-back", KeyAction::PreviousScale},
    {"defaults", KeyAction::Defaults},
    {"preset-1", KeyAction::LoadPreset, 1},
    {"preset-2", KeyAction::LoadPreset, 2},
    {"preset-3", KeyAction::LoadPreset, 3},
    {"save-1", KeyAction::SavePreset, 1},
    {"save-2", KeyAction::SavePreset, 2},
    {"save-3", KeyAction::SavePreset, 3},
};

int commandIndex(const std::string& name) {
    for (size_t i = 0; i < kCommands.size(); ++i)
        if (name == kCommands[i].name)
            return static_cast<int>(i);
    return -1;
}

App::App(WordAccumulator& engine, Synth& synth, const Config& config, WordLogger logger)
    : engine_(engine), synth_(synth), config_(config), logger_(std::move(logger)) {}

void App::key(const KeyAction& action) {
    if (action.kind == KeyAction::None || run(action.kind, action.slot))
        return;
    if (silent()) {
        engine_.reset();
        return;
    }
    lastKey_ = Clock::now();
    std::vector<SoundEvent> events;
    if (action.kind == KeyAction::Type)
        events = engine_.type(action.c);
    else if (action.kind == KeyAction::Backspace)
        events = engine_.backspace();
    else
        engine_.reset();
    for (const auto& e : events) {
        synth_.play(e);
        if (logger_ && e.kind == SoundEvent::Chord)
            logger_(engine_.report());
    }
    engine_.forgetReport();
}

void App::command(int index) {
    if (index >= 0 && index < static_cast<int>(kCommands.size()))
        run(kCommands[static_cast<size_t>(index)].kind, kCommands[static_cast<size_t>(index)].slot);
}

int App::tick() {
    int wait = -1;
    // True once `when` has passed; until then, makes sure we get called for it.
    const auto due = [&](Clock::time_point when) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(when - Clock::now()).count();
        if (left <= 0)
            return true;
        const int ms = static_cast<int>(left) + 1;
        wait = wait < 0 ? ms : std::min(wait, ms);
        return false;
    };
    if (!engine_.buffer().empty() && due(lastKey_ + kForgetAfter))
        engine_.reset();
    if (heldPreset_ && due(saveAt_))
        save(std::exchange(heldPreset_, 0));
    return wait;
}

void App::setMuted(bool value) {
    if (value == muted_)
        return;
    muted_ = value;
    engine_.reset();
    const int first = value ? 67 : 60, second = value ? 60 : 67; // falls = off, rises = on
    synth_.play({SoundEvent::Melody, {first}, 0.5f, 0});
    synth_.play({SoundEvent::Melody, {second}, 0.5f, 110});
    std::cerr << (value ? "muted\n" : "unmuted\n");
}

// Plays the scale upwards, then its home chord, to show what changed.
void App::preview() {
    if (silent())
        return;
    const Key key = engine_.key();
    const int home = 60 + key.tonic - (key.tonic >= 7 ? 12 : 0);
    std::vector<int> chord;
    int delay = 0;
    for (int d = 0; d <= key.size(); ++d) {
        const int step = d < key.size() ? key.scale->steps[static_cast<size_t>(d)] : 12;
        synth_.play({SoundEvent::Melody, {home + 12 + step}, 0.7f, delay});
        if (d < key.size() && key.roleOf(key.pitchClass(d)) != Role::Ext)
            chord.push_back(home - 12 + step);
        delay += 90;
    }
    synth_.play({SoundEvent::Chord, chord, 0.7f, delay});
}

void App::save(int slot) {
    const bool saved = savePreset(slot, {synth_.instrument(), synth_.effect(), engine_.key().scale});
    std::cerr << (saved ? "saved preset " : "could not save preset ") << slot << "\n";
    engine_.reset();
    if (silent())
        return;
    if (!saved)
        synth_.play({SoundEvent::Tick, {}, 0.8f, 0});
    for (int i = 0; saved && i < 3; ++i) // three quick rising octaves: saved
        synth_.play({SoundEvent::Melody, {60 + 12 * i}, 0.7f, i * 70});
}

bool App::run(KeyAction::Kind kind, int slot) {
    switch (kind) {
    case KeyAction::Mute: setMuted(true); return true;
    case KeyAction::Unmute: setMuted(false); return true;
    case KeyAction::ToggleMute: setMuted(!muted_); return true;
    case KeyAction::SavePreset: save(slot); return true;
    case KeyAction::PresetDown:
        heldPreset_ = slot;
        saveAt_ = Clock::now() + kHoldToSave;
        return true;
    case KeyAction::PresetUp: // still set means it was let go before saving
        if (std::exchange(heldPreset_, 0) != slot)
            return true;
        [[fallthrough]];
    case KeyAction::LoadPreset: {
        const auto preset = loadPreset(slot);
        if (!preset) {
            std::cerr << "preset " << slot << " is empty\n";
            if (!silent())
                for (const int delay : {0, 120}) // knock-knock: nothing there
                    synth_.play({SoundEvent::Tick, {}, 0.6f, delay});
            return true;
        }
        synth_.setInstrument(preset->instrument);
        synth_.setEffect(preset->effect);
        engine_.setScale(preset->scale);
        break;
    }
    case KeyAction::NextInstrument:
    case KeyAction::PreviousInstrument: {
        const int step = kind == KeyAction::NextInstrument ? 1 : kInstruments - 1;
        synth_.setInstrument(static_cast<Instrument>(
            (static_cast<int>(synth_.instrument()) + step) % kInstruments));
        break;
    }
    case KeyAction::NextEffect:
    case KeyAction::PreviousEffect: {
        const int step = kind == KeyAction::NextEffect ? 1 : kEffects - 1;
        synth_.setEffect(static_cast<Effect>((static_cast<int>(synth_.effect()) + step) % kEffects));
        break;
    }
    case KeyAction::NextScale:
    case KeyAction::PreviousScale: {
        const auto& scales = allScales();
        const size_t now = static_cast<size_t>(engine_.key().scale - scales.data());
        const size_t step = kind == KeyAction::NextScale ? 1 : scales.size() - 1;
        engine_.setScale(&scales[(now + step) % scales.size()]);
        break;
    }
    case KeyAction::Defaults:
        synth_.setInstrument(config_.instrument);
        synth_.setEffect(config_.effect);
        engine_.setScale(config_.engine.home.scale);
        break;
    default: return false;
    }
    std::cerr << "instrument " << kInstrumentNames[static_cast<size_t>(synth_.instrument())]
              << ", effect " << kEffectNames[static_cast<size_t>(synth_.effect())] << ", scale "
              << engine_.key().scale->name << "\n";
    engine_.reset();
    preview();
    return true;
}

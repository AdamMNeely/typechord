#pragma once

// What a key press means to typechord, whatever system it came from.
struct KeyAction {
    enum Kind {
        None, Type, Backspace, Reset,
        // Commands: Ctrl+Alt+Shift and a letter. S, E and K go forward; the
        // keys to their left (A, W and J) go back. M mutes, R resets.
        ToggleMute, NextInstrument, PreviousInstrument, NextEffect, PreviousEffect,
        NextScale, PreviousScale, Defaults,
        PresetDown, PresetUp, // 1..3: App turns a tap into load, a hold into save
        LoadPreset, SavePreset,
        Mute, Unmute, // command line only
    } kind = None;
    char c = 0;   // for Type
    int slot = 0; // for presets
};

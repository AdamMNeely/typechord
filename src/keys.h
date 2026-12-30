#pragma once
#include <string>

struct xkb_context;
struct xkb_keymap;
struct xkb_state;

struct KeyAction {
    enum Kind {
        None, Type, Backspace, Reset,
        // Commands: Ctrl+Alt+Shift and a letter. S, E and K go forward; the
        // keys to their left (A, W and J) go back. M mutes, R resets.
        ToggleMute, NextInstrument, PreviousInstrument, NextEffect, PreviousEffect,
        NextScale, PreviousScale, Defaults,
        PresetDown, PresetUp, // 1..3: the daemon turns a tap into load, a hold into save
        LoadPreset, SavePreset,
        Mute, Unmute, // command line only
    } kind = None;
    char c = 0;   // for Type
    int slot = 0; // for presets
};

// Turns raw keyboard events (evdev key code and value) into typing actions,
// following the keyboard layout and modifier keys. Touches no devices.
class KeyDecoder {
public:
    // `layout` is an XKB layout such as "us" or "de"; empty = system default.
    explicit KeyDecoder(const std::string& layout);
    ~KeyDecoder();
    KeyDecoder(const KeyDecoder&) = delete;
    KeyDecoder& operator=(const KeyDecoder&) = delete;

    bool ok() const { return state_ != nullptr; }
    KeyAction handle(int code, int value); // value: 0 up, 1 down, 2 auto-repeat

private:
    bool modifier(const char* name) const;

    int heldPreset_ = 0; // slot whose key is down, 0 = none
    xkb_context* context_ = nullptr;
    xkb_keymap* keymap_ = nullptr;
    xkb_state* state_ = nullptr;
};

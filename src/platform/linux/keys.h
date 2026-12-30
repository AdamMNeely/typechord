#pragma once
#include <string>

#include "action.h"

struct xkb_context;
struct xkb_keymap;
struct xkb_state;

// Turns raw keyboard events (evdev key code and value) into typing actions,
// following the keyboard layout and modifier keys. Touches no devices.
class KeyDecoder {
public:
    // `layout` is an XKB layout such as "us", "de" or "us(intl)"; empty = XKB's
    // own default.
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

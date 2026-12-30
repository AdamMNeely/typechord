#include "platform/linux/keys.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>

KeyDecoder::KeyDecoder(const std::string& layout) {
    context_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!context_)
        return;
    xkb_rule_names names{};
    names.layout = layout.empty() ? nullptr : layout.c_str();
    keymap_ = xkb_keymap_new_from_names(context_, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (keymap_)
        state_ = xkb_state_new(keymap_);
}

KeyDecoder::~KeyDecoder() {
    xkb_state_unref(state_);
    xkb_keymap_unref(keymap_);
    xkb_context_unref(context_);
}

bool KeyDecoder::modifier(const char* name) const {
    return xkb_state_mod_name_is_active(state_, name, XKB_STATE_MODS_EFFECTIVE) > 0;
}

KeyAction KeyDecoder::handle(int code, int value) {
    const auto key = static_cast<xkb_keycode_t>(code + 8); // XKB codes are evdev + 8
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(state_, key);
    const uint32_t text = xkb_state_key_get_utf32(state_, key);
    if (value != 2)
        xkb_state_update_key(state_, key, value ? XKB_KEY_DOWN : XKB_KEY_UP);
    if (value == 0) {
        // Counts even if Ctrl, Alt or Shift was let go first.
        if (heldPreset_ && code == KEY_1 + heldPreset_ - 1) {
            const int slot = heldPreset_;
            heldPreset_ = 0;
            return {KeyAction::PresetUp, 0, slot};
        }
        return {};
    }

    const bool ctrl = modifier(XKB_MOD_NAME_CTRL), alt = modifier(XKB_MOD_NAME_ALT);
    if (sym == XKB_KEY_BackSpace && !alt)
        return {ctrl ? KeyAction::Reset : KeyAction::Backspace};
    if (value == 2)
        return {}; // held letters don't machine-gun
    // By position, because Shift+1 is a different symbol on every layout.
    if (ctrl && alt && modifier(XKB_MOD_NAME_SHIFT) && code >= KEY_1 && code <= KEY_3) {
        heldPreset_ = code - KEY_1 + 1;
        return {KeyAction::PresetDown, 0, heldPreset_};
    }
    if (ctrl && alt && modifier(XKB_MOD_NAME_SHIFT))
        switch (xkb_keysym_to_lower(sym)) {
        case XKB_KEY_m: return {KeyAction::ToggleMute};
        case XKB_KEY_s: return {KeyAction::NextInstrument};
        case XKB_KEY_e: return {KeyAction::NextEffect};
        case XKB_KEY_a: return {KeyAction::PreviousInstrument};
        case XKB_KEY_w: return {KeyAction::PreviousEffect};
        case XKB_KEY_k: return {KeyAction::NextScale};
        case XKB_KEY_j: return {KeyAction::PreviousScale};
        case XKB_KEY_r: return {KeyAction::Defaults};
        default: return {};
        }
    if (ctrl || alt || modifier(XKB_MOD_NAME_LOGO))
        return {};

    switch (sym) {
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter: return {KeyAction::Type, '\n'};
    case XKB_KEY_Escape:
    case XKB_KEY_Tab:
    case XKB_KEY_ISO_Left_Tab:
    case XKB_KEY_Delete:
    case XKB_KEY_Left:
    case XKB_KEY_Right:
    case XKB_KEY_Up:
    case XKB_KEY_Down:
    case XKB_KEY_Home:
    case XKB_KEY_End:
    case XKB_KEY_Page_Up:
    case XKB_KEY_Page_Down: return {KeyAction::Reset};
    default: break;
    }
    if (text >= 32 && text < 127)
        return {KeyAction::Type, static_cast<char>(text)};
    return {};
}

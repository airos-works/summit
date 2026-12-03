// Summit for Linux: the engine's view of the keyboard's modifiers (Keymap.h).
#include "Keymap.h"

#include <xkbcommon/xkbcommon.h>

namespace summit::desktop {

void UpdateKeymapModifiers(WPEDisplay* display, WPEModifiers modifiers)
{
    WPEKeymap* keymap = display ? wpe_display_get_keymap(display) : nullptr;
    if (!keymap || !WPE_IS_KEYMAP_XKB(keymap))
        return;
    static WPEModifiers last = static_cast<WPEModifiers>(0);
    unsigned keyboard = modifiers & (WPE_MODIFIER_KEYBOARD_CONTROL | WPE_MODIFIER_KEYBOARD_SHIFT | WPE_MODIFIER_KEYBOARD_ALT
        | WPE_MODIFIER_KEYBOARD_META | WPE_MODIFIER_KEYBOARD_CAPS_LOCK);
    if (keyboard == last)
        return;
    last = static_cast<WPEModifiers>(keyboard);
    struct xkb_keymap* xkb = wpe_keymap_xkb_get_xkb_keymap(WPE_KEYMAP_XKB(keymap));
    auto mask = [xkb](const char* name) -> xkb_mod_mask_t {
        xkb_mod_index_t index = xkb_keymap_mod_get_index(xkb, name);
        return index == XKB_MOD_INVALID ? 0 : (1u << index);
    };
    xkb_mod_mask_t depressed = 0, locked = 0;
    if (keyboard & WPE_MODIFIER_KEYBOARD_CONTROL)
        depressed |= mask(XKB_MOD_NAME_CTRL);
    if (keyboard & WPE_MODIFIER_KEYBOARD_SHIFT)
        depressed |= mask(XKB_MOD_NAME_SHIFT);
    if (keyboard & WPE_MODIFIER_KEYBOARD_ALT)
        depressed |= mask(XKB_MOD_NAME_ALT);
    if (keyboard & WPE_MODIFIER_KEYBOARD_META)
        depressed |= mask(XKB_MOD_NAME_LOGO);
    if (keyboard & WPE_MODIFIER_KEYBOARD_CAPS_LOCK)
        locked |= mask(XKB_MOD_NAME_CAPS);
    if (struct xkb_state* state = wpe_keymap_xkb_get_xkb_state(WPE_KEYMAP_XKB(keymap)))
        xkb_state_update_mask(state, depressed, 0, locked, 0, 0, 0);
}

} // namespace summit::desktop

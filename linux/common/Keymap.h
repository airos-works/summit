// Summit for Linux: the engine's view of the keyboard's modifiers.
//
// The interfaces give the engine key events with the toolkit's key values
// (X keysyms, which GTK and Qt both use), so the display's keymap (WPE's XKB
// keymap, its default) serves only to say which modifiers are held now
// (WebPageProxy::currentStateOfModifierKeys: drags, synthetic clicks). The
// interfaces tell it after every input event.
#pragma once

#include <wpe/wpe-platform.h>

namespace summit::desktop {

void UpdateKeymapModifiers(WPEDisplay*, WPEModifiers);

} // namespace summit::desktop

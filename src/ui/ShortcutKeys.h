#pragma once
// Registry keys (core/Shortcuts.h, "Mod+Shift+L") and air/OS key presses
// and labels (#642); BrowserWindowCommands.cpp.
#if SUMMIT_MODERN_WEBKIT
#include <string>
#include <string_view>

class BMessage;
namespace summit {
// The keys of a B_KEY_DOWN with the Command key, as the registry writes
// them; "" without Command or for keys that have no such name.
std::string ShortcutKeysOf(const BMessage& keyDown);
// The keys in this keyboard's names, as the menus show them ("Shift+Alt+L").
std::string ShortcutKeysLabel(const std::string& keys);
// Whether a menu item can have these keys (menus take characters, not F1).
bool ShortcutKeysForMenu(const std::string& keys);
// Whether air/OS has the command, and so a row in Preferences › Shortcuts.
bool HasShortcutRow(std::string_view command);
}
#endif

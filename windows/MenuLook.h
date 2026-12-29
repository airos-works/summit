#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace summit::win {
struct Window;

// Before a menu is shown: each letter underlined once (core/AccessKeys.h), its
// submenus too.
void tidyMenu(HMENU);
// Shows a menu under the toolbar button (or above it, where there is no room)
// and gives the chosen id, 0 for none. Without that button it is under the
// menu button, and in full screen in the window's corner.
unsigned trackAtButton(Window&, HMENU, unsigned button);
// The text of an item or a tip with the keys the person gave the command.
std::wstring keyed(std::wstring label, std::string_view command);
const wchar_t* tipFor(const wchar_t* words, std::string_view command);
// For a menu item: the command's keys in place of those written after its tab.
std::wstring itemText(unsigned id, std::wstring label);

} // namespace summit::win

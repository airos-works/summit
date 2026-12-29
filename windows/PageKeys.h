#pragma once
// Keys that a page may use before Summit's command does (#1308): Find, Save,
// Print, Reload and zoom. All others are Summit's, whatever the page does.
// docs/windows.md, "Keyboard shortcuts".
#include <windows.h>

#include <span>
#include <string_view>

namespace summit::win {
struct Window;
struct Tab;

// The commands of the registry (core/Commands.h) whose choice counts.
constexpr size_t pageKeyCount = 7;
std::span<const std::string_view> pageKeyCommands();
// Whether this engine says what pages did with a key; without that Summit's
// commands come first.
bool pageKeysAnswered();
// A key that means `command` was pressed. True when the page in front gets it
// first: the caller sends it there and runs nothing. The command runs later,
// when the page leaves the key alone, doesn't answer or ends.
bool offerKey(Window&, unsigned command, const MSG&);
// The page's process ended, and the answers with it.
void pageKeysEnded(Tab&);
// The page is let go: nothing it was offered runs any more.
void pageKeysForgotten(const Tab&);
} // namespace summit::win

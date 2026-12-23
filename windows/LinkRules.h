#pragma once

#include "core/LinkRouting.h"
#include <windows.h>
#include <string>

namespace summit::win {

// "example.com\tA small window", for the list in Preferences.
std::wstring linkRuleText(const routing::Rule&);
// False when cancelled.
bool editLinkRule(HWND over, routing::Rule&, bool added);
void testLinkRules(HWND over, const routing::Rules&);

} // namespace summit::win

#pragma once

#include <windows.h>

namespace summit::win {
struct Application;

// The saved addresses and payment cards of AutoFill (#935): list, add, edit,
// remove. Addresses are part of the profile, as on the other platforms; cards
// are in a file that Windows protects (WinSync::cards()).
void showAddresses(HWND owner, Application&);
void showCards(HWND owner, Application&);
}

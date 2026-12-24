#pragma once

#include <windows.h>
#include <string>

// The filter lists and My filters (#907), which the Privacy page of
// Preferences opens. docs/windows.md.
namespace summit::win {
void showFilterLists(HWND over);
void showMyFilters(HWND over);
// What the blocker is doing, for the Privacy page: it is built again when
// that changes.
std::wstring blockerStatus();
}

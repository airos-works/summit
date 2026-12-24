#pragma once

#include <windows.h>
#include "Translation.h"
#include <optional>
#include <string>

// The filter lists and My filters (#907), which the Privacy page of
// Preferences opens. docs/windows.md.
namespace summit::win {
void showFilterLists(HWND over);
void showMyFilters(HWND over);
// What the blocker is doing, for the Privacy page: it is built again when
// that changes.
std::wstring blockerStatus();
// The offer of the list for the system's language, until it was answered once.
std::optional<TranslationNotice> regionalNotice(const Window&);
inline constexpr const char* kRegionalOn = "regional-on";
inline constexpr const char* kRegionalOff = "regional-off";
void regionalAnswer(bool accept);
}

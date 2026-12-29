#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>

namespace summit::win {

// A press on this button that moves as far as Windows wants for a drag calls
// `begin`, and is then no click. `begin` may destroy the button.
void onDrag(HWND button, std::function<void()> begin);
// Drags a file to other programs, a folder or the desktop, as Explorer does,
// until it is dropped or given up. It is always copied, never moved. False
// when there is no such file (anymore) or Windows refuses it.
bool dragFile(HWND from, const std::filesystem::path&);

}

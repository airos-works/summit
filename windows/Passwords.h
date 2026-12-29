#pragma once

#include <windows.h>
#include <string>

namespace summit::win {
struct Application;

// Saved passwords without Summit Sync (#935), in the store that Sync uses as
// well (WinSync::store()). docs/windows.md. Nothing here is offered to pages,
// extensions or the debugging server.

// The list: search, show, copy, edit, remove.
void showSignIns(HWND owner, Application&);
void importPasswords(HWND owner, Application&);
// A file in clear text, after a warning and Windows' question.
void exportPasswords(HWND owner, Application&);
// Weak and reused ones, and on request those known from data breaches.
void checkPasswords(HWND owner, Application&);
// For a store that Windows cannot open any more: keeps the file and begins
// a new one.
void startNewSignIns(HWND owner, Application&);

// On the clipboard for half a minute, and in neither Windows' clipboard
// history nor its cloud clipboard.
void copySecret(HWND owner, const std::wstring&);
// Takes it back now, if it is still there: when Summit ends.
void forgetCopiedSecret();
}

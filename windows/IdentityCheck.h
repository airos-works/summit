#pragma once

#include <windows.h>

namespace summit::win {
class WindowsHello;

// Asks Windows who is at the computer before a saved password is shown,
// copied or written to a file (#935): with Windows Hello, or with the
// password of the signed-in Windows account where Hello is not set up. A yes
// counts for a minute, for the window that keeps this object, and not after
// it is gone.
class IdentityCheck {
public:
    explicit IdentityCheck(WindowsHello& hello) : hello(hello) { }
    IdentityCheck(const IdentityCheck&) = delete;
    // reason: "Show a saved password". Says itself when Windows cannot ask.
    bool confirm(HWND owner, const wchar_t* reason);
    // The account has no password, so the answer was only a click.
    bool unprotected() const { return empty; }

private:
    WindowsHello& hello;
    ULONGLONG confirmed = 0;
    bool empty = false;
};
}

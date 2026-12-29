#include "Browser.h"
#include "IdentityCheck.h"
#include "MainThread.h"
#include "PageTweaks.h"
#include "PanelDialog.h"
#include "PictureInPicture.h"
#include "TabCards.h"
#include "Script.h"
#include "Sync.h"

// Lock Private Windows (docs/browser-privacy.md, #948), as on the other
// platforms: private and Tor windows are hidden and their media paused until
// Windows Hello or the Windows password brings them back; by the menu, after
// minutes without input, and with the screen. They can also close after a
// longer time.
namespace summit::win {
namespace {
enum { Head = 10, Text, CloseThem };

class LockWindow final : public PanelDialog {
public:
    explicit LockWindow(Application& app) : app(app) { }
    void toFront() const
    {
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
    }
    void end() { finish(IDCANCEL); }

private:
    HWND create() override
    {
        SendMessageW(add(L"STATIC", L"Private windows are locked", SS_NOPREFIX, Head), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"STATIC", words(), SS_NOPREFIX, Text);
        const auto unlock = add(L"BUTTON", L"&Unlock", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"&Close them", WS_TABSTOP, CloseThem);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        return unlock;
    }
    static std::wstring words() { return L"Your private and Tor windows are hidden. Windows asks who you are before they show again. Closing them ends what they hold."; }
    void layout(int width, int height) override
    {
        const int margin = px(18), inside = width - 2 * margin, button = px(30);
        const int head = textHeight(bold, L"Private windows are locked", inside);
        place(Head, margin, margin, inside, head);
        place(Text, margin, margin + head + px(8), inside, height - 2 * margin - head - button - px(18));
        const int close = buttonWidth(CloseThem), unlock = buttonWidth(IDOK), y = height - margin - button;
        place(IDOK, width - margin - unlock, y, unlock, button);
        place(CloseThem, width - margin - unlock - px(8) - close, y, close, button);
    }
    void command(int id, int) override
    {
        // Not from inside the button's own message: this window goes.
        if (id == CloseThem) onMain([] { if (Application::shared) Application::shared->unlockPrivateWindows(true); });
        else if (id == IDOK && !std::exchange(asking, true)) {
            IdentityCheck check(app.sync->hello());
            const bool known = check.confirm(hwnd, L"Show your private windows");
            asking = false;
            if (known) onMain([] { if (Application::shared) Application::shared->unlockPrivateWindows(false); });
        }
    }
    // It stays as long as the windows are locked.
    bool closing() override
    {
        ShowWindow(hwnd, SW_MINIMIZE);
        return false;
    }

    Application& app;
    bool asking = false;
};
std::shared_ptr<LockWindow> lockWindow;

// The windows that belong to a private one (a page's question, a file dialog)
// and were on the screen.
std::vector<HWND> hiddenWithThem;

bool ofPrivateWindow(HWND hwnd)
{
    for (auto owner = GetWindow(hwnd, GW_OWNER); owner; owner = GetWindow(owner, GW_OWNER))
        for (const auto& window : Application::shared->windows)
            if (window->privateMode && window->hwnd == owner) return true;
    return false;
}

ULONGLONG idleTime()
{
    LASTINPUTINFO last { sizeof(last) };
    return GetLastInputInfo(&last) ? DWORD(GetTickCount() - last.dwTime) : 0;
}
}

bool Application::unlockFirst() const
{
    if (!lockWindow) return false;
    lockWindow->toFront();
    return true;
}

void Application::lockPrivateWindows()
{
    if (lockWindow || ending || std::ranges::none_of(windows, [](auto& window) { return window->privateMode && !window->closing; })) return;
    lockWindow = std::make_shared<LockWindow>(*this);
    if (!lockWindow->open(L"Summit Private Browsing (locked)", 420, 190)) {
        lockWindow.reset();
        return;
    }
    stopReadingPrivate();
    closePageTweaksOfPrivate();
    for (const auto& window : windows) {
        if (!window->privateMode || window->closing) continue;
        // Nothing plays on while nobody can see the window.
        for (const auto& tab : window->tabs) {
            if (!tab->page) continue;
            if (pip && pip->shows(*tab)) pip->end();
            askWorld(*tab, L"summit-lock", "String((document.querySelectorAll('video, audio').forEach(media => media.pause()), 'paused'))", {});
        }
        window->hideForLock(true);
    }
    // After the windows' own panels, which are gone now.
    EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM) -> BOOL {
        if (IsWindowVisible(hwnd) && ofPrivateWindow(hwnd)) {
            hiddenWithThem.push_back(hwnd);
            ShowWindow(hwnd, SW_HIDE);
        }
        return TRUE;
    }, 0);
}

void Application::unlockPrivateWindows(bool close)
{
    if (const auto locked = std::exchange(lockWindow, nullptr)) locked->end();
    const auto others = std::exchange(hiddenWithThem, {});
    std::vector<HWND> all;
    for (const auto& window : windows)
        if (window->privateMode && !window->closing) all.push_back(window->hwnd);
    // By window: closing one takes it out of the list.
    for (auto hwnd : all) {
        const auto found = std::ranges::find(windows, hwnd, [](const auto& window) { return window->hwnd; });
        if (found == windows.end()) continue;
        if (close) SendMessageW(hwnd, WM_CLOSE, 1, 0);
        else (*found)->hideForLock(false);
    }
    if (close) return;
    for (auto hwnd : others)
        if (IsWindow(hwnd)) ShowWindow(hwnd, SW_SHOWNA);
    if (!all.empty()) SetForegroundWindow(others.empty() ? all.back() : others.back());
}

void Window::hideForLock(bool locked)
{
    if (locked) {
        dismiss();
        closePreview();
        hideSearchButton();
        hideDropPanel();
        card.reset();
        switcher.reset();
    }
    ShowWindow(hwnd, locked ? SW_HIDE : IsIconic(hwnd) ? SW_SHOWMINIMIZED : SW_SHOWNA);
    // Its pages know that nobody sees them.
    minimized = locked || IsIconic(hwnd);
    showPages();
    if (!minimized) {
        layout();
        invalidate();
    }
}

// Every 15 seconds while there are private windows.
void Application::watchPrivateWindows()
{
    const bool any = std::ranges::any_of(windows, [](auto& window) { return window->privateMode && !window->closing; });
    if (!any) {
        if (privateTimer) KillTimer(nullptr, std::exchange(privateTimer, 0));
        // The last of them was closed in another way.
        if (const auto locked = std::exchange(lockWindow, nullptr)) locked->end();
        hiddenWithThem.clear();
        return;
    }
    if (!privateTimer) privateTimer = SetTimer(nullptr, 0, 15000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (shared && !shared->ending) shared->checkPrivateWindows();
    });
}

void Application::checkPrivateWindows()
{
    const auto idle = idleTime();
    const auto passed = [&](int minutes) { return minutes > 0 && idle >= ULONGLONG(minutes) * 60000; };
    BOOL saver = FALSE;
    if (passed(profile.closePrivateWindowsMinutes)) unlockPrivateWindows(true);
    else if (passed(profile.lockPrivateWindowsMinutes)
        || (profile.lockPrivateWindowsOnScreenSaver && SystemParametersInfoW(SPI_GETSCREENSAVERRUNNING, 0, &saver, 0) && saver)) lockPrivateWindows();
}
}

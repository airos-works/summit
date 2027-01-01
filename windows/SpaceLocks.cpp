#include "Browser.h"
#include "DialogLook.h"
#include "IdentityCheck.h"
#include "LiveFolders.h"
#include "MainThread.h"
#include "MediaPanel.h"
#include "Menu.h"
#include "OwnPages.h"
#include "PictureInPicture.h"
#include "Preferences.h"
#include "Script.h"
#include "Sync.h"
#include "TabCards.h"
#include "core/SpaceLock.h"
#include <ctime>

// Locked spaces (#1377, core/SpaceLock.h, docs/spaces.md): a window never shows
// one. It goes to another space when the lock falls shut, and back after
// Windows Hello or the Windows password. What lists or names a tab asks
// Tab::lockedAway().
namespace summit::win {
namespace {
int64_t idleSeconds()
{
    LASTINPUTINFO last { sizeof(last) };
    return GetLastInputInfo(&last) ? int64_t(DWORD(GetTickCount() - last.dwTime)) / 1000 : 0;
}

std::wstring nameOf(const Application& app, const std::string& id) { return wide(DisplayText(ResolveSpace(app.spaces(), id).space.name, 60)); }

Window* windowWith(int64_t id)
{
    if (auto* app = Application::shared)
        for (const auto& window : app->windows) if (window->id == id && !window->closing) return window.get();
    return nullptr;
}
}

// It belongs to a locked space. Pins of the profile are where the profile says.
bool Tab::lockedAway() const
{
    const auto& profile = window.app.profile;
    if (profile.spaceLocks.spaces.empty() || !window.spacesOn()) return false;
    if (const auto* entry = window.strip.Find(id); entry && entry->pinned) {
        const auto* place = window.app.placeOfPin(pin);
        return place && !spacelock::MayShow(profile, *place);
    }
    return !spacelock::MayShow(profile, space);
}

// One that a window can show. There always is one: a new Home, when all have a
// lock because the others were deleted.
std::string Application::openSpace()
{
    for (const auto& entry : spaces()) if (spacelock::MayShow(profile, entry.id)) return entry.id;
    const auto made = AddSpace(profile.spaces, kDefaultSpaceName, "blue", "");
    refreshSpaces();
    schedule();
    return made;
}

// The closed tab that Reopen Closed Tab brings back, or empty.
std::string Application::closedID() const
{
    for (auto closed = profile.closedSessions.rbegin(); closed != profile.closedSessions.rend(); ++closed)
        if (spacelock::MayShow(profile, *closed)) return std::to_string(closed->id);
    return {};
}

// ---- Shut ----

void Application::spacesLocked()
{
    openSpace();
    for (size_t i = 0; i < windows.size(); ++i) windows[i]->leaveLocked();
    if (cleanedPage) cleanedPage->changed();
    if (live) live->tell();
    systemMediaChanged();
    refreshPreferences();
}

void Window::leaveLocked()
{
    if (closing || !spacesOn()) return;
    dismiss();
    hideSearchButton();
    hideDropPanel();
    hideToast();
    card.reset();
    switcher.reset();
    if (const auto* source = findTab(preview.source); preview.frame && source && source->lockedAway()) closePreview();
    for (const auto& item : tabs) {
        if (!item->lockedAway()) continue;
        // Undo would bring back what was there.
        changes.Clear();
        if (!item->page) continue;
        if (app.pip && app.pip->shows(*item)) app.pip->end();
        askWorld(*item, L"summit-lock", "String((document.querySelectorAll('video, audio').forEach(media => media.pause()), 'paused'))", {});
    }
    if (!spacelock::MayShow(app.profile, activeSpace().id)) selectSpace(app.openSpace());
    layout();
    invalidate();
    chrome();
}

void Application::lockSpaces(const std::string& id)
{
    if (id.empty() ? spacelock::LockAll(profile) : spacelock::Lock(profile, id)) spacesLocked();
    watchSpaceLocks();
}

// Every 15 seconds while one is unlocked.
void Application::watchSpaceLocks()
{
    if (profile.spaceLocks.open.empty()) {
        if (spaceTimer) KillTimer(nullptr, std::exchange(spaceTimer, 0));
        return;
    }
    if (!spaceTimer) spaceTimer = SetTimer(nullptr, 0, 15000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (shared && !shared->ending) shared->checkSpaceLocks();
    });
}

void Application::checkSpaceLocks()
{
    const auto now = std::time(nullptr);
    spacelock::Used(profile, now - idleSeconds());
    BOOL saver = FALSE;
    const bool dark = profile.spaceLocks.withScreen && SystemParametersInfoW(SPI_GETSCREENSAVERRUNNING, 0, &saver, 0) && saver;
    if (dark ? spacelock::LockAll(profile) : spacelock::LockUnused(profile, now)) spacesLocked();
    watchSpaceLocks();
}

// ---- Asked for ----

// Windows asks. An account without a password would say yes to anyone.
bool Application::confirmPerson(HWND over, const std::wstring& reason)
{
    static bool asking = false;
    if (std::exchange(asking, true)) return false;
    IdentityCheck check(sync->hello());
    const bool known = check.confirm(over, reason.c_str());
    asking = false;
    if (!known || !check.unprotected()) return known;
    showMessage(IsWindow(over) ? over : nullptr, L"Your Windows account has no password, so a lock would open for everyone. Set a password or Windows Hello in Windows’ settings first.", L"Summit", MB_ICONINFORMATION);
    return false;
}

// then: with the window, if it is still there.
void Window::unlockSpace(const std::string& id, std::function<void(Window&)> then)
{
    // Not from inside a menu or a mouse message: the question runs its own loop.
    onMain([number = this->id, id, then = std::move(then)] {
        auto* window = windowWith(number);
        if (!window) return;
        auto& app = window->app;
        if (!spacelock::MayShow(app.profile, id)) {
            if (!app.confirmPerson(window->hwnd, L"Unlock the space “" + nameOf(app, id) + L"”")) return;
            spacelock::Unlock(app.profile, id, std::time(nullptr));
            app.watchSpaceLocks();
            if (app.cleanedPage) app.cleanedPage->changed();
            if (app.live) app.live->tell();
            systemMediaChanged();
            window = windowWith(number);
        }
        if (window && then) then(*window);
    });
}

// Gives the space a lock, or shuts the one it has.
void Window::lockSpace(const std::string& id)
{
    if (!spacesOn()) return;
    if (spacelock::HasLock(app.profile, id)) return app.lockSpaces(id);
    if (std::ranges::none_of(app.spaces(), [&](const auto& entry) { return entry.id != id && !spacelock::HasLock(app.profile, entry.id); }))
        return showToast(L"One space has to stay without a lock: the windows show it while the others are locked.");
    const auto& locks = app.profile.spaceLocks;
    const auto after = locks.minutes ? L", after " + std::to_wstring(locks.minutes) + (locks.minutes == 1 ? L" minute" : L" minutes") + L" without input" : std::wstring();
    const auto number = this->id;
    if (!askQuestion(hwnd, L"Lock space", L"Lock the space “" + nameOf(app, id) + L"”? Its tabs, pins and pages then show only after Windows Hello or your Windows password. It locks at each start"
            + after + (locks.withScreen ? L" and with the screen" : L"") + L".\n\nThis hides them on this device. It encrypts nothing: the pages stay in the history, extensions with access to tabs still see them, and your other devices show what is synced.", L"Lock")) return;
    onMain([number, id] {
        auto* window = windowWith(number);
        if (!window) return;
        auto& app = window->app;
        if (!app.confirmPerson(window->hwnd, L"Lock the space “" + nameOf(app, id) + L"”") || !spacelock::AddLock(app.profile, id)) return;
        app.save();
        app.spacesLocked();
    });
}

void Window::removeSpaceLock(const std::string& id)
{
    unlockSpace(id, [id](Window& window) {
        if (!spacelock::RemoveLock(window.app.profile, id)) return;
        window.app.schedule();
        window.app.watchSpaceLocks();
        window.showToast(L"“" + nameOf(window.app, id) + L"” has no lock now.");
        window.layout();
        window.invalidate();
    });
}

// Their space was deleted on another device: they come into the first.
void Window::unlockGone()
{
    onMain([number = this->id] {
        auto* window = windowWith(number);
        if (!window) return;
        auto& app = window->app;
        if (!app.confirmPerson(window->hwnd, L"Unlock the tabs of a deleted space")) return;
        for (const auto& id : spacelock::GoneSpaces(app.profile)) {
            spacelock::Unlock(app.profile, id, std::time(nullptr));
            spacelock::RemoveLock(app.profile, id);
        }
        app.refreshSpaces();
        for (const auto& each : app.windows) {
            if (each->closing) continue;
            each->follow();
            each->layout();
            each->invalidate();
        }
        app.schedule();
    });
}
}

// Freezing hidden tabs (#617) and not drawing covered windows (#619) in the
// Windows front end (#692), as Browser::updateFreezing and
// Browser::updateCoverage do on Linux (linux/common/Browser.cpp).
//
// Freezing: a tab hidden for a while has its page frozen by the engine
// (WKPageSetSummitFrozen; WebCore/page/SummitPageFreezing.h), on
// summit::TabFreezer's schedule (src/core/TabFreezing.h). The engine refuses
// pages with something live (connections, loads, locks, Web Inspector); the
// browser leaves out what its own state rules out (freezeExempt).
//
// Covered windows: the z-order of the desktop's windows says when other
// windows cover all of a browser window, as Chromium's
// NativeWindowOcclusionTrackerWin works it out. Covered for a second, the
// window's shown page stops drawing (WKViewSetIsVisible, as a minimised
// window's page) while its window keeps the last frame; it draws again as
// soon as any of it can be seen.
#include "Browser.h"
#include "LiveFolders.h"
#include "MediaPanel.h"
#include "Mcp.h"
#include "core/Protocol.h"
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKString.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdio>

namespace summit::win {
static Application* owner;

static int64_t nowMs()
{
    return static_cast<int64_t>(GetTickCount64());
}

// SUMMIT_FREEZE_TRACE / SUMMIT_COVERAGE_TRACE name a file the changes are added to.
static void trace(const wchar_t* variable, const std::string& line)
{
    wchar_t file[MAX_PATH] {};
    DWORD length = GetEnvironmentVariableW(variable, file, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    if (FILE* out = _wfopen(file, L"a")) {
        std::fprintf(out, "%llu %s\n", GetTickCount64(), line.c_str());
        std::fclose(out);
    }
}

bool Tab::playingAudio() const
{
    return page && (WKPageGetMediaState(page) & kWKMediaIsPlayingAudio);
}

Tab* Application::findTab(int64_t id) const
{
    for (auto& window : windows)
        if (auto* tab = window->findTab(id); tab && !tab->mirror) return tab;
    return nullptr;
}

// Tabs that stay awake however long they are hidden, as on Linux and air/OS:
// what the user would miss (sound, capture, notifications, Picture in Picture), pinned tabs and pages that are
// not ordinary web pages. Tiles of a split view and link previews are on
// screen (Tab::visible); the engine refuses the rest itself. A tab still
// loading too: while the blocker's lists are prepared its load has not reached
// the engine, which would freeze the empty page and wake it for the load
// without a word.
bool Application::freezeExempt(const Tab& tab) const
{
    if (!tab.page || tab.failed || tab.loading || tab.readerActive || tab.popped || tab.playingAudio() || systemMediaAwake(tab) || tab.capturing() || tab.window.fullscreenTab == &tab)
        return true;
    // A page the user keeps at hand.
    if (const auto* entry = tab.window.strip.Find(tab.id); entry && entry->pinned)
        return true;
    // A debugging client acts in it, or opened it for itself (#738).
    if (mcp && mcp->control(tab))
        return true;
    const auto& url = tab.record.url;
    if (url.empty() || url.starts_with("summit:") || IsExtensionPageURL(url))
        return true;
    const std::string origin = ProtocolOrigin(url);
    const auto permission = profile.sitePermissions.find("notifications");
    if (origin.empty() || permission == profile.sitePermissions.end())
        return false;
    const auto found = permission->second.find(origin);
    return found != permission->second.end() && found->second;
}

void Application::updateFreezing()
{
    owner = this;
    const int64_t now = nowMs();
    int64_t next = 0;
    for (auto& window : windows) {
        for (auto& tab : window->tabs) {
            // No page (not loaded yet, closed) or none running: nothing frozen.
            if (!tab->page || tab->failed || window->closing) {
                tab->freezer.Reset();
                continue;
            }
            const summit::TabFreezer::Facts facts { profile.freezeHiddenTabs, tab->visible && !window->minimized, freezeExempt(*tab) };
            const auto action = tab->freezer.Update(facts, now, freezeTimings);
            if (action != summit::FreezeAction::None) {
                WKPageSetSummitFrozen(tab->page, action == summit::FreezeAction::Freeze, reinterpret_cast<void*>(static_cast<intptr_t>(tab->id)),
                    [](bool frozen, WKStringRef blocker, void* context) {
                        Tab* tab = owner ? owner->findTab(reinterpret_cast<intptr_t>(context)) : nullptr;
                        if (!tab) return;
                        std::string reason = blocker ? utf8(string(blocker)) : std::string();
                        tab->freezer.Answered(frozen, !reason.empty(), nowMs(), owner->freezeTimings);
                        trace(L"SUMMIT_FREEZE_TRACE", "tab " + std::to_string(tab->id) + (frozen ? " frozen" : " awake")
                            + (reason.empty() ? "" : ": " + reason) + " " + tab->record.url + " process " + std::to_string(tab->page ? WKPageGetProcessIdentifier(tab->page) : 0));
                        owner->updateFreezing();
                    });
            }
            if (const int64_t due = tab->freezer.NextCheck(); due && (!next || due < next))
                next = due;
        }
    }
    if (freezeTimer && next == freezeDue) return;
    if (freezeTimer) KillTimer(nullptr, std::exchange(freezeTimer, 0));
    freezeDue = next;
    if (!next) return;
    freezeTimer = SetTimer(nullptr, 0, static_cast<UINT>(std::max<int64_t>(500, next - now)), [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        if (!owner || owner->freezeTimer != timer) return;
        owner->freezeTimer = 0;
        owner->freezeDue = 0;
        owner->updateFreezing();
    });
}

// Whether hwnd hides what is behind it, and where (its visible frame, not
// the invisible resize borders). As Chromium, transparent, partly see-through
// and pop-up windows (menus, tooltips, overlays) are taken not to; the
// taskbar is the pop-up that does.
static bool opaqueWindow(HWND hwnd, RECT& rect)
{
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE), extended = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (extended & WS_EX_TRANSPARENT) return false;
    if (extended & WS_EX_LAYERED) {
        COLORREF key = 0;
        BYTE alpha = 0;
        DWORD flags = 0;
        // Without attributes it draws with UpdateLayeredWindow: per-pixel alpha.
        if (!GetLayeredWindowAttributes(hwnd, &key, &alpha, &flags) || (flags & LWA_COLORKEY) || !(flags & LWA_ALPHA) || alpha != 255)
            return false;
    }
    if (style & WS_POPUP) {
        wchar_t name[32] {};
        GetClassNameW(hwnd, name, static_cast<int>(std::size(name)));
        if (wcscmp(name, L"Shell_TrayWnd") && wcscmp(name, L"Shell_SecondaryTrayWnd")) return false;
    }
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) && !GetWindowRect(hwnd, &rect))
        return false;
    return !IsRectEmpty(&rect);
}

// Nothing of target, or of an area of its inside, can be seen: it is on
// another virtual desktop, or the windows above it (and the edges of the
// screens) hide all of it.
bool coveredWindow(HWND target, const RECT* area)
{
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(target, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return true;
    RECT rect {};
    if (FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) && !GetWindowRect(target, &rect))
        return false;
    if (area) {
        rect = *area;
        MapWindowPoints(target, nullptr, reinterpret_cast<POINT*>(&rect), 2);
    }
    HRGN seen = CreateRectRgnIndirect(&rect);
    HRGN screens = CreateRectRgn(0, 0, 0, 0);
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT area, LPARAM data) -> BOOL {
        HRGN monitor = CreateRectRgnIndirect(area);
        CombineRgn(reinterpret_cast<HRGN>(data), reinterpret_cast<HRGN>(data), monitor, RGN_OR);
        DeleteObject(monitor);
        return TRUE;
    }, reinterpret_cast<LPARAM>(screens));
    int left = CombineRgn(seen, seen, screens, RGN_AND);
    DeleteObject(screens);
    for (HWND above = GetWindow(target, GW_HWNDPREV); above && left != NULLREGION && left != ERROR; above = GetWindow(above, GW_HWNDPREV)) {
        RECT cover {};
        if (!opaqueWindow(above, cover)) continue;
        HRGN region = CreateRectRgnIndirect(&cover);
        left = CombineRgn(seen, seen, region, RGN_DIFF);
        DeleteObject(region);
    }
    DeleteObject(seen);
    return left == NULLREGION;
}

// Windows' events that can change what covers what, from every process
// (WINEVENT_OUTOFCONTEXT: delivered through this thread's message loop).
void Application::watchCoverage()
{
    owner = this;
    if (!coverageHooks.empty()) return;
    static const std::pair<DWORD, DWORD> ranges[] = {
        { EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND },
        { EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND },
        { EVENT_OBJECT_DESTROY, EVENT_OBJECT_REORDER },
        { EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE },
        { EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED },
    };
    for (auto [first, last] : ranges) {
        HWINEVENTHOOK hook = SetWinEventHook(first, last, nullptr,
            [](HWINEVENTHOOK, DWORD, HWND hwnd, LONG object, LONG child, DWORD, DWORD) {
                // Top-level windows only: not carets, cursors or controls.
                if (!owner || !hwnd || object != OBJID_WINDOW || child != CHILDID_SELF || GetAncestor(hwnd, GA_ROOT) != hwnd)
                    return;
                owner->scheduleCoverage();
            }, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (hook) coverageHooks.push_back(hook);
    }
    scheduleCoverage();
}

// The browser quits: nothing more is frozen or watched.
void Application::stopTracking()
{
    for (auto hook : coverageHooks) UnhookWinEvent(hook);
    coverageHooks.clear();
    if (coverageTimer) KillTimer(nullptr, std::exchange(coverageTimer, 0));
    if (freezeTimer) KillTimer(nullptr, std::exchange(freezeTimer, 0));
    owner = nullptr;
}

// A window being dragged moves many times a second: work it out at most
// five times a second, but let a page that is not drawn come back at once.
void Application::scheduleCoverage()
{
    if (coverageTimer) return;
    const bool waiting = std::ranges::any_of(windows, [](const auto& window) { return window->occluded; });
    coverageTimer = SetTimer(nullptr, 0, waiting ? 20 : 200, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        if (!owner || owner->coverageTimer != timer) return;
        owner->coverageTimer = 0;
        owner->checkCoverage();
    });
}

void Application::checkCoverage()
{
    const ULONGLONG now = GetTickCount64();
    for (auto& window : windows) {
        if (!window->hwnd || window->closing) continue;
        // A minimised window's page is hidden already (Window::message, WM_SIZE).
        const bool covered = !IsIconic(window->hwnd) && (sessionLocked || coveredWindow(window->hwnd));
        if (covered == window->covered) continue;
        window->covered = covered;
        if (covered) window->coveredSince = now;
        updateCoverage(*window);
    }
    // Live folders that can be seen again and are due (#737).
    if (live) live->shown();
}

void Application::updateCoverage(Window& window)
{
    static const bool disabled = [] {
        wchar_t value[4] {};
        return GetEnvironmentVariableW(L"SUMMIT_COVERED_DRAWING", value, 4) == 1 && *value == L'1';
    }();
    constexpr ULONGLONG settle = 1000;
    const ULONGLONG now = GetTickCount64();
    bool exempt = window.preview.tab && window.preview.tab->capturing();
    for (auto& tab : window.tabs)
        exempt = exempt || tab->capturing() || (mcp && tab->visible && mcp->control(*tab));
    bool occluded = !disabled && window.covered && !exempt && !window.minimized;
    ULONGLONG recheck = 0;
    if (occluded && !window.occluded && now - window.coveredSince < settle) {
        occluded = false;
        recheck = window.coveredSince + settle - now;
    }
    if (occluded != window.occluded) {
        window.occluded = occluded;
        // The selected tab, the tiles beside it and a link preview. A video in
        // Picture in Picture has a window of its own above all others.
        auto draw = [&](Tab* tab) {
            if (tab && tab->view && tab->visible && !tab->popped && !window.minimized) WKViewSetIsVisible(tab->view.get(), !occluded);
        };
        for (auto& tab : window.tabs) draw(tab.get());
        draw(window.preview.tab.get());
        trace(L"SUMMIT_COVERAGE_TRACE", std::string("window ") + std::to_string(reinterpret_cast<uintptr_t>(window.hwnd))
            + (occluded ? ": page not drawn (covered)" : ": page drawn"));
    }
    KillTimer(window.hwnd, coverageSettleTimer);
    if (recheck) SetTimer(window.hwnd, coverageSettleTimer, static_cast<UINT>(recheck), nullptr);
}
}

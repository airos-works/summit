#include "PictureInPicture.h"
#include "Menu.h"
#include "DialogLook.h"
#include "PageTools.h"
#include "Script.h"
#include "core/SyncVault.h"
#include "ui/PageScripts.h"
#include <WebKit/WKPageFullScreenClient.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKUserContentControllerRef.h>
#include <WebKit/WKUserScriptRef.h>
#include <WebKit/WKView.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <nlohmann/json.hpp>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr wchar_t kClass[] = L"SummitPictureInPicture";
constexpr int kStrip = 34, kEdge = 4;
constexpr UINT_PTR kPoll = 1;
constexpr COLORREF kBack = RGB(24, 26, 28), kOver = RGB(58, 62, 66), kInk = RGB(240, 242, 243);

// The window shows the page's full screen, which is no business of the page's:
// YouTube leaves Picture in Picture when it goes full screen, and so closed
// the window a moment after it opened. This runs in the page's own world, and
// only while its video is out. The name of the event that ends it is a new one
// each time; the last one ends what may be left of the time before.
constexpr char kQuietScript[] = R"js(((name, last) => {
    if (last) visualViewport.dispatchEvent(new Event(last, { cancelable: true }));
    const real = Object.getOwnPropertyDescriptor(Document.prototype, 'fullscreenElement')?.get;
    if (!real) return;
    const old = [];
    let leaving = false;
    const restore = () => {
        for (const [key, own] of old.splice(0)) Object.defineProperty(Document.prototype, key, own);
        for (const type of types) window.removeEventListener(type, changed, true);
        visualViewport.removeEventListener(name, leave);
    };
    const changed = (event) => {
        event.stopImmediatePropagation();
        if (leaving && !real.call(document)) setTimeout(restore);
    };
    const leave = (event) => {
        if (event.cancelable) return restore();
        leaving = true;
        // The change may have been before.
        setTimeout(() => { if (!real.call(document)) restore(); }, 2000);
    };
    const types = ['fullscreenchange', 'webkitfullscreenchange'];
    for (const type of types) window.addEventListener(type, changed, true);
    visualViewport.addEventListener(name, leave);
    for (const [key, value] of Object.entries({ fullscreenElement: null, webkitFullscreenElement: null, webkitCurrentFullScreenElement: null, webkitIsFullScreen: false, fullscreen: false })) {
        const own = Object.getOwnPropertyDescriptor(Document.prototype, key);
        if (!own?.get || !own.configurable) continue;
        old.push([key, own]);
        Object.defineProperty(Document.prototype, key, { ...own, get() { return this === document ? value : own.get.call(this); } });
    }
}))js";

bool validToken(const std::string& token)
{
    return !token.empty() && token.size() <= 20 && token.find_first_not_of("0123456789") == token.npos;
}
}

PictureInPicture::PictureInPicture(Application& app) : fApp(app) { }

PictureInPicture::~PictureInPicture()
{
    if (fWait) KillTimer(nullptr, fWait);
    if (fHwnd) DestroyWindow(fHwnd);
    if (fIcons) DeleteObject(fIcons);
}

void PictureInPicture::message(WKScriptMessageRef message, WKCompletionListenerRef listener, const void*)
{
    if (listener) WKCompletionListenerComplete(listener, adopt(WKStringCreateWithUTF8CString("")).get());
    auto* app = Application::shared;
    auto frame = WKScriptMessageGetFrameInfo(message);
    auto page = frame ? WKFrameInfoGetPage(frame) : nullptr;
    auto body = WKScriptMessageGetBody(message);
    if (!app || !app->pip || !page || !body || WKGetTypeID(body) != WKStringGetTypeID() || WKStringGetLength(static_cast<WKStringRef>(body)) > 200) return;
    const auto json = nlohmann::json::parse(utf8(string(static_cast<WKStringRef>(body))), nullptr, false);
    if (!json.is_object() || !json.contains("type") || !json["type"].is_string()) return;
    const auto type = json["type"].get<std::string>();
    const auto token = json.contains("token") && json["token"].is_string() ? json["token"].get<std::string>() : std::string();
    auto& pip = *app->pip;
    for (auto& window : app->windows)
        for (auto& tab : window->tabs) {
            if (tab->page != page) continue;
            // Only a page the person sees starts one.
            if (type == "enter" && window->onScreen(*tab)) pip.enter(*tab, token, frame);
            else if (type == "exit" && pip.shows(*tab)) pip.end();
            else if (type == "context" && validToken(token)) pip.fContext = { tab->id, token, adopt(static_cast<WKFrameInfoRef>(WKRetain(frame))), GetTickCount64() };
            return;
        }
}

Tab* PictureInPicture::tab() const
{
    for (const auto& window : fApp.windows)
        if (auto* found = window->findTab(fTab)) return found;
    return nullptr;
}

int PictureInPicture::px(int value) const { return MulDiv(value, fDpi, 96); }

void PictureInPicture::run(Tab& tab, const std::string& script, WKPageEvaluateJavaScriptFunction answered)
{
    if (tab.page) runInWorld(tab.page, fFrame.get(), kPageWorld, script, this, answered);
}

void PictureInPicture::toggle(Tab& tab)
{
    if (shows(tab)) return end();
    if (!tab.page || tab.failed) return;
    askWorld(tab, wide(kPageWorld).c_str(), kLargestVideoScript, [](Tab& tab, std::optional<std::string> token) {
        auto* app = Application::shared;
        if (!app || !app->pip) return;
        if (token && validToken(*token)) app->pip->enter(tab, *token, nullptr);
        else tab.window.showToast(L"There is no video on this page to show in Picture in Picture.");
    });
}

bool PictureInPicture::contextVideo(const Tab& tab) const
{
    return fContext.tab == tab.id && GetTickCount64() - fContext.time < 2000;
}

bool PictureInPicture::enterContext(Tab& tab)
{
    if (fContext.tab != tab.id) return false;
    auto context = std::exchange(fContext, {});
    enter(tab, context.token, context.frame.get());
    return true;
}

bool PictureInPicture::waiting(const Tab& tab) const
{
    return fWait && fTab == tab.id && !fHwnd;
}

// The page did not come, or came: a tab that was left is hidden now.
void PictureInPicture::waited()
{
    if (fWait) KillTimer(nullptr, std::exchange(fWait, 0));
    if (fHwnd) return;
    auto* asked = tab();
    fTab = 0;
    fAsked = 0;
    if (asked) {
        // A late answer of the page would find nobody.
        run(*asked, "globalThis.summitPicture?.leave()");
        if (asked->page) WKPageRequestExitFullScreen(asked->page);
        asked->show(asked->window.onScreen(*asked) && !asked->window.minimized);
    }
    fFrame.reset();
}

void PictureInPicture::cancel(const Tab& tab)
{
    if (waiting(tab)) waited();
}

void PictureInPicture::enter(Tab& tab, const std::string& token, WKFrameInfoRef frame, bool automatic)
{
    if (!validToken(token) || !tab.page || tab.failed) return;
    // One video at a time.
    if (fWait) waited();
    if (fHwnd) close(true);
    if (!automatic) fApp.tools->pictureByHand(tab);
    else fWait = SetTimer(nullptr, 0, 3000, [](HWND, UINT, UINT_PTR, DWORD) {
        auto* app = Application::shared;
        if (!app || !app->pip || !app->pip->fWait) return;
        app->pip->waited();
        app->tools->pictureClosed(false);
    });
    fTab = tab.id;
    fFrame = frame ? adopt(static_cast<WKFrameInfoRef>(WKRetain(frame))) : nullptr;
    fAsked = GetTickCount64();
    fAspect = 16. / 9;
    // The answer to the script says the shape; the engine asks fullscreen().
    // The video itself is not the full screen element, as the engine would
    // then keep its own controls over it.
    const auto last = fQuietTab == tab.id ? fQuiet : std::string();
    fQuietTab = tab.id;
    fQuiet = "q" + sync::Hex(sync::RandomBytes(16));
    const auto quiet = adopt(WKStringCreateWithUTF8CString((std::string(kQuietScript) + "('" + fQuiet + "', '" + last + "')").c_str()));
    if (fFrame) WKPageEvaluateJavaScriptInFrame(tab.page, fFrame.get(), quiet.get(), nullptr, nullptr);
    else WKPageEvaluateJavaScriptInMainFrame(tab.page, quiet.get(), nullptr, nullptr);
    run(tab, "((v) => { const noisy = () => visualViewport.dispatchEvent(new Event('" + fQuiet + "')); if (!v) { noisy(); return ''; }" R"(
        const had = v.getAttribute('popover'), root = v.getRootNode(), sheet = new CSSStyleSheet();
        // A sheet and not the element's style: players write theirs again
        // whenever the page changes its size, which would undo it.
        sheet.replaceSync('video:popover-open:not(#a#b#c) { position: fixed !important; display: block !important;'
            + 'visibility: visible !important; opacity: 1 !important; inset: 0 !important; width: 100vw !important; height: 100vh !important; min-width: 0 !important;'
            + 'min-height: 0 !important; max-width: none !important; max-height: none !important; margin: 0 !important; padding: 0 !important; border: 0 !important;'
            + 'transform: none !important; translate: none !important; scale: none !important; rotate: none !important; clip-path: none !important; filter: none !important;'
            + 'transition: none !important; object-fit: contain !important; background: black !important; border-radius: 0 !important; z-index: 2147483647 !important }');
        const page = new CSSStyleSheet();
        page.replaceSync(':root, body { overflow: hidden !important }');
        // Above everything, also out of a transformed or clipped player. Going
        // full screen closes it, and so does a page that moves its player.
        const raise = () => { try { if (!v.matches(':popover-open')) { v.setAttribute('popover', 'manual'); v.showPopover(); } } catch { } };
        let raising = 0;
        document.documentElement.requestFullscreen().then(() => {
            if (globalThis.summitPicture?.video !== v) return;
            root.adoptedStyleSheets.push(sheet);
            document.adoptedStyleSheets.push(page);
            raise();
            raising = setInterval(raise, 200);
            v.dispatchEvent(new Event('enterpictureinpicture', { bubbles: true }));
        }).catch(noisy);
        globalThis.summitPicture = { video: v, leave() {
            delete globalThis.summitPicture;
            noisy();
            clearInterval(raising);
            try { v.hidePopover(); } catch { }
            if (had === null) v.removeAttribute('popover'); else v.setAttribute('popover', had);
            root.adoptedStyleSheets = root.adoptedStyleSheets.filter((other) => other !== sheet);
            document.adoptedStyleSheets = document.adoptedStyleSheets.filter((other) => other !== page);
            v.dispatchEvent(new Event('leavepictureinpicture', { bubbles: true }));
        } };
        return String(v.videoWidth / v.videoHeight || '');)" " })(document.querySelector('video[data-summit-pip=\"" + token + "\"]'))",
        [](WKTypeRef result, WKErrorRef, void*) {
            auto* app = Application::shared;
            if (!app || !app->pip || !result || WKGetTypeID(result) != WKStringGetTypeID()) return;
            auto& pip = *app->pip;
            const double shape = std::atof(utf8(string(static_cast<WKStringRef>(result))).c_str());
            if (shape < .2 || shape > 5 || shape == pip.fAspect) return;
            pip.fAspect = shape;
            if (!pip.fHwnd) return;
            RECT rect;
            GetWindowRect(pip.fHwnd, &rect);
            SendMessageW(pip.fHwnd, WM_SIZING, WMSZ_RIGHT, LPARAM(&rect));
            SetWindowPos(pip.fHwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        });
}

bool PictureInPicture::fullscreen(Tab& tab, bool enter)
{
    if (tab.id != fTab) return false;
    if (enter) {
        if (!fAsked || GetTickCount64() - fAsked > 5000 || !tab.child) return false;
        fAsked = 0;
        open(tab);
        if (fWait && fHwnd) waited();
        return fHwnd;
    }
    if (!fHwnd) return false;
    close(true);
    fApp.tools->pictureClosed(false);
    return true;
}

void PictureInPicture::open(Tab& tab)
{
    auto instance = GetModuleHandleW(nullptr);
    static const bool registered = [&] {
        WNDCLASSW type {};
        type.lpfnWndProc = procedure;
        type.hInstance = instance;
        type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = kClass;
        return RegisterClassW(&type) != 0;
    }();
    if (!registered) return;
    // The first one at the bottom right of the window's screen.
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromWindow(tab.window.hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
    const int dpi = GetDpiForWindow(tab.window.hwnd);
    auto scaled = [&](int value) { return MulDiv(value, dpi, 96); };
    if (IsRectEmpty(&fPlace) || !MonitorFromRect(&fPlace, MONITOR_DEFAULTTONULL)) {
        const int width = scaled(420), height = int(width / fAspect) + scaled(kStrip + kEdge);
        fPlace = { monitor.rcWork.right - width - scaled(24), monitor.rcWork.bottom - height - scaled(24), monitor.rcWork.right - scaled(24), monitor.rcWork.bottom - scaled(24) };
    }
    const auto title = label(tab) + L"  —  Picture in Picture";
    fHwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, kClass, title.c_str(), WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN,
        fPlace.left, fPlace.top, fPlace.right - fPlace.left, fPlace.bottom - fPlace.top, nullptr, nullptr, instance, this);
    if (!fHwnd) return;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(fHwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
    DwmSetWindowAttribute(fHwnd, 33, &corner, sizeof(corner));
    fTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, fHwnd, nullptr, instance, nullptr);
    tipTheme(fTip, true);
    constexpr const wchar_t* names[] = { L"Back 10 seconds", L"Pause", L"Forward 10 seconds", L"Mute", L"Back to tab", L"Close" };
    for (unsigned i = 0; i < 6; ++i) {
        fButtons[i] = CreateWindowExW(0, L"BUTTON", names[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(i + 1)), instance, nullptr);
        TOOLINFOW tool { sizeof(TOOLINFOW), TTF_IDISHWND | TTF_SUBCLASS, fHwnd, UINT_PTR(fButtons[i]) };
        tool.lpszText = const_cast<wchar_t*>(names[i]);
        SendMessageW(fTip, TTM_ADDTOOLW, 0, LPARAM(&tool));
    }
    fPaused = fMuted = false;
    fDpi = GetDpiForWindow(fHwnd);
    const bool focused = GetFocus() == tab.child || IsChild(tab.child, GetFocus());
    tab.popped = true;
    WKViewSetIsInWindow(tab.view.get(), true);
    // It draws also while other windows cover the browser's (updateCoverage).
    WKViewSetIsVisible(tab.view.get(), true);
    WKViewSetParentWindow(tab.view.get(), fHwnd);
    if (GetParent(tab.child) != fHwnd) SetParent(tab.child, fHwnd);
    layout();
    ShowWindow(tab.child, SW_SHOWNA);
    ShowWindow(fHwnd, SW_SHOWNOACTIVATE);
    if (focused) SetFocus(tab.window.hwnd);
    SetTimer(fHwnd, kPoll, 700, nullptr);
    tab.window.invalidate();
}

// The video's page goes back to its tab.
void PictureInPicture::close(bool tabStays)
{
    auto* shown = tab();
    auto window = std::exchange(fHwnd, nullptr);
    if (window) GetWindowRect(window, &fPlace);
    if (shown && shown->popped) {
        shown->popped = false;
        if (shown->view) {
            WKViewSetParentWindow(shown->view.get(), shown->window.hwnd);
            if (GetParent(shown->child) != shown->window.hwnd) SetParent(shown->child, shown->window.hwnd);
        }
        if (tabStays) {
            run(*shown, "globalThis.summitPicture?.leave()");
            shown->show(shown->window.onScreen(*shown) && !shown->window.minimized);
            shown->window.invalidate();
        }
    }
    fTab = 0;
    fFrame.reset();
    if (window) DestroyWindow(window);
}

void PictureInPicture::end(bool byPerson)
{
    auto* shown = tab();
    if (!fHwnd) return;
    // The engine leaves full screen and says so; a page that is stuck must
    // not keep the window.
    const auto page = shown ? shown->page : nullptr;
    close(true);
    fApp.tools->pictureClosed(byPerson);
    if (page) WKPageRequestExitFullScreen(page);
}

void PictureInPicture::back()
{
    auto* shown = tab();
    end();
    if (!shown) return;
    shown->window.selectTab(shown->id);
    if (IsIconic(shown->window.hwnd)) ShowWindow(shown->window.hwnd, SW_RESTORE);
    SetForegroundWindow(shown->window.hwnd);
}

void PictureInPicture::gone(Tab& tab)
{
    if (fContext.tab == tab.id) fContext = {};
    if (fTab != tab.id) return;
    if (fWait) KillTimer(nullptr, std::exchange(fWait, 0));
    close(false);
    if (fApp.tools) fApp.tools->pictureClosed(false);
}

void PictureInPicture::video(const char* command)
{
    auto* shown = tab();
    if (!shown) return;
    run(*shown, R"(((c) => { const v = globalThis.summitPicture?.video; if (!v?.isConnected) return '';
        const move = (by) => { if (Number.isFinite(v.duration)) v.currentTime = Math.max(0, Math.min(v.duration, v.currentTime + by)); };
        if (c === 'play') { if (v.paused) v.play().catch(() => {}); else v.pause(); }
        else if (c === 'back') move(-10);
        else if (c === 'skip') move(10);
        else if (c === 'mute') v.muted = !v.muted;
        else if (c === 'louder') { v.muted = false; v.volume = Math.min(1, v.volume + .1); }
        else if (c === 'quieter') v.volume = Math.max(0, v.volume - .1);
        return (v.paused ? 'p' : '-') + (v.muted || !v.volume ? 'm' : '-'); })(')" + std::string(command) + "')",
        [](WKTypeRef result, WKErrorRef, void*) {
            auto* app = Application::shared;
            if (!app || !app->pip || !app->pip->fHwnd || !result || WKGetTypeID(result) != WKStringGetTypeID()) return;
            auto& pip = *app->pip;
            const auto state = string(static_cast<WKStringRef>(result));
            // The video left the page.
            if (state.size() != 2) return pip.end();
            const bool paused = state[0] == L'p', muted = state[1] == L'm';
            if (std::exchange(pip.fPaused, paused) != paused) {
                SetWindowTextW(pip.fButtons[Play - 1], paused ? L"Play" : L"Pause");
                InvalidateRect(pip.fButtons[Play - 1], nullptr, FALSE);
            }
            if (std::exchange(pip.fMuted, muted) != muted) {
                SetWindowTextW(pip.fButtons[Mute - 1], muted ? L"Unmute" : L"Mute");
                InvalidateRect(pip.fButtons[Mute - 1], nullptr, FALSE);
            }
        });
}

// Keys pressed in the window, wherever the focus is.
bool PictureInPicture::key(const MSG& msg)
{
    if (!fHwnd || GetAncestor(msg.hwnd, GA_ROOT) != fHwnd) return false;
    if (msg.message != WM_KEYDOWN) return false;
    const auto focus = GetDlgCtrlID(GetFocus());
    const bool button = GetParent(GetFocus()) == fHwnd && focus >= Rewind && focus <= Close;
    if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) {
        const bool out = msg.wParam == 'W' || (msg.wParam == 'P' && GetKeyState(VK_SHIFT) < 0);
        if (GetKeyState(VK_CONTROL) >= 0) return false;
        if (out) end(true);
        else if (auto* shown = tab()) return shown->window.handle(const_cast<MSG&>(msg));
        return true;
    }
    switch (msg.wParam) {
    case VK_SPACE: case VK_RETURN:
        if (button) SendMessageW(fHwnd, WM_COMMAND, focus, 0);
        else video("play");
        return true;
    case VK_TAB: case VK_F6: {
        const bool before = GetKeyState(VK_SHIFT) < 0;
        if (auto next = GetNextDlgTabItem(fHwnd, button ? GetFocus() : nullptr, before)) SetFocus(next);
        return true;
    }
    case VK_LEFT: video("back"); return true;
    case VK_RIGHT: video("skip"); return true;
    case VK_UP: video("louder"); return true;
    case VK_DOWN: video("quieter"); return true;
    case 'M': video("mute"); return true;
    case VK_ESCAPE: end(true); return true;
    }
    return false;
}

void PictureInPicture::rescale(int dpi, const RECT& rect)
{
    fDpi = dpi;
    if (fIcons) DeleteObject(std::exchange(fIcons, nullptr));
    if (auto* shown = tab(); shown && shown->page) WKPageSetCustomBackingScaleFactor(shown->page, dpi / 96.);
    SetWindowPos(fHwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void PictureInPicture::layout()
{
    RECT client;
    GetClientRect(fHwnd, &client);
    const int size = px(kStrip - 4), top = px(2);
    int left = px(kEdge);
    for (unsigned i = 0; i < 4; ++i, left += size + px(2)) MoveWindow(fButtons[i], left, top, size, size, TRUE);
    MoveWindow(fButtons[Close - 1], client.right - px(kEdge) - size, top, size, size, TRUE);
    MoveWindow(fButtons[Back - 1], client.right - px(kEdge) - 2 * size - px(2), top, size, size, TRUE);
    if (auto* shown = tab(); shown && shown->child)
        SetWindowPos(shown->child, nullptr, px(kEdge), px(kStrip), std::max<int>(1, client.right - 2 * px(kEdge)), std::max<int>(1, client.bottom - px(kStrip + kEdge)),
            SWP_NOZORDER | SWP_NOACTIVATE);
}

void PictureInPicture::paintButton(const DRAWITEMSTRUCT& item)
{
    const auto id = item.CtlID;
    POINT point;
    GetCursorPos(&point);
    const bool over = WindowFromPoint(point) == item.hwndItem;
    auto brush = CreateSolidBrush(item.itemState & ODS_SELECTED ? RGB(80, 86, 90) : over ? kOver : kBack);
    FillRect(item.hDC, &item.rcItem, brush);
    DeleteObject(brush);
    if (!fIcons) fIcons = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, iconFace());
    const wchar_t* glyph = id == Rewind ? L"\uEB9E" : id == Play ? fPaused ? L"\uE768" : L"\uE769" : id == Skip ? L"\uEB9D"
        : id == Mute ? fMuted ? L"\uE74F" : L"\uE767" : id == Back ? L"\uE8A7" : L"\uE8BB";
    SelectObject(item.hDC, fIcons);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, kInk);
    auto rect = item.rcItem;
    DrawTextW(item.hDC, glyph, 1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        brush = CreateSolidBrush(RGB(113, 207, 193));
        for (int i = 0; i < px(2); ++i) {
            FrameRect(item.hDC, &rect, brush);
            InflateRect(&rect, -1, -1);
        }
        DeleteObject(brush);
    }
}

LRESULT CALLBACK PictureInPicture::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<PictureInPicture*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || (msg != WM_NCCALCSIZE && self->fHwnd != hwnd)) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT PictureInPicture::handle(UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_NCCALCSIZE: return 0;
    case WM_NCACTIVATE: return DefWindowProcW(fHwnd, msg, w, -1);
    case WM_NCHITTEST: {
        RECT rect;
        GetWindowRect(fHwnd, &rect);
        const POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        const int edge = px(kEdge + 2), corner = px(14);
        const bool left = point.x < rect.left + edge, right = point.x >= rect.right - edge, top = point.y < rect.top + px(3), bottom = point.y >= rect.bottom - edge;
        const bool nearLeft = point.x < rect.left + corner, nearRight = point.x >= rect.right - corner;
        const bool nearTop = point.y < rect.top + corner, nearBottom = point.y >= rect.bottom - corner;
        if ((top && nearLeft) || (left && nearTop)) return HTTOPLEFT;
        if ((top && nearRight) || (right && nearTop)) return HTTOPRIGHT;
        if ((bottom && nearLeft) || (left && nearBottom)) return HTBOTTOMLEFT;
        if ((bottom && nearRight) || (right && nearBottom)) return HTBOTTOMRIGHT;
        return left ? HTLEFT : right ? HTRIGHT : top ? HTTOP : bottom ? HTBOTTOM : HTCAPTION;
    }
    case WM_NCLBUTTONDBLCLK: return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { px(240), px(100) };
        return 0;
    case WM_SIZING: {
        // Keeps the video's shape.
        auto& rect = *reinterpret_cast<RECT*>(l);
        const int across = 2 * px(kEdge), down = px(kStrip + kEdge);
        if (w == WMSZ_TOP || w == WMSZ_BOTTOM) rect.right = rect.left + std::max(px(240), int((rect.bottom - rect.top - down) * fAspect) + across);
        const int height = int((rect.right - rect.left - across) / fAspect) + down;
        if (w == WMSZ_TOP || w == WMSZ_TOPLEFT || w == WMSZ_TOPRIGHT) rect.top = rect.bottom - height;
        else rect.bottom = rect.top + height;
        return TRUE;
    }
    case WM_SIZE: layout(); return 0;
    case WM_DPICHANGED: rescale(HIWORD(w), *reinterpret_cast<RECT*>(l)); return 0;
    case WM_ERASEBKGND: {
        RECT client;
        GetClientRect(fHwnd, &client);
        SetDCBrushColor(HDC(w), kBack);
        FillRect(HDC(w), &client, HBRUSH(GetStockObject(DC_BRUSH)));
        return 1;
    }
    case WM_DRAWITEM: paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_SETCURSOR:
        // The button under the pointer.
        for (auto button : fButtons) InvalidateRect(button, nullptr, FALSE);
        break;
    case WM_TIMER:
        // Windows does not tell this window that its screen's scale changed;
        // the tab's window knows when it is on the same one.
        if (auto* shown = tab(); shown && MonitorFromWindow(shown->window.hwnd, MONITOR_DEFAULTTONEAREST) == MonitorFromWindow(fHwnd, MONITOR_DEFAULTTONEAREST)
            && int(GetDpiForWindow(shown->window.hwnd)) != fDpi) {
            const int dpi = GetDpiForWindow(shown->window.hwnd);
            RECT rect;
            GetWindowRect(fHwnd, &rect);
            MONITORINFO monitor { sizeof(monitor) };
            GetMonitorInfoW(MonitorFromWindow(fHwnd, MONITOR_DEFAULTTONEAREST), &monitor);
            const auto& work = monitor.rcWork;
            const int width = std::min<int>(MulDiv(rect.right - rect.left, dpi, fDpi), work.right - work.left), height = std::min<int>(MulDiv(rect.bottom - rect.top, dpi, fDpi), work.bottom - work.top);
            const int left = std::clamp<int>(rect.right - width, work.left, work.right - width), top = std::clamp<int>(rect.bottom - height, work.top, work.bottom - height);
            rescale(dpi, { left, top, left + width, top + height });
        }
        video("");
        return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case Rewind: video("back"); break;
        case Play: video("play"); break;
        case Skip: video("skip"); break;
        case Mute: video("mute"); break;
        case Back: back(); break;
        case Close: end(true); break;
        }
        return 0;
    case WM_CLOSE: end(true); return 0;
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}
}

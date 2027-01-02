#include "PageTools.h"
#include "PageSource.h"
#include "PageTweaks.h"
#include "ReplaceBar.h"
#include "ResponsiveDesign.h"
#include "GroupPanel.h"
#include "MainThread.h"
#include "MediaPanel.h"
#include "Menu.h"
#include "Palette.h"
#include "PictureInPicture.h"
#include "Script.h"
#include "core/PageMinimap.h"
#include "core/ScrollChrome.h"
#include "core/SyncVault.h"
#include "ui/PageScripts.h"
#include "core/SelectionSearch.h"
#include <WebKit/WKMutableArray.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKUserScriptRef.h>
#include <ctime>
#include <commctrl.h>
#include "WebsiteColors.h"
#include <dwmapi.h>
#include <nlohmann/json.hpp>
#include <windowsx.h>

namespace summit::win {
namespace {
template<typename Call> Call engineCall(const char* name)
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
    return engine ? reinterpret_cast<Call>(GetProcAddress(engine, name)) : nullptr;
}
// engine/windows/page-tools.patch. An engine without them has no page tools.
const auto setScript = engineCall<void (*)(WKUserContentControllerRef, WKStringRef world, WKStringRef handler, WKStringRef source, bool allFrames, WKScriptMessageHandlerCallback, const void*)>("WKSummitSetWorldScript");
const auto setSheet = engineCall<void (*)(WKUserContentControllerRef, WKStringRef world, WKStringRef source, WKArrayRef patterns)>("WKSummitSetUserStyleSheet");
const auto setBackground = engineCall<void (*)(WKPageRef, bool set, uint8_t red, uint8_t green, uint8_t blue)>("WKSummitPageSetBackgroundColor");

const auto evaluateInFrame = engineCall<void (*)(WKPageRef, WKFrameInfoRef, WKStringRef world, WKStringRef script, void*, WKPageEvaluateJavaScriptFunction)>("WKSummitEvaluateJavaScriptInFrameWorld");

Owned<WKStringRef> text(const char* value) { return adopt(WKStringCreateWithUTF8CString(value)); }

// Page Tweaks: each site its own style sheet, so its own world.
constexpr const char* kTweakWorld = "summit-page-tweaks-";
enum Tool : size_t { Scrolling, Selecting, Darkening, Pictures, Colouring };
}

const PageTools::Script PageTools::scripts[] = {
    { scrollchrome::kWorldName, scrollchrome::kHandlerName, scrollchrome::kScript, scrollchrome::kStopScript, false, &PageTools::scrolled },
    { selectionsearch::kWorldName, selectionsearch::kHandlerName, selectionsearch::kScript, selectionsearch::kStopScript, true, &PageTools::selected },
    { darkpages::kWorldName, darkpages::kHandlerName, darkpages::kScript, darkpages::kStopScript, true, &PageTools::looked },
    { autopip::kWorldName, autopip::kHandlerName, autopip::kScript, autopip::kStopScript, true, &PageTools::video },
    { websitecolors::kWorldName, websitecolors::kHandlerName, websitecolors::kScript, websitecolors::kStopScript, false, &PageTools::coloured },
};

PageKind pageKind(const Tab& tab)
{
    return tab.window.tor ? PageKind::Tor : tab.apart() ? PageKind::Private : PageKind::Ordinary;
}

void setWorldScript(WKUserContentControllerRef controller, const char* world, const char* handler, const std::string& source, WKScriptMessageHandlerCallback callback, const void* context)
{
    if (setScript) setScript(controller, text(world).get(), text(handler).get(), text(source.c_str()).get(), true, callback, context);
}

bool runInWorld(WKPageRef page, WKFrameInfoRef frame, const char* world, const std::string& script, void* context, WKPageEvaluateJavaScriptFunction answered)
{
    if (!evaluateInFrame) return false;
    evaluateInFrame(page, frame, text(world).get(), text(script.c_str()).get(), context, answered);
    return true;
}

PageTools::PageTools(Application& app)
    : fApp(app), fDark(darkMode()), fMinimap(app.profile.pageMinimap)
{
}

PageTools::~PageTools() = default;

template<typename Call> void PageTools::eachPage(Call call)
{
    for (const auto& window : fApp.windows) {
        for (const auto& tab : window->tabs)
            if (tab->page) call(*tab);
        if (auto* preview = window->preview.tab.get(); preview && preview->page) call(*preview);
    }
}

bool PageTools::on(size_t script, PageKind kind) const
{
    const auto& profile = fApp.profile;
    switch (script) {
    case Scrolling: return profile.hideToolbarWhileScrolling;
    case Selecting: return profile.selectionSearchButton;
    case Darkening: return darkpages::Active(profile.darkPages, fDark, kind == PageKind::Tor);
    case Colouring: return profile.useWebsiteColors && kind == PageKind::Ordinary;
    default: return profile.autoPictureInPicture.enabled;
    }
}

void PageTools::install(WKUserContentControllerRef ref, PageKind kind)
{
    auto known = std::ranges::find(fControllers, ref, &Controller::ref);
    const bool again = known != fControllers.end();
    if (!again) {
        known = fControllers.insert(known, { ref, kind });
        known->channel = "c" + sync::Hex(sync::RandomBytes(16));
    } else {
        std::ranges::fill(known->on, false);
        known->tweaked.clear();
    }
    // The engine has encrypted media of its own and reports what it refuses. In
    // a Tor window pages find no such functions, as in Tor Browser.
    const auto page = StandInsForPages(false, false, true, known->channel).page;
    WKUserContentControllerAddUserScript(ref, adopt(WKUserScriptCreateWithSource(text(page.c_str()).get(), kWKInjectAtDocumentStart, false)).get());
    setWorldScript(ref, kPageWorld, "summitPip", {}, PictureInPicture::message);
    setWorldScript(ref, kPageWorld, autopip::kHandlerName, {}, message, &scripts[Pictures]);
    standIns(*known);
    update(*known, again);
    sheets(*known);
}

// The page scripts of kPageWorld. Its handlers stay, for the open pages.
void PageTools::standIns(const Controller& controller)
{
    setWorldScript(controller.ref, kPageWorld, "summitPage", StandInsForPages(false, false, true, controller.channel).browser + (controller.on[Pictures] ? autopip::kScript : ""),
        [](WKScriptMessageRef, WKCompletionListenerRef listener, const void*) { if (listener) WKCompletionListenerComplete(listener, text("").get()); });
}

// Only what changed: a handler that is taken away and put back is dead for
// the scripts of open pages. again: that happened to all of them.
void PageTools::update(Controller& controller, bool again)
{
    for (size_t i = 0; setScript && i < std::size(scripts); ++i) {
        const auto& script = scripts[i];
        const bool now = on(i, controller.kind);
        if (std::exchange(controller.on[i], now) == now) continue;
        if (i == Pictures) standIns(controller);
        else setScript(controller.ref, text(script.world).get(), text(script.handler).get(), now ? text(script.source).get() : nullptr, script.allFrames, message, &script);
        // Open pages follow without loading again.
        const auto world = wide(script.world);
        eachPage([&](Tab& tab) {
            if (pageKind(tab) != controller.kind) return;
            if (!now || again) askWorld(tab, world.c_str(), script.stop, {});
            if (now) askWorld(tab, world.c_str(), script.source, {});
        });
    }
}

void PageTools::changed()
{
    if (fMinimap != fApp.profile.pageMinimap) {
        fMinimap = fApp.profile.pageMinimap;
        eachPage([this](Tab& tab) {
            if (!tab.window.tor && ownWorlds())
                askWorld(tab, wide(minimap::kWorldName).c_str(), fMinimap ? minimap::kScript : minimap::kStopScript, {});
        });
    }
    fDark = darkMode();
    for (auto& controller : fControllers) {
        update(controller);
        sheets(controller);
    }
    eachPage([this](Tab& tab) { applyBackground(tab); });
    for (const auto& window : fApp.windows) {
        if (!fApp.profile.hideToolbarWhileScrolling) window->showBars();
        window->invalidate();
        if (!fApp.profile.selectionSearchButton) window->hideSearchButton();
    }
}

void PageTools::appearanceChanged()
{
    if (darkMode() != fDark) changed();
}

void PageTools::message(WKScriptMessageRef message, WKCompletionListenerRef listener, const void* context)
{
    if (listener) WKCompletionListenerComplete(listener, text("").get());
    auto* app = Application::shared;
    auto frame = WKScriptMessageGetFrameInfo(message);
    auto page = frame ? WKFrameInfoGetPage(frame) : nullptr;
    auto body = WKScriptMessageGetBody(message);
    if (!app || !app->tools || !page || !body || WKGetTypeID(body) != WKStringGetTypeID() || WKStringGetLength(static_cast<WKStringRef>(body)) > 65536) return;
    Tab* sender = nullptr;
    app->tools->eachPage([&](Tab& tab) { if (tab.page == page) sender = &tab; });
    const auto& script = *static_cast<const Script*>(context);
    // The last words of a script whose setting was just turned off.
    if (sender && !sender->window.closing && app->tools->on(size_t(&script - scripts), pageKind(*sender)))
        (app->tools.get()->*script.said)(*sender, utf8(string(static_cast<WKStringRef>(body))), frame);
}

void PageTools::created(Tab& tab)
{
    applyBackground(tab);
}

void PageTools::starting(Tab& tab)
{
    applyBackground(tab);
    if (tab.window.tab() != &tab) return;
    tab.window.revealBars();
    tab.window.hideSearchButton();
}

void PageTools::committed(Tab& tab)
{
    if (fMinimap && !tab.window.tor && ownWorlds())
        askWorld(tab, wide(minimap::kWorldName).c_str(), minimap::kScript, {});
    fPictures.PageGone(uint64_t(tab.id));
    fFrames.erase(tab.id);
    applyBackground(tab);
    pageTweaksArrived(tab);
    // The next page of a site mostly has the same; another site's has not.
    if (auto host = AddressHost(tab.record.url); host != tab.colorHost) {
        tab.colorHost = std::move(host);
        coloured(tab, {}, nullptr);
    }
}

void PageTools::coloured(Tab& tab, const std::string& said, WKFrameInfoRef)
{
    const auto color = websitecolors::parse(said);
    if (std::exchange(tab.siteColor, color) != color && tab.window.tab() == &tab) tab.window.invalidate();
}

void PageTools::gone(Tab& tab)
{
    fPictures.PageGone(uint64_t(tab.id));
    fFrames.erase(tab.id);
    pageTweaksGone(tab);
    if (tab.window.tab() == &tab) tab.window.hideSearchButton();
    // The last private page takes what was found out about its sites along.
    const auto kind = pageKind(tab);
    if (kind == PageKind::Ordinary) return;
    bool others = false;
    eachPage([&](Tab& other) { others |= &other != &tab && pageKind(other) == kind; });
    if (others) return;
    pagesource::forget(kind);
    if (kind != PageKind::Private || !fPrivate.Size()) return;
    fPrivate.Clear();
    applySheets(PageKind::Private);
}

// ------------------------------------------------- the toolbar and scrolling

void PageTools::scrolled(Tab& tab, const std::string& said, WKFrameInfoRef)
{
    if (tab.window.tab() != &tab) return;
    if (const auto position = scrollchrome::ParseMessage(said)) tab.window.pageScrolled(*position);
}

// The bars above the page's notices, without them.
int Window::barsHeight() const
{
    RECT client {};
    if (replacing) GetClientRect(hwnd, &client);
    return px((vertical() || compact ? 0 : 38) + (finding ? 88 : 50) - (addressInside() ? 50 : 0) + (replacing ? replacing->height(client.right) : 0) + (responsive ? responsive->height() : 0)) + bookmarksRow();
}

// The keyboard, a menu, a list or a drag needs them, or the pointer is at the
// window's top edge, on its title bar, or on the bars while they are there.
bool Window::barsInUse() const { return barsHeld() || pointerAtBars(); }

bool Window::barsHeld() const
{
    if (finding || replacing || editing || drag.key || drag.resizing || media || panel || asking || (palette && palette->visible())) return true;
    const auto focus = GetFocus();
    if (focus == address || focus == find || (rowName && focus == rowName) || (focus == hwnd && focusKey)) return true;
    GUITHREADINFO thread { sizeof(thread) };
    if (GetGUIThreadInfo(GetCurrentThreadId(), &thread) && (thread.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE))) return true;
    return false;
}

bool Window::pointerAtBars() const
{
    POINT point;
    if (!GetCursorPos(&point) || GetAncestor(WindowFromPoint(point), GA_ROOT) != hwnd) return false;
    ScreenToClient(hwnd, &point);
    return point.y < (scrolled.Hidden() ? px(2) : barsHeight());
}

void Window::pageScrolled(const scrollchrome::Position& position)
{
    if (!app.profile.hideToolbarWhileScrolling || addressInside() || reveal.hides() || fullscreen || minimized || closing || !tab() || tab()->popped) return;
    scrolled.SetHeight(barsHeight() * 96. / dpi);
    bool changed = scrolled.SetNeeded(barsInUse());
    changed |= scrolled.Scrolled(position, int64_t(GetTickCount64()));
    if (changed) slideBars();
}

// Back with a slide, or (showBars) at once: a menu or a field opens there.
void Window::revealBars()
{
    if (scrolled.Show()) slideBars();
}

void Window::showBars()
{
    scrolled.Show();
    if (lift) placeBars(0);
}

void Window::placeBars(int up)
{
    KillTimer(hwnd, slideTimer);
    slide = {};
    lift = up;
    layout();
    invalidate();
}

void Window::slideBars()
{
    const int target = scrolled.Hidden() ? barsHeight() : 0;
    if (target == lift) return;
    hideSearchButton();
    BOOL animated = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animated, 0);
    if (!animated || minimized || !IsWindowVisible(hwnd)) return placeBars(target);
    slide = { lift, target, GetTickCount64() };
    SetTimer(hwnd, slideTimer, USER_TIMER_MINIMUM, nullptr);
}

void Window::stepBars()
{
    constexpr double kSlide = 200; // ms
    const double t = double(GetTickCount64() - slide.start) / kSlide;
    if (!slide.start || t >= 1) return placeBars(slide.start ? slide.to : lift);
    // Fast first, then to a stop.
    const double done = 1 - (1 - t) * (1 - t) * (1 - t);
    // Not all of the way before the end: the page's height changes there.
    const int next = std::max(1, slide.from + int((slide.to - slide.from) * done));
    if (next == lift) return;
    lift = next;
    layout();
    invalidate();
    UpdateWindow(hwnd);
}

// While they are away: the pointer at the top edge brings them back, and
// they stay until it has left them.
void Window::barsPointer(const MSG& msg)
{
    if ((msg.message != WM_MOUSEMOVE && msg.message != WM_NCMOUSEMOVE) || !scrolled.Hidden() || !pointerAtBars()) return;
    if (scrolled.SetNeeded(true)) slideBars();
}

// --------------------------------------------- the Search button at a selection

namespace {
constexpr UINT_PTR kSearchButton = 0x53656c;

void paintSearchButton(HWND button, HDC dc, const Window& window)
{
    RECT area;
    GetClientRect(button, &area);
    const auto colors = window.colors();
    const auto state = GetWindowLongPtrW(button, GWLP_USERDATA);
    const Painter painter { dc };
    SetBkMode(dc, TRANSPARENT);
    const bool high = window.highContrast;
    painter.fill(area, high ? GetSysColor(COLOR_BTNTEXT) : mix(colors.bar, colors.ink, 28));
    InflateRect(&area, -window.px(1), -window.px(1));
    painter.fill(area, high ? GetSysColor(state ? COLOR_HIGHLIGHT : COLOR_BTNFACE) : state ? colors.over : colors.input);
    const auto ink = high ? GetSysColor(state ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT) : colors.ink;
    painter.text({ area.left + window.px(8), area.top, area.left + window.px(28), area.bottom }, window.icons, high ? ink : colors.accent, L"\uE721");
    painter.text({ area.left + window.px(34), area.top, area.right - window.px(10), area.bottom }, window.smallFont, ink, L"Search", DT_LEFT);
}

LRESULT CALLBACK searchButtonProc(HWND button, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& window = *reinterpret_cast<Window*>(data);
    auto inside = [&](LPARAM at) {
        RECT area;
        GetClientRect(button, &area);
        return PtInRect(&area, { GET_X_LPARAM(at), GET_Y_LPARAM(at) });
    };
    auto over = [&](bool on) {
        if (bool(GetWindowLongPtrW(button, GWLP_USERDATA)) == on) return;
        SetWindowLongPtrW(button, GWLP_USERDATA, on);
        InvalidateRect(button, nullptr, FALSE);
    };
    switch (msg) {
    // It never takes the focus: the page would lose its selection.
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETFOCUS:
        if (w) SetFocus(reinterpret_cast<HWND>(w));
        return 0;
    case WM_LBUTTONDOWN: SetCapture(button); return 0;
    case WM_LBUTTONUP:
        if (GetCapture() != button) return 0;
        ReleaseCapture();
        if (inside(l)) window.pressSearchButton();
        return 0;
    case BM_CLICK: window.pressSearchButton(); return 0;
    case WM_MOUSEMOVE: {
        over(inside(l));
        TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, button };
        TrackMouseEvent(&tracking);
        return 0;
    }
    case WM_MOUSELEAVE: over(false); return 0;
    case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: paintSearchButton(button, reinterpret_cast<HDC>(w), window); return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        paintSearchButton(button, BeginPaint(button, &paint), window);
        EndPaint(button, &paint);
        return 0;
    }
    case WM_NCDESTROY: RemoveWindowSubclass(button, searchButtonProc, kSearchButton); break;
    }
    return DefSubclassProc(button, msg, w, l);
}
}

void PageTools::selected(Tab& tab, const std::string& said, WKFrameInfoRef)
{
    auto& window = tab.window;
    if (window.tab() != &tab) return;
    const auto selection = selectionsearch::ParseMessage(said);
    if (!selection || window.finding || window.replacing || window.minimized || window.asking || tab.popped || GetForegroundWindow() != window.hwnd) return window.hideSearchButton();
    window.showSearchButton(*selection);
}

void Window::showSearchButton(const selectionsearch::Selection& selection)
{
    RECT page;
    if (!tab()->child || !GetWindowRect(tab()->child, &page)) return hideSearchButton();
    auto dc = GetDC(hwnd);
    const int wide = px(48) + Painter { dc }.width(smallFont, L"Search"), high = px(32);
    ReleaseDC(hwnd, dc);
    const double scale = dpi / 96.;
    const auto place = selectionsearch::Place(selection, (page.right - page.left) / scale, (page.bottom - page.top) / scale, wide / scale, high / scale);
    if (!place) return hideSearchButton();
    const auto name = L"Search for “" + summit::win::wide(selectionsearch::Shortened(selection.text)) + L"”";
    if (!searchButton) {
        searchButton = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"BUTTON", name.c_str(), WS_POPUP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!searchButton) return;
        SetWindowSubclass(searchButton, searchButtonProc, kSearchButton, reinterpret_cast<DWORD_PTR>(this));
        const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
        DwmSetWindowAttribute(searchButton, 33, &corner, sizeof(corner));
    } else SetWindowTextW(searchButton, name.c_str());
    searchText = selection.text;
    SetWindowPos(searchButton, HWND_TOP, page.left + int(place->x * scale), page.top + int(place->y * scale), wide, high, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(searchButton, nullptr, FALSE);
}

void Window::hideSearchButton()
{
    searchText.clear();
    if (searchButton) DestroyWindow(std::exchange(searchButton, nullptr));
}

void Window::pressSearchButton()
{
    // Not inside the button's own message: it goes.
    onMain([id = tab() ? tab()->id : 0, terms = std::exchange(searchText, {})] {
        auto* tab = tabWithID(id);
        if (!tab || tab->window.closing || terms.empty()) return;
        tab->window.hideSearchButton();
        tab->window.searchFor(*tab, terms);
    });
}

// -------------------------------------------------------------- dark pages

darkpages::Verdicts& PageTools::verdicts(PageKind kind)
{
    return kind == PageKind::Private ? fPrivate : fApp.profile.darkPageSites;
}

bool PageTools::darkPages(const Tab& tab) const
{
    return on(Darkening, pageKind(tab));
}

void PageTools::sheets(Controller& controller)
{
    if (!setSheet) return;
    const auto kind = controller.kind;
    const auto& settings = fApp.profile.darkPages;
    const bool active = on(Darkening, kind);
    auto set = [&](const char* world, const std::string& sheet, const std::vector<std::string>& patterns) {
        auto list = adopt(WKMutableArrayCreate());
        for (const auto& pattern : patterns) WKArrayAppendItem(list.get(), text(pattern.c_str()).get());
        setSheet(controller.ref, text(world).get(), patterns.empty() ? nullptr : text(sheet.c_str()).get(), list.get());
    };
    set(darkpages::kWorldName, darkpages::StyleSheet(), active ? darkpages::Patterns(settings, verdicts(kind)) : std::vector<std::string>());
    std::map<std::string, std::string> tweaked;
    if (kind != PageKind::Tor)
        for (const auto& [host, tweak] : fApp.profile.pageTweaks)
            if (auto sheet = PageTweakStyleSheet(tweak); !sheet.empty()) tweaked.emplace(host, std::move(sheet));
    for (const auto& [host, sheet] : controller.tweaked)
        if (!tweaked.contains(host)) set((kTweakWorld + host).c_str(), {}, {});
    for (const auto& [host, sheet] : tweaked)
        if (const auto known = controller.tweaked.find(host); known == controller.tweaked.end() || known->second != sheet)
            set((kTweakWorld + host).c_str(), sheet, { PageTweakPatterns(host) });
    controller.tweaked = std::move(tweaked);
}

void PageTools::applySheets(PageKind kind)
{
    for (auto& controller : fControllers)
        if (controller.kind == kind) sheets(controller);
}

void PageTools::looked(Tab& tab, const std::string& said, WKFrameInfoRef)
{
    const auto report = darkpages::ParseMessage(said);
    if (!report) return;
    const auto kind = pageKind(tab);
    auto& sites = verdicts(kind);
    if (sites.Learn(*report, std::time(nullptr))) applySheets(kind);
    if (sites.TakeUnsaved() && kind == PageKind::Ordinary) fApp.schedule();
}

bool PageTools::darkens(const Tab& tab) const
{
    return darkpages::Darkens(fApp.profile.darkPages, const_cast<PageTools*>(this)->verdicts(pageKind(tab)), fApp.profile.pageTweaks, PageTweakHost(tab.record.url));
}

void PageTools::setDarkens(Tab& tab, bool dark)
{
    auto& profile = fApp.profile;
    if (tab.unrecorded() || !darkpages::SetSite(profile.darkPages, profile.darkPageSites, profile.pageTweaks, PageTweakHost(tab.record.url), dark)) return;
    changed();
    fApp.schedule();
}

COLORREF PageTools::background(const Tab& tab) const
{
    // White for a site that stays as it is.
    if (!setBackground || !darkPages(tab) || fApp.profile.darkPages.offSites.contains(PageTweakHost(tab.record.url))) return RGB(255, 255, 255);
    return RGB(darkpages::kBackground >> 16, darkpages::kBackground >> 8 & 0xff, darkpages::kBackground & 0xff);
}

void PageTools::applyBackground(Tab& tab)
{
    if (!setBackground || !tab.page) return;
    const auto color = background(tab);
    setBackground(tab.page, color != RGB(255, 255, 255), GetRValue(color), GetGValue(color), GetBValue(color));
}

// ------------------------------------------- automatic Picture in Picture

void PageTools::video(Tab& tab, const std::string& said, WKFrameInfoRef frame)
{
    fPictures.PageMessage(uint64_t(tab.id), said);
    const auto json = nlohmann::json::parse(said, nullptr, false);
    const auto token = json.is_object() ? json.find("token") : json.end();
    if (!json.is_object() || token == json.end() || !token->is_string()) return;
    auto& frames = fFrames[tab.id];
    if (frames.size() >= 64) frames.clear();
    frames[token->get<std::string>()] = adopt(static_cast<WKFrameInfoRef>(WKRetain(frame)));
}

void PageTools::left(Tab& tab)
{
    if (!fApp.profile.autoPictureInPicture.enabled || !tab.page || tab.failed || !fApp.pip || fApp.ending || tab.window.closing) return;
    autopip::TabState state;
    state.url = tab.record.url;
    state.audible = tab.playingAudio();
    state.muted = tab.muted;
    state.capturing = tab.capturing();
    state.fullscreen = tab.window.fullscreenTab == &tab;
    const auto token = fPictures.TabLeft(uint64_t(tab.id), state, fApp.profile.autoPictureInPicture);
    if (!token) return;
    WKFrameInfoRef frame = nullptr;
    if (const auto known = fFrames.find(tab.id); known != fFrames.end())
        if (const auto of = known->second.find(*token); of != known->second.end()) frame = of->second.get();
    fApp.pip->enter(tab, *token, frame, true);
}

void PageTools::shown(Tab& tab)
{
    if (!fPictures.TabShown(uint64_t(tab.id)) || !fApp.pip) return;
    if (tab.popped) fApp.pip->end();
    else fApp.pip->cancel(tab);
}

void PageTools::pictureByHand(const Tab& tab) { fPictures.OpenedByHand(uint64_t(tab.id)); }
void PageTools::pictureClosed(bool byPerson) { fPictures.Closed(byPerson); }

bool PageTools::pictureAllowed(const Tab& tab) const
{
    return autopip::AllowedOn(fApp.profile.autoPictureInPicture, tab.record.url);
}

void PageTools::allowPicture(Tab& tab, bool allowed)
{
    if (autopip::SetAllowedOn(fApp.profile.autoPictureInPicture, tab.record.url, allowed)) fApp.schedule();
}
}

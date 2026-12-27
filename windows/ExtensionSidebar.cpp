#include "ExtensionSidebar.h"
#include "Extensions.h"
#include "ExtensionsWin.h"
#include "MainThread.h"
#include "Paint.h"
#include "core/ExtensionArchiveInstall.h"
#include "core/ExtensionBrowserData.h"
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <commctrl.h>
#include <windowsx.h>

// The side panel of extensions (#1086): ExtensionSidebar.h.
namespace summit::win {
namespace {
using json = nlohmann::json;
constexpr int kDefault = 320, kLeast = 200, kMost = 800, kHeading = 36, kEdge = 5, kPageLeast = 240, kStep = 16;
constexpr int kClose = 1;

std::string field(const json& object, const char* name)
{
    const auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::wstring oneLine(const std::string& text)
{
    auto result = wide(text.substr(0, 300));
    for (auto& c : result) if (c < 32) c = L' ';
    return result;
}

uint64_t number(WKPageRef page) { return page ? WKSummitExtensionsPageIdentifier(page) : 0; }
}

// The panel itself: a child of the browser window with a heading, a Close
// button, the extension's page and an edge to drag.
struct ExtensionSidebars::Panel {
    ExtensionSidebars& owner;
    Window& window;
    std::string extension;
    std::wstring title;
    HWND hwnd = nullptr, heading = nullptr, button = nullptr;
    Owned<WKViewRef> view;
    UINT dpi = 0;
    bool dark = false, dragging = false, seen = false;

    Panel(ExtensionSidebars& sidebars, Window& browser, std::string identifier)
        : owner(sidebars), window(browser), extension(std::move(identifier)) { }

    ~Panel()
    {
        if (view) {
            WKPageSetPageUIClient(page(), nullptr);
            WKPageSetPageNavigationClient(page(), nullptr);
            WKViewSetIsInWindow(view.get(), false);
            if (auto child = WKViewGetWindow(view.get()); IsWindow(child)) DestroyWindow(child);
        }
        if (IsWindow(hwnd)) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
        }
    }

    WKPageRef page() const { return view ? WKViewGetPage(view.get()) : nullptr; }
    HWND inner() const { return view ? WKViewGetWindow(view.get()) : nullptr; }
    int px(int value) const { return window.px(value); }

    bool create(const std::string& url)
    {
        WNDCLASSW type {};
        type.lpfnWndProc = proc;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"Summit.ExtensionSidebar";
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, type.lpszClassName, L"Sidebar", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 0, 0, window.hwnd, nullptr, type.hInstance, this);
        if (!hwnd) return false;
        heading = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS, 0, 0, 0, 0, hwnd, nullptr, type.hInstance, nullptr);
        button = CreateWindowExW(0, L"BUTTON", L"Close sidebar", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(INT_PTR(kClose)), type.hInstance, nullptr);
        // The engine keeps a place for this page: the next one that is made.
        auto config = window.app.configuration(false);
        if (field(owner.fCall({ { "op", "pageFor" }, { "url", url }, { "purpose", "tab" } }), "extension") != extension) {
            owner.fCall({ { "op", "pageFor" }, { "url", "" }, { "purpose", "tab" } });
            return false;
        }
        view = adopt(WKViewCreate({}, config.get(), hwnd));
        if (!view) return false;
        WKPageUIClientV13 ui {};
        ui.base = { 13, this };
        // window.close() closes the panel; not inside the call.
        ui.close = [](WKPageRef, const void* info) { static_cast<const Panel*>(info)->closeSoon(); };
        // Links and window.open() go to a tab of the window.
        ui.createNewPage = [](WKPageRef, WKPageConfigurationRef, WKNavigationActionRef action, WKWindowFeaturesRef, const void* info) -> WKPageRef {
            const auto& panel = *static_cast<const Panel*>(info);
            auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
            if (!url.empty())
                onMain([app = &panel.window.app, hwnd = panel.window.hwnd, url] {
                    for (const auto& each : app->windows)
                        if (each->hwnd == hwnd && !each->closing) return void(each->open({ url }));
                });
            return nullptr;
        };
        WKPageSetPageUIClient(page(), &ui.base);
        WKPageNavigationClientV0 navigation {};
        navigation.base = { 0, this };
        // Its process ended: the panel can be opened again.
        navigation.webProcessDidCrash = [](WKPageRef, const void* info) { static_cast<const Panel*>(info)->closeSoon(); };
        WKPageSetPageNavigationClient(page(), &navigation.base);
        load(url);
        return true;
    }

    void closeSoon() const
    {
        onMain([app = &window.app, hwnd = window.hwnd, self = this] {
            if (Application::shared != app || !app->extensions) return;
            for (const auto& each : app->windows)
                if (each->hwnd == hwnd && !each->closing)
                    if (auto& sidebars = app->extensions->sidebars(); sidebars.panel(*each) == self) return sidebars.close(*each);
        });
    }

    void load(const std::string& url) { WKPageLoadURL(page(), adopt(WKURLCreateWithUTF8CString(url.c_str())).get()); }

    void name(const std::string& text)
    {
        title = oneLine(text);
        SetWindowTextW(heading, title.c_str());
        SetWindowTextW(hwnd, title.c_str());
    }

    int width() const
    {
        RECT client {};
        GetClientRect(window.hwnd, &client);
        const int kept = window.app.profile.extensionSidebarWidth;
        // The page keeps some room in a narrow window.
        const int room = int(client.right) - window.sideWidth() - px(kPageLeast);
        return std::max(px(kLeast), std::min(px(std::clamp(kept ? kept : kDefault, kLeast, kMost)), room));
    }

    void hide()
    {
        if (!seen) return;
        seen = false;
        if (const auto focus = GetFocus(); focus && IsChild(hwnd, focus)) SetFocus(window.tab() && window.tab()->child ? window.tab()->keys() : window.hwnd);
        ShowWindow(hwnd, SW_HIDE);
        WKViewSetIsInWindow(view.get(), false);
    }

    void place(int left, int top, int width, int bottom)
    {
        if (dpi != window.dpi || dark != window.dark) {
            dpi = window.dpi;
            dark = window.dark;
            WKPageSetCustomBackingScaleFactor(page(), dpi / 96.);
            SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(window.font), FALSE);
            InvalidateRect(hwnd, nullptr, TRUE);
            InvalidateRect(heading, nullptr, TRUE);
            InvalidateRect(button, nullptr, TRUE);
        }
        const int height = std::max(0, bottom - top), head = px(kHeading), edge = px(kEdge), side = px(28), inside = std::max(0, width - edge);
        SetWindowPos(hwnd, HWND_TOP, left, top, width, height, SWP_NOACTIVATE);
        SetWindowPos(heading, nullptr, px(10), 0, std::max(0, inside - px(16) - side), head, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(button, nullptr, inside - side - px(4), (head - side) / 2, side, side, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(inner(), nullptr, 0, head, inside, std::max(0, height - head), SWP_NOZORDER | SWP_NOACTIVATE);
        if (seen) return;
        seen = true;
        ShowWindow(hwnd, SW_SHOWNA);
        ShowWindow(inner(), SW_SHOWNA);
        WKViewSetIsInWindow(view.get(), true);
    }

    void resize(int wanted)
    {
        auto& kept = window.app.profile.extensionSidebarWidth;
        const int value = std::clamp(wanted, kLeast, kMost);
        if (value == kept) return;
        kept = value;
        window.layout();
        window.invalidate();
    }

    void paint(HDC dc)
    {
        const auto color = window.colors();
        RECT all {};
        GetClientRect(hwnd, &all);
        Painter painter { dc };
        painter.fill(all, color.bar);
        painter.fill({ all.right - px(kEdge), 0, all.right, all.bottom }, color.strip);
        painter.fill({ all.right - px(kEdge), 0, all.right - px(kEdge) + 1, all.bottom }, mix(color.bar, color.ink, 20));
    }

    void paintButton(const DRAWITEMSTRUCT& item)
    {
        const auto color = window.colors();
        Painter painter { item.hDC };
        painter.fill(item.rcItem, color.bar);
        SetBkMode(item.hDC, TRANSPARENT);
        POINT pointer {};
        GetCursorPos(&pointer);
        const bool over = WindowFromPoint(pointer) == button;
        if (over || item.itemState & ODS_SELECTED) painter.fill(item.rcItem, color.over, px(4));
        painter.text(item.rcItem, window.icons, color.ink, L"\uE8BB");
        if (item.itemState & ODS_FOCUS) painter.frame(item.rcItem, color.accent, std::max(1, px(2)));
    }

    bool onEdge(POINT point) const
    {
        RECT all {};
        GetClientRect(hwnd, &all);
        return point.x >= all.right - px(kEdge);
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM w, LPARAM l)
    {
        auto* self = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, w, l);
        switch (message) {
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT paint {};
            self->paint(BeginPaint(hwnd, &paint));
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            const auto color = self->window.colors();
            SetTextColor(reinterpret_cast<HDC>(w), color.ink);
            SetBkColor(reinterpret_cast<HDC>(w), color.bar);
            SetDCBrushColor(reinterpret_cast<HDC>(w), color.bar);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM: self->paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
        case WM_COMMAND:
            if (LOWORD(w) == kClose && HIWORD(w) == BN_CLICKED) self->closeSoon();
            return 0;
        case WM_SETCURSOR: {
            POINT point {};
            GetCursorPos(&point);
            ScreenToClient(hwnd, &point);
            if (reinterpret_cast<HWND>(w) != hwnd || !self->onEdge(point)) break;
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        case WM_LBUTTONDOWN:
            if (!self->onEdge({ GET_X_LPARAM(l), GET_Y_LPARAM(l) })) return 0;
            self->dragging = true;
            SetCapture(hwnd);
            return 0;
        case WM_MOUSEMOVE:
            if (self->dragging) self->resize(MulDiv(GET_X_LPARAM(l), 96, std::max(1, int(self->window.dpi))));
            return 0;
        case WM_LBUTTONUP:
            if (self->dragging) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            if (std::exchange(self->dragging, false)) self->window.app.schedule();
            return 0;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }
};

ExtensionSidebars::ExtensionSidebars(Application& app, Call call) : fApp(app), fCall(std::move(call)) { }
ExtensionSidebars::~ExtensionSidebars() = default;

bool ExtensionSidebars::allowed(const Window& window) const { return !window.privateMode && !window.compact && !window.closing && window.webApp.empty(); }

ExtensionSidebars::Panel* ExtensionSidebars::panel(const Window& window) const
{
    const auto found = fStates.find(window.hwnd);
    return found == fStates.end() ? nullptr : found->second.panel.get();
}

std::pair<std::string, std::string> ExtensionSidebars::page(const Window& window, const std::string& extension, bool withTab) const
{
    const auto declared = fDeclared.find(extension);
    if (declared == fDeclared.end()) return {};
    std::pair<std::string, std::string> result { declared->second.url, declared->second.title };
    const auto state = fStates.find(window.hwnd);
    if (state == fStates.end()) return result;
    if (const auto given = state->second.given.find(extension); given != state->second.given.end()) {
        if (!given->second.first.empty()) result.first = given->second.first;
        if (!given->second.second.empty()) result.second = given->second.second;
    }
    if (const auto tab = state->second.tabPanels.find(extension); withTab && tab != state->second.tabPanels.end()) result.first = tab->second;
    return result;
}

void ExtensionSidebars::loaded(const std::string& extension, const std::string& name, const json& reply)
{
    const auto url = ExtensionField(reply, "sidebar_url"), title = ExtensionField(reply, "sidebar_title");
    if (url.empty()) return unloaded(extension); // an update without one
    fDeclared[extension] = { url, title.empty() ? name : title };
    for (const auto& window : fApp.windows) {
        const auto state = fStates.find(window->hwnd);
        if (state == fStates.end()) continue;
        if (!state->second.panel && state->second.restore == extension) open(*window, extension);
        // An update: the page of the new version.
        else if (state->second.panel && state->second.panel->extension == extension) state->second.panel->load(page(*window, extension).first);
    }
}

void ExtensionSidebars::unloaded(const std::string& extension)
{
    if (!fDeclared.contains(extension)) return;
    for (const auto& window : fApp.windows)
        if (auto* shown = panel(*window); shown && shown->extension == extension) close(*window);
    fDeclared.erase(extension);
    for (auto& [hwnd, state] : fStates) {
        state.given.erase(extension);
        state.tabPanels.erase(extension);
    }
}

void ExtensionSidebars::tell(Window& window, const std::string& extension, const char* event, const std::string& url)
{
    json request { { "op", "uiEvent" }, { "extension", extension }, { "event", event }, { "json", json { { "url", url } }.dump() } };
    if (const auto* tab = window.tab(); tab && tab->page && !tab->unrecorded()) request["page"] = std::to_string(number(tab->page));
    fCall(std::move(request));
}

bool ExtensionSidebars::open(Window& window, const std::string& extension)
{
    const auto [url, title] = page(window, extension);
    if (url.empty() || !allowed(window)) return false;
    close(window);
    auto made = std::make_unique<Panel>(*this, window, extension);
    if (!made->create(url)) return false;
    made->name(title);
    auto& state = fStates[window.hwnd];
    state.panel = std::move(made);
    state.restore.clear();
    window.layout();
    window.invalidate();
    tell(window, extension, "sidePanel.opened", url);
    fApp.schedule();
    return true;
}

void ExtensionSidebars::close(Window& window)
{
    const auto state = fStates.find(window.hwnd);
    if (state == fStates.end() || !state->second.panel) return;
    const auto extension = state->second.panel->extension;
    const auto url = page(window, extension).first;
    state->second.panel->hide(); // gives the keyboard back
    state->second.panel.reset();
    window.layout();
    window.invalidate();
    tell(window, extension, "sidePanel.closed", url);
    fApp.schedule();
}

void ExtensionSidebars::closed(Window& window) { fStates.erase(window.hwnd); }

int ExtensionSidebars::place(Window& window, int left, int top, int bottom)
{
    if (fStates.empty()) return 0;
    auto* shown = panel(window);
    if (!shown) return 0;
    // Full screen, Compact Mode and Focus Mode leave the page alone.
    if (window.fullscreen || window.reveal.hides() || IsIconic(window.hwnd)) {
        shown->hide();
        return 0;
    }
    RECT client {};
    GetClientRect(window.hwnd, &client);
    const int width = shown->width();
    shown->place(left, top, width, std::min<int>(bottom, client.bottom));
    return width;
}

bool ExtensionSidebars::key(Window& window, const MSG& msg)
{
    if (fStates.empty() || msg.message != WM_KEYDOWN) return false;
    auto* shown = panel(window);
    if (!shown || !shown->seen || GetKeyState(VK_CONTROL) < 0) return false;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    const bool in = IsChild(shown->hwnd, msg.hwnd), onButton = msg.hwnd == shown->button;
    auto leave = [&] {
        if (window.tab() && window.tab()->child) SetFocus(window.tab()->keys());
        else window.focusAddress();
    };
    if (msg.wParam == VK_F6) {
        // Stop on the native button too. The extension's web view owns
        // its Tab order, so Tab alone cannot reach the resize keys.
        if (onButton && shift) window.command(FocusStrip);
        else if (onButton) SetFocus(shown->inner());
        else if (in && shift) SetFocus(shown->button);
        else if (in) leave();
        else if (msg.hwnd == window.hwnd && window.focusInStrip && !shift) SetFocus(shown->button);
        else if (shift && window.tab() && window.tab()->child && (msg.hwnd == window.tab()->child || IsChild(window.tab()->child, msg.hwnd)))
            SetFocus(shown->inner());
        else return false;
        return true;
    }
    if (!onButton) return false;
    switch (msg.wParam) {
    case VK_ESCAPE: leave(); return true;
    case VK_TAB:
        if (shift) window.command(FocusStrip);
        else SetFocus(shown->inner());
        return true;
    case VK_LEFT: case VK_RIGHT: {
        // The width, for those who don't use the mouse.
        const int now = MulDiv(shown->width(), 96, std::max(1, int(window.dpi)));
        shown->resize(now + (msg.wParam == VK_LEFT ? -kStep : kStep));
        fApp.schedule();
        return true;
    }
    case VK_RETURN: shown->closeSoon(); return true;
    }
    return false;
}

std::vector<ExtensionSidebars::Choice> ExtensionSidebars::choices(const Window& window) const
{
    std::vector<Choice> result;
    if (!allowed(window)) return result;
    const auto* shown = panel(window);
    for (const auto& [extension, declared] : fDeclared)
        result.push_back({ extension, oneLine(page(window, extension).second), shown && shown->extension == extension });
    return result;
}

void ExtensionSidebars::toggle(Window& window, const std::string& extension)
{
    if (const auto* shown = panel(window); shown && shown->extension == extension) return close(window);
    if (open(window, extension)) SetFocus(panel(window)->inner());
}

std::string ExtensionSidebars::session(const Window& window) const
{
    const auto state = fStates.find(window.hwnd);
    if (state == fStates.end()) return {};
    return state->second.panel ? state->second.panel->extension : state->second.restore;
}

void ExtensionSidebars::restore(Window& window, const std::string& extension)
{
    if (extension.empty() || !allowed(window)) return;
    fStates[window.hwnd].restore = extension;
    if (fDeclared.contains(extension)) open(window, extension);
}

bool ExtensionSidebars::leave(const std::string& page, const std::string& url)
{
    for (const auto& window : fApp.windows)
        if (auto* shown = panel(*window); shown && std::to_string(number(shown->page())) == page) {
            window->open({ url });
            return true;
        }
    return false;
}

ExtensionSidebars::Answer ExtensionSidebars::command(Window* window, const std::string& extension, const std::string& method, const std::string& text)
{
    const auto arguments = json::parse(text, nullptr, false);
    if (!arguments.is_object() || extension.empty() || !window) return { "B_BAD_VALUE" };
    auto answer = [](const json& value) { return Answer { "B_OK", {}, value.dump(-1, ' ', false, json::error_handler_t::replace) }; };
    if (!allowed(*window)) return method == "isOpen" ? answer(false) : Answer { "B_NOT_ALLOWED", "This window has no sidebar." };
    auto* open_ = panel(*window);
    const bool shown = open_ && open_->extension == extension;
    const auto [url, title] = page(*window, extension);
    if (method == "open" || (method == "toggle" && !shown)) {
        if (url.empty()) return { "B_NOT_ALLOWED", "The extension has no sidebar panel." };
        if (!shown && !open(*window, extension)) return { "B_ERROR", "The sidebar could not be opened." };
        return answer(nullptr);
    }
    if (method == "close" || method == "toggle") {
        // Asked by a page that may be the panel's own: after the answer.
        if (shown) open_->closeSoon();
        return answer(nullptr);
    }
    if (method == "isOpen") return answer(shown);
    if (method == "getLayout") return answer({ { "side", "left" } });
    if (method == "setIcon") return answer(nullptr); // the menu has no icons
    const auto tab = arguments.find("tabId");
    const bool forTab = tab != arguments.end() && !tab->is_null();
    if (method == "getPanel") return answer(forTab ? url : page(*window, extension, false).first);
    if (method == "getTitle") return answer(title);
    if (method == "setPanel" || method == "setTitle") {
        const bool address = method == "setPanel";
        const auto value = field(arguments, address ? "panel" : "title");
        auto& state = fStates[window->hwnd];
        if (address && forTab) {
            // Sent while that tab is shown; none: the window's again.
            if (value.empty()) state.tabPanels.erase(extension);
            else state.tabPanels[extension] = value;
        } else (address ? state.given[extension].first : state.given[extension].second) = value;
        const auto [newURL, newTitle] = page(*window, extension);
        if (shown && address && !newURL.empty() && newURL != url) open_->load(newURL);
        if (shown && !address) open_->name(newTitle);
        return answer(nullptr);
    }
    return { "B_NOT_SUPPORTED" };
}
}

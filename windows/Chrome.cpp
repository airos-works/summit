#include "SinceLastVisit.h"
#include "Browser.h"
#include "core/UserAgent.h"
#include "core/Zoom.h"
#include <commctrl.h>
#include <dwmapi.h>

namespace summit::win {
void Window::controls()
{
    auto create = [this](LPCWSTR type, DWORD style, unsigned id) {
        return CreateWindowExW(0, type, L"", WS_CHILD | WS_TABSTOP | style, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(UINT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    };
    address = create(L"EDIT", ES_AUTOHSCROLL | WS_VISIBLE, AddressField);
    find = create(L"EDIT", ES_AUTOHSCROLL, FindField);
    SendMessageW(address, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search the web or enter an address"));
    SendMessageW(address, EM_SETLIMITTEXT, 65536, 0);
    SendMessageW(find, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Find on page"));
    suggestions = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"LISTBOX", L"",
        WS_POPUP | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
}

void Window::theme()
{
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    dark = privateMode || !light;
    BOOL value = dark;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value));
    auto make = [&](int height, int weight, const wchar_t* name) {
        return CreateFontW(-px(height), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    };
    auto old = font;
    font = make(15, FW_NORMAL, L"Segoe UI");
    for (auto control : { address, find, suggestions })
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    for (HGDIOBJ item : { HGDIOBJ(old), HGDIOBJ(smallFont), HGDIOBJ(largeFont), HGDIOBJ(icons), HGDIOBJ(field) })
        if (item) DeleteObject(item);
    smallFont = make(13, FW_NORMAL, L"Segoe UI");
    largeFont = make(36, FW_SEMIBOLD, L"Segoe UI");
    icons = make(16, FW_NORMAL, L"Segoe MDL2 Assets");
    field = CreateSolidBrush(dark ? RGB(31, 35, 42) : RGB(255, 255, 255));
}

void Window::layout()
{
    RECT client {};
    GetClientRect(hwnd, &client);
    int width = client.right;
    int toolbar = px(38), bottom = fullscreen ? 0 : px(finding ? 126 : 88);
    bool noticed = !notice().empty();
    noticeRect = noticed ? RECT { 0, bottom, width, bottom + px(36) } : RECT {};
    if (noticed) bottom = noticeRect.bottom;
    tabRow = { 0, 0, width, bottom };
    pageRect = { 0, bottom, width, std::max<LONG>(bottom, client.bottom) };
    if (tab()) tab()->resized(pageRect);
    dismiss();
    TOOLINFOW tool { sizeof(tool) };
    tool.hwnd = hwnd;
    tool.uFlags = TTF_SUBCLASS;
    for (const auto& b : buttons) {
        tool.uId = b.id;
        SendMessageW(tip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    buttons.clear();
    if (fullscreen || !width) return;
    auto button = [&](unsigned id, int x, int y, const wchar_t* glyph, const wchar_t* help) {
        RECT area { x, y, x + px(32), y + px(32) };
        buttons.push_back({ id, area, glyph, help });
        tool.uId = id;
        tool.rect = area;
        tool.lpszText = const_cast<wchar_t*>(help);
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    };
    // Tor windows show tor's state beside the tabs (#609).
    int room = std::max(px(84), width - px(94) - (tor ? px(120) : 0));
    int count = std::max(1, int(tabs.size()));
    tabWidth = std::clamp(room / count, px(96), px(232));
    visibleCount = std::max(1, std::min(count, room / tabWidth));
    first = std::min({ first, active, size_t(count - visibleCount) });
    if (active >= first + visibleCount) first = active - visibleCount + 1;
    button(NewTab, px(14) + visibleCount * tabWidth, px(4), L"\uE710", L"New tab (Ctrl+T)");
    button(TabList, width - px(40), px(4), L"\uE70D", L"All tabs");
    if (tor) {
        RECT area { width - px(162), px(8), width - px(46), px(32) };
        buttons.push_back({ TorMenu, area, L"", L"Tor connection" });
        tool.uId = TorMenu;
        tool.rect = area;
        tool.lpszText = const_cast<wchar_t*>(L"Tor connection");
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    button(Back, px(9), toolbar + px(8), L"\uE72B", L"Back (Alt+Left)");
    button(Forward, px(43), toolbar + px(8), L"\uE72A", L"Forward (Alt+Right)");
    button(Reload, px(77), toolbar + px(8), L"\uE72C", L"Reload or stop (Ctrl+R)");
    button(Home, px(111), toolbar + px(8), L"\uE80F", L"Home (Alt+Home)");
    button(Star, width - px(79), toolbar + px(8), L"\uE734", L"Bookmark this page (Ctrl+D)");
    bool extensions = !privateMode && app.extensions;
    if (extensions)
        button(ExtensionMenu, width - px(117), toolbar + px(8), L"\uEA86", L"Extensions (Alt+X)");
    button(Menu, width - px(41), toolbar + px(8), L"\uE712", L"Summit menu (Alt+F)");
    addressRect = { px(152), toolbar + px(6), width - px(extensions ? 125 : 87), toolbar + px(42) };
    MoveWindow(address, addressRect.left + px(34), toolbar + px(14),
        std::max<LONG>(1, addressRect.right - addressRect.left - px(46)), px(21), TRUE);
    if (finding) {
        MoveWindow(find, width - px(371), px(95), px(237), px(22), TRUE);
        button(FindPrev, width - px(112), px(90), L"\uE70E", L"Previous match (Shift+Enter)");
        button(FindNext, width - px(78), px(90), L"\uE70D", L"Next match (Enter)");
        button(EndFind, width - px(44), px(90), L"\uE711", L"Close find (Esc)");
    }
    if (noticed && tab() && tab()->captureKinds())
        button(StopCapture, width - px(42), noticeRect.top + px(2), L"\uE71A", L"Stop");
    else if (noticed) button(DismissNotice, width - px(42), noticeRect.top + px(2), L"\uE711", L"Close this notice");
}

// Protected video (#608). One notice at a time, for the selected tab.
std::wstring Window::notice() const
{
    auto* current = tab();
    if (!current || fullscreen) return {};
    // A page using the camera, microphone or screen (#606) comes first.
    if (auto capture = current->captureNotice(); !capture.empty()) return capture;
    if (!current->status.empty()) return current->status;
    const auto& key = current->drmKeySystem;
    if (key.empty() || key == "-") return {};
    auto system = key.starts_with("com.widevine") ? std::string("Widevine")
        : key.starts_with("com.apple.fps") ? std::string("FairPlay")
        : key.starts_with("com.microsoft.playready") || key.starts_with("com.youtube.playready") ? std::string("PlayReady")
        : DisplayText(key, 60);
    auto host = AddressHost(current->record.url);
    return wide((host.empty() ? std::string("This site") : DisplayText(host, 80)) + " wants to play protected video ("
        + system + " DRM). Summit for Windows can’t play DRM-protected video, so it won’t play here.");
}

// The Tor connection, as the pill beside the tabs says it.
std::wstring Window::torStatus() const
{
    if (!app.tor) return L"Tor: off";
    const auto& state = app.tor->state();
    if (state.ready()) return L"Tor: connected";
    if (state.phase == "failed") return L"Tor: not connected";
    if (state.phase == "connecting") return L"Tor: " + std::to_wstring(state.progress) + L" %";
    if (state.phase == "starting") return L"Tor: starting";
    return L"Tor: off";
}

void Window::noticeChanged(Tab& changed)
{
    if (&changed != tab() || closing) return;
    layout();
    invalidate();
}

void Window::invalidate()
{
    InvalidateRect(hwnd, nullptr, FALSE);
}

void Window::chrome()
{
    if (!tab()) return;
    auto& record = tab()->record;
    auto title = label(record) + (tor ? L"  —  Summit Private Browsing with Tor" : privateMode ? L"  —  Summit Private" : L"  —  Summit");
    if (windowText(hwnd) != title) SetWindowTextW(hwnd, title.c_str());
    if (!editing) {
        auto value = record.url == "summit:home" ? std::wstring() : wide(record.url);
        if (value != windowText(address)) fillAddress(value);
    }
    InvalidateRect(hwnd, &tabRow, FALSE);
}

RECT Window::tabRect(size_t index) const
{
    auto left = px(9) + int(index - first) * tabWidth;
    return { left, px(5), left + tabWidth - px(2), px(38) };
}

unsigned Window::hit(POINT point) const
{
    if (fullscreen) return 0;
    for (const auto& button : buttons)
        if (PtInRect(&button.rect, point)) return button.enabled ? button.id : 0;
    if (PtInRect(&addressRect, point)) return AddressBar;
    for (size_t i = first; i < first + visibleCount && i < tabs.size(); ++i) {
        auto area = tabRect(i);
        if (PtInRect(&area, point)) return ChooseTab + unsigned(i);
    }
    return 0;
}
void Window::paint(HDC target, RECT dirty)
{
    if (!tab() || IsRectEmpty(&dirty)) return;
    bool start = !tab()->page || tab()->failed;
    if (!start) dirty.bottom = std::min(dirty.bottom, pageRect.top);
    if (IsRectEmpty(&dirty)) return;
    auto buffer = CreateCompatibleDC(target);
    auto bitmap = CreateCompatibleBitmap(target, dirty.right - dirty.left, dirty.bottom - dirty.top);
    auto previous = SelectObject(buffer, bitmap);
    SetViewportOrgEx(buffer, -dirty.left, -dirty.top, nullptr);
    SetBkMode(buffer, TRANSPARENT);
    auto ink = dark ? RGB(233, 242, 242) : RGB(25, 44, 46);
    auto soft = dark ? RGB(164, 181, 188) : RGB(76, 96, 103);
    auto bar = dark ? RGB(40, 46, 52) : RGB(242, 246, 247);
    auto input = dark ? RGB(31, 35, 42) : RGB(255, 255, 255);
    auto strip = dark ? RGB(22, 33, 40) : RGB(220, 230, 234);
    auto over = dark ? RGB(60, 74, 80) : RGB(213, 225, 231);
    auto accent = dark ? RGB(113, 207, 193) : RGB(26, 111, 107);
    if (privateMode) { strip = RGB(41, 32, 62); bar = RGB(57, 47, 77); accent = RGB(197, 171, 255); }
    if (tor) { strip = RGB(36, 16, 52); bar = RGB(60, 28, 86); accent = RGB(214, 160, 255); }
    auto fill = [&](RECT r, COLORREF color, int radius = 0) {
        SetDCBrushColor(buffer, color);
        auto brush = GetStockObject(DC_BRUSH);
        if (!radius) FillRect(buffer, &r, static_cast<HBRUSH>(brush));
        else {
            SelectObject(buffer, brush);
            SelectObject(buffer, GetStockObject(NULL_PEN));
            RoundRect(buffer, r.left, r.top, r.right, r.bottom, px(radius * 2), px(radius * 2));
        }
    };
    auto text = [&](RECT r, HFONT face, COLORREF color, const wchar_t* caption, UINT alignment = DT_CENTER) {
        SelectObject(buffer, face);
        SetTextColor(buffer, color);
        DrawTextW(buffer, caption, -1, &r, alignment | DT_END_ELLIPSIS | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    };
    if (!fullscreen) {
        fill(tabRow, bar);
        fill({ 0, 0, tabRow.right, px(38) }, strip);
        if (!IsRectEmpty(&noticeRect)) {
            auto message = notice();
            fill(noticeRect, dark ? RGB(66, 54, 24) : RGB(255, 243, 205));
            auto words = dark ? RGB(250, 236, 200) : RGB(74, 55, 0);
            auto kinds = tab() ? tab()->captureKinds() : 0;
            text({ px(10), noticeRect.top, px(38), noticeRect.bottom }, icons, words,
                kinds & 4 ? L"\uE7F4" : kinds & 2 ? L"\uE714" : kinds ? L"\uE720" : L"\uE7BA");
            text({ px(42), noticeRect.top, noticeRect.right - px(48), noticeRect.bottom }, smallFont, words,
                message.c_str(), DT_LEFT);
        }
        for (size_t i = first; i < first + visibleCount && i < tabs.size(); ++i) {
            auto area = tabRect(i);
            auto title = label(tabs[i]->record);
            // A dot on a tab that captures (#606).
            if (tabs[i]->captureKinds()) title = L"\u25CF " + title;
            bool here = i == active;
            if (here || hover == ChooseTab + i) {
                auto panel = area;
                if (here) panel.bottom += px(8);
                fill(panel, here ? bar : over, 8);
            }
            if (here) fill({ area.left + px(10), area.top, area.right - px(10), area.top + px(2) }, accent);
            text({ area.left + px(12), area.top, area.right - px(29), area.bottom }, smallFont,
                here ? ink : soft, title.c_str(), DT_LEFT);
            text({ area.right - px(28), area.top, area.right - px(3), area.bottom }, font, soft, L"×");
        }
        auto inside = addressRect;
        fill(addressRect, editing ? accent : strip, 9);
        InflateRect(&inside, -px(editing ? 2 : 1), -px(editing ? 2 : 1));
        fill(inside, input, 8);
        text({ inside.left + px(4), inside.top, inside.left + px(33), inside.bottom }, icons,
            tab()->failed ? RGB(216, 98, 58) : soft,
            tab()->failed ? L"\uE7BA" : tab()->page && !editing ? L"\uE774" : L"\uE721");
        if (finding) fill({ tabRow.right - px(382), px(90), tabRow.right - px(124), px(122) }, input, 7);
        for (auto& b : buttons) {
            auto* glyph = b.glyph;
            bool selected = false;
            auto page = tab()->page;
            switch (b.id) {
            case Back: b.enabled = page && WKPageCanGoBack(page); break;
            case Forward: b.enabled = page && WKPageCanGoForward(page); break;
            case Reload:
                b.enabled = page || tab()->failed;
                if (tab()->loading) glyph = L"\uE711";
                break;
            case Star:
                b.enabled = page && !tab()->failed;
                selected = b.enabled && app.profile.bookmarks.Contains(tab()->record.url);
                if (selected) glyph = L"\uE735";
                break;
            }
            if (b.id == TorMenu) {
                const auto& state = app.tor ? app.tor->state() : TorState();
                auto color = state.ready() ? RGB(38, 120, 78) : state.phase == "failed" ? RGB(168, 48, 48)
                    : state.phase == "stopped" ? RGB(90, 90, 100) : RGB(146, 104, 18);
                fill(b.rect, color, 12);
                auto status = torStatus();
                text(b.rect, smallFont, RGB(255, 255, 255), status.c_str());
                continue;
            }
            if (hover == b.id && b.enabled) fill(b.rect, over, 6);
            text(b.rect, icons, !b.enabled ? (dark ? RGB(99, 112, 118) : RGB(164, 176, 181)) :
                selected ? accent : ink, glyph);
        }
        fill({ 0, tabRow.bottom - 1, tabRow.right, tabRow.bottom }, strip);
        if (tab()->loading) {
            LONG end = LONG(tabRow.right * std::clamp(tab()->progress, .03, 1.));
            fill({ 0, tabRow.bottom - px(2), end, tabRow.bottom }, accent);
        }
    }
    if (start && dirty.bottom > pageRect.top) {
        fill(pageRect, dark ? RGB(23, 29, 34) : RGB(251, 252, 251));
        auto width = pageRect.right;
        auto y = pageRect.top + (pageRect.bottom - pageRect.top) * 2 / 5;
        if (tor && !tab()->failed) {
            // The Tor page: tor's state, the address that waits for it, and
            // what Summit's Tor windows are not.
            const auto& state = app.tor ? app.tor->state() : TorState();
            text({ px(22), y - px(68), width - px(22), y }, largeFont, ink, L"Private Browsing with Tor");
            std::wstring status;
            if (state.ready()) status = L"Connected to the Tor network through " + wide(state.connection) + L".";
            else if (state.phase == "failed") status = L"Tor could not connect.";
            else if (state.phase == "connecting")
                status = L"Connecting to the Tor network… " + std::to_wstring(state.progress) + L" %"
                    + (state.summary.empty() ? L"" : L"  ·  " + wide(DisplayText(state.summary, 80)));
            else status = L"Starting Tor…";
            text({ px(22), y, width - px(22), y + px(30) }, font, ink, status.c_str());
            std::wstring detail = state.phase == "failed" ? wide(state.error)
                : !state.warning.empty() ? L"tor reports: " + wide(DisplayText(state.warning, 160))
                : !tab()->record.url.empty() ? L"Opens " + wide(DisplayAddress(tab()->record.url)) + L" once connected."
                : L"Search with DuckDuckGo’s onion service or enter an address above. "
                  L"Pages, cookies and site data of Tor windows stay in memory and end with the last Tor window.";
            RECT lines { px(40), y + px(36), width - px(40), y + px(112) };
            SelectObject(buffer, smallFont);
            SetTextColor(buffer, soft);
            DrawTextW(buffer, detail.c_str(), -1, &lines, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
            if (state.phase == "failed")
                text({ 0, y + px(116), width, y + px(146) }, smallFont, accent, L"Press Ctrl+R to try again, or choose other bridges from the Tor button");
            text({ px(22), y + px(156), width - px(22), y + px(186) }, smallFont, soft,
                L"Summit isn’t Tor Browser: sites can tell it apart from Tor Browser users. Use Tor Browser when your safety depends on it.");
        } else if (tab()->failed) {
            text({ px(22), y - px(68), width - px(22), y }, largeFont, ink, L"Page unavailable");
            text({ px(22), y, width - px(22), y + px(40) }, font, soft, tab()->error.c_str());
            text({ 0, y + px(48), width, y + px(78) }, smallFont, accent, L"Press Ctrl+R to try again");
        } else {
            int side = px(80);
            auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                IMAGE_ICON, side, side, LR_SHARED));
            DrawIconEx(buffer, (width - side) / 2, y - side - px(12), icon, side, side, 0, nullptr, DI_NORMAL);
            text({ 0, y, width, y + px(53) }, largeFont, ink, privateMode ? L"Summit Private" : L"Summit");
            auto hint = privateMode ? L"History and site data stay out of your regular profile."
                : L"Search with " + wide(CurrentSearchEngine().name) + L" or enter an address above.";
            text({ px(16), y + px(57), width - px(16), y + px(87) }, font, soft, hint.c_str());
            text({ 0, y + px(122), width, y + px(153) }, smallFont, accent,
                L"Ctrl+L    Address bar          Ctrl+T    New tab          Ctrl+B    Bookmarks");
        }
    }
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top,
        buffer, dirty.left, dirty.top, SRCCOPY);
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}
void Window::menu(unsigned kind)
{
    dismiss();
    auto root = CreatePopupMenu();
    auto& profile = app.profile;
    menuURLs.clear();
    auto escape = [](std::wstring value) {
        for (size_t pos = 0; (pos = value.find(L'&', pos)) != value.npos; pos += 2) value.insert(pos, 1, L'&');
        for (auto& c : value) if (c < 32) c = L' ';
        return value;
    };
    auto add = [](HMENU menu, unsigned id, const wchar_t* name, bool enabled = true, bool checked = false) {
        AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), id, name);
    };
    auto submenu = [&](const wchar_t* name) {
        auto menu = CreatePopupMenu();
        AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), name);
        return menu;
    };
    auto separator = [](HMENU menu) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
    auto pages = [&](HMENU menu, const std::vector<PageRecord>& items, size_t limit) {
        if (items.empty()) add(menu, 0, L"Empty", false);
        for (size_t i = 0; i < std::min(limit, items.size()); ++i) {
            auto name = escape(label(items[i]));
            if (name.size() > 68) name = name.substr(0, 65) + L"…";
            add(menu, ChoosePage + unsigned(menuURLs.size()), name.c_str());
            menuURLs.push_back(items[i].url);
        }
    };
    auto history = [&](HMENU menu) {
        add(menu, HistoryMenu, L"Search &history…\tCtrl+H");
        add(menu, UndoClose, L"Reopen closed tab\tCtrl+Shift+T", !privateMode && !profile.closedSessions.empty());
        add(menu, ClearHistory, L"Clear history…\tCtrl+Shift+Del", !profile.history.empty() || !profile.closedSessions.empty());
        separator(menu);
        pages(menu, profile.history, 30);
    };
    if (kind == BookmarksMenu) pages(root, profile.bookmarks.Pages(), 1000);
    else if (kind == TorMenu) {
        auto status = torStatus();
        add(root, 0, status.c_str(), false);
        separator(root);
        add(root, TorNewCircuits, L"New Tor &circuits for this session", app.torReady());
        add(root, TorEndSession, L"&End Tor session (close Tor windows)");
        separator(root);
        auto bridges = submenu(L"&Bridges");
        auto chosen = app.torBridges();
        unsigned id = TorBridges;
        for (const auto& choice : summit::tor::BridgeChoices()) {
            if (std::string_view(choice.id) != "custom") add(bridges, id, wide(choice.label).c_str(), true, chosen == choice.id);
            ++id;
        }
    }
    else if (kind == TabList) {
        for (unsigned i = 0; i < tabs.size(); ++i)
            add(root, ChooseTab + i, escape(label(tabs[i]->record)).c_str(), true, i == active);
        separator(root);
        add(root, CloseTab, L"Close current tab\tCtrl+W");
    } else {
        add(root, NewTab, L"New &tab\tCtrl+T");
        add(root, NewWindow, L"New &window\tCtrl+N");
        add(root, PrivateWindow, L"New &private window\tCtrl+Shift+N");
        add(root, TorWindow, L"New private window with T&or\tAlt+Shift+N");
        add(root, OpenFile, L"&Open file…\tCtrl+O");
        separator(root);
        pages(submenu(L"&Bookmarks"), profile.bookmarks.Pages(), 1000);
        history(submenu(L"&History"));
        add(root, Downloads, downloading() ? L"&Downloads in progress…\tCtrl+J" : L"&Downloads folder\tCtrl+J");
        separator(root);
        auto zoom = submenu((L"&Zoom   " + wide(ZoomLabel(tab()->zoom))).c_str());
        add(zoom, ZoomIn, L"Zoom in\tCtrl++");
        add(zoom, ZoomOut, L"Zoom out\tCtrl+-");
        add(zoom, ZoomReset, L"Reset zoom\tCtrl+0");
        add(root, Find, L"&Find on page\tCtrl+F", tab()->page);
        add(root, Fullscreen, L"Full screen\tF11", true, fullscreen);
        add(root, Inspect, L"Web &Inspector\tF12", tab()->page);
        // Since Last Visit: the next visit shows what changed since now.
        if (!privateMode && app.sinceLastVisit) app.sinceLastVisit->pageItem(root, *tab());
        if (tab()->captureChoiceSaved()) add(root, ForgetCapture, L"Forget camera and microphone choice for this site");
        separator(root);
        auto engines = submenu(L"&Search engine");
        unsigned engine = SearchProvider;
        for (const auto& item : SearchEngines())
            add(engines, engine++, wide(item.name).c_str(), true, profile.searchEngine == item.id);
        auto blocker = submenu(L"Bloc&k ads and trackers");
        add(blocker, BlockOff, L"Off in regular windows", true, profile.contentBlocking == "off");
        add(blocker, BlockStandard, L"Standard", true, profile.contentBlocking == "standard");
        add(blocker, BlockAggressive, L"Aggressive", true, profile.contentBlocking == "aggressive");
        auto compatibility = submenu(L"&Compatibility (user agent)");
        unsigned agent = AgentProvider;
        for (const auto& item : UserAgentPresets())
            add(compatibility, agent++, wide(item.name).c_str(), true, profile.userAgent == item.id);
        auto settings = submenu(L"S&ettings");
        if (!privateMode) {
            add(settings, ManageExtensions, L"Manage e&xtensions…\tCtrl+Shift+X", !!app.extensions);
            add(settings, CloudSync, L"Summit &Sync…", !!app.sync);
            add(settings, SavedSignIns, L"Saved sign-ins…", !!app.sync);
            separator(settings);
        }
        if (!privateMode && app.sinceLastVisit) app.sinceLastVisit->menu(settings, true);
        add(settings, RestoreSession, L"Restore tabs on startup", true, profile.restoreSession);
        add(settings, AutoUpdate, L"Automatically install updates", true, profile.checkForUpdates);
        add(settings, OwnConnections, L"Summit’s own &connections…");
        add(settings, DefaultBrowser, L"Choose default browser…");
        add(root, CheckUpdates, L"Check for &updates…");
        add(root, About, L"&About Summit");
        add(root, Exit, L"Close window\tAlt+F4");
    }
    POINT point { tabRow.right - px(10), fullscreen ? px(10) : px(kind == TabList || kind == TorMenu ? 38 : 82) };
    ClientToScreen(hwnd, &point);
    auto choice = TrackPopupMenuEx(root, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_RIGHTBUTTON,
        point.x, point.y, hwnd, nullptr);
    DestroyMenu(root);
    if (choice) command(choice);
    menuURLs.clear();
}
}

#include "SinceLastVisit.h"
#include "Browser.h"
#include "TabCards.h"
#include "Extensions.h"
#include "ExtensionSidebar.h"
#include "SiteWarnings.h"
#include "WebsiteColors.h"
#include "DialogLook.h"
#include "MenuLook.h"
#include "CrashNotes.h"
#include "core/BookmarkQueries.h"
#include "Extensions.h"
#include "FilterLists.h"
#include "BusyTabs.h"
#include "OwnPages.h"
#include "DeviceTabs.h"
#include "LiveFolders.h"
#include "PageTools.h"
#include "Downloads.h"
#include "Translation.h"
#include "Menu.h"
#include "Palette.h"
#include "ReplaceBar.h"
#include "ResponsiveDesign.h"
#include "PageCaptures.h"
#include "Sync.h"
#include "ui/RemoteControlIcon.h"
#include "core/UserAgent.h"
#include "core/Zoom.h"
#include <cmath>
#include <tuple>
#include <commctrl.h>
#include <dwmapi.h>
#include <WebKit/WKBackForwardListItemRef.h>
#include <WebKit/WKBackForwardListRef.h>

namespace summit::win {
static std::wstring startHints();
void Window::controls()
{
    auto create = [this](LPCWSTR type, DWORD style, unsigned id) {
        return CreateWindowExW(0, type, L"", WS_CHILD | WS_TABSTOP | style, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(UINT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    };
    address = create(L"EDIT", ES_AUTOHSCROLL | WS_VISIBLE, AddressField);
    find = create(L"EDIT", ES_AUTOHSCROLL, FindField);
    setCue(address, L"Search the web or enter an address");
    SendMessageW(address, EM_SETLIMITTEXT, 65536, 0);
    setCue(find, L"Find on page");
    palette = std::make_unique<Palette>(*this);
    palette->create();
    tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
}

void Window::theme()
{
    const auto look = appearance();
    highContrast = look.highContrast;
    dark = !highContrast && (privateMode || look.dark);
    accentShown = accentOn(dark ? RGB(40, 46, 52) : RGB(242, 246, 247), dark ? RGB(113, 207, 193) : RGB(26, 111, 107));
    BOOL value = dark;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value));
    tipTheme(tip, dark);
    auto make = [&](int height, int weight, const wchar_t* name) {
        return CreateFontW(-px(height), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    };
    endRowName(true);
    auto old = font;
    font = make(15, FW_NORMAL, L"Segoe UI");
    for (auto control : { address, find, palette->list })
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    for (HGDIOBJ item : { HGDIOBJ(old), HGDIOBJ(smallFont), HGDIOBJ(boldFont), HGDIOBJ(largeFont), HGDIOBJ(icons), HGDIOBJ(tinyFont), HGDIOBJ(tinyIcons), HGDIOBJ(field) })
        if (item) DeleteObject(item);
    smallFont = make(13, FW_NORMAL, L"Segoe UI");
    boldFont = make(13, FW_BOLD, L"Segoe UI");
    largeFont = make(36, FW_SEMIBOLD, L"Segoe UI");
    icons = make(16, FW_NORMAL, iconFace());
    tinyFont = make(10, FW_SEMIBOLD, L"Segoe UI");
    tinyIcons = make(12, FW_NORMAL, iconFace());
    field = CreateSolidBrush(colors().input);
    palette->theme();
    if (liveList) liveList->restyle();
    if (replacing) replacing->restyle();
    if (responsive) responsive->restyle();
}

void Window::layout()
{
    RECT client {};
    GetClientRect(hwnd, &client);
    applyModes();
    applyResponsive();
    // Vertical tabs need no row above the toolbar.
    const bool side = vertical();
    // The rows above the page, moved out of the window by lift while it is
    // scrolled down (#732). Notices stay, below what is left of them.
    const int top = fullscreen ? 0 : -lift, bars = fullscreen ? 0 : barsHeight(), column = sideWidth();
    // The address field at the top of the sidebar (#1036): what is left of the
    // bars is beside the sidebar, above the page.
    const bool inside = addressInside();
    const bool right = sideOnRight();
    const int start = inside && !right ? column : 0, width = client.right - (inside && right ? column : 0);
    int toolbar = top + (side || compact ? 0 : px(38)), bottom = top + bars;
    // Where the row above the bookmarks would be.
    const int barsTop = inside ? top - px(50) : toolbar;
    bool noticed = !notice().empty();
    noticeButtons.clear();
    translationShown = translationLook();
    if (const auto translation = translationNotice())
        for (const auto& [name, command] : translation->buttons) noticeButtons.emplace_back(wide(name), command);
    noticeRect = noticed ? RECT { start, bottom, width, bottom + px(36) } : RECT {};
    if (noticed) bottom = noticeRect.bottom;
    toastRect = toast.empty() || fullscreen ? RECT {} : RECT { start, bottom, width, bottom + px(36) };
    if (!IsRectEmpty(&toastRect)) bottom = toastRect.bottom;
    tabRow = { start, top, std::max(start, width), bottom };
    // Laid out once for a slide: the page has its height without the bars
    // from the start of their going to the end of their coming.
    const int below = std::max<LONG>(bottom, client.bottom + (lift && !fullscreen && !reveal.hides() ? std::max(0, bars - lift) : 0));
    sideRect = side ? RECT { right ? client.right - column : 0, inside ? 0 : bottom, right ? client.right : column, std::max<LONG>(bottom, client.bottom) } : RECT {};
    // An extension's panel stands at the left of the page (#1086).
    const int from = right ? 0 : column, beside = app.extensions ? from + app.extensions->sidebars().place(*this, from, bottom, below) : from;
    pageRect = { beside, bottom, std::max<int>(beside, client.right - (right ? column : 0)), below };
    showPages();
    layoutPreview();
    dismiss();
    TOOLINFOW tool { sizeof(tool) };
    tool.hwnd = hwnd;
    tool.uFlags = TTF_SUBCLASS;
    for (const auto& b : buttons) {
        tool.uId = b.id;
        SendMessageW(tip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    buttons.clear();
    if (liveList && !side) liveList->place({});
    std::tie(remoteTip, agentTip) = remoteTexts();
    if (fullscreen || !client.right) {
        stripRect = {};
        layoutStrip();
        bookmarksRect = {};
        return;
    }
    auto button = [&](unsigned id, int x, int y, const wchar_t* glyph, const wchar_t* help) {
        RECT area { x, y, x + px(32), y + px(32) };
        buttons.push_back({ id, area, glyph, help });
        tool.uId = id;
        tool.rect = area;
        tool.lpszText = const_cast<wchar_t*>(help);
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    };
    // The address field and its buttons, and where the tabs begin below them.
    const int head = inside && column ? layoutInside(button) : sideRect.top;
    if (inside && !column) addressRect = { -px(230), 0, -px(10), px(36) }, addressEnd = addressRect.right - px(12);
    // Leave a draggable gap even if the tabs overflow. Keep all three
    // caption buttons in the same UI Automation tree as the other buttons.
    const int captionWidth = px(46);
    const int endOfTabs = tabsInCaption() ? width - 3 * captionWidth - px(20) : width;
    // Tor windows show tor's state beside the tabs (#609).
    if (side && column) {
        // Without the line between it and the page.
        const int first = sideRect.left + right, last = sideRect.right - !right;
        const bool narrow = app.profile.verticalTabsCollapsed;
        const int foot = std::max<int>(head, sideRect.bottom - px(narrow ? 76 : 42)), marks = spaceFoot(), card = sideMediaHeight(), upper = std::max<int>(head, foot - marks - card);
        const int lists = liveList && !narrow ? liveList->wanted(last - first, upper - head - px(4)) : 0;
        stripRect = { first, head + px(4), last, upper - lists };
        layoutStrip();
        liveLine = lists ? RECT { sideRect.left + px(10), upper - lists + px(4), sideRect.right - px(10), upper - lists + px(5) } : RECT {};
        if (const auto shade = sideColors().strip; liveList && shade != std::exchange(listShade, shade)) liveList->restyle();
        if (liveList) liveList->place(lists ? RECT { first, upper - lists + px(9), last, upper } : RECT {});
        const auto place = [&](Button made) {
            tool.uId = made.id;
            tool.rect = made.rect;
            tool.lpszText = const_cast<wchar_t*>(made.help);
            buttons.push_back(made);
            SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
        };
        layoutSideMedia(card ? RECT { first, upper, last, upper + card } : RECT {}, place);
        layoutSpaces(marks ? RECT { first, foot - marks, last, foot } : RECT {}, narrow, place);
        button(NewTab, sideRect.left + (narrow ? (column - px(32)) / 2 : px(8)), foot + px(5), L"\uE710", tipFor(L"New tab", "new-tab"));
        // Beside the marks' "+" it says what it adds.
        if (!narrow) buttons.back().rect.right = tool.rect.right = sideRect.left + std::max<int>(px(40), column - px(80));
        if (!narrow) SendMessageW(tip, TTM_NEWTOOLRECTW, 0, reinterpret_cast<LPARAM>(&tool));
        if (narrow) button(SidebarCollapse, sideRect.left + (column - px(32)) / 2, foot + px(39), right ? L"\uE76B" : L"\uE76C", L"Show tab titles");
        else {
            button(TabList, sideRect.left + column - px(76), foot + px(5), L"\uE70D", L"All tabs");
            button(SidebarCollapse, sideRect.left + column - px(41), foot + px(5), right ? L"\uE76C" : L"\uE76B", L"Show tab icons only");
        }
    } else if (compact || side) {
        stripRect = {};
        if (liveList) liveList->place({});
        layoutStrip();
    } else {
        stripRect = { px(9), top + px(5), std::max(px(60), endOfTabs - px(88) - (tor ? px(120) : 0)), top + px(38) };
        layoutStrip();
        button(NewTab, std::min<int>(stripRect.right, stripRect.left + stripLength - stripScroll) + px(4), top + px(4), L"\uE710", tipFor(L"New tab", "new-tab"));
        button(TabList, endOfTabs - px(40), top + px(4), L"\uE70D", L"All tabs");
    }
    if (tor && !inside) {
        RECT area { endOfTabs - px(162), top + px(8), endOfTabs - px(46), top + px(32) };
        // Without the tab row it is left of the toolbar's last buttons.
        if (side) area = { width - px(205), top + px(13), width - px(89), top + px(37) };
        buttons.push_back({ TorMenu, area, L"", L"Tor connection" });
        tool.uId = TorMenu;
        tool.rect = area;
        tool.lpszText = const_cast<wchar_t*>(L"Tor connection");
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    if (!inside) {
        button(Back, px(9), toolbar + px(8), L"\uE72B", L"Back (Alt+Left)");
        button(Forward, px(43), toolbar + px(8), L"\uE72A", L"Forward (Alt+Right)");
        button(Reload, px(77), toolbar + px(8), L"\uE72C", tipFor(L"Reload or stop", "reload"));
        if (compact) button(OpenInMainWindow, width - px(79), toolbar + px(8), L"\uE8A7", !webApp.empty() ? L"Open this page in Summit" : !privateMode && app.spaces().size() > 1 ? L"Open in main window (right-click: in a space)" : L"Open in main window");
        else {
            button(Home, px(111), toolbar + px(8), L"\uE80F", L"Home (Alt+Home)");
            button(Star, width - px(79), toolbar + px(8), L"\uE734", tipFor(L"Bookmark this page", "bookmark"));
        }
        bool extensions = !privateMode && !compact && app.extensions;
        if (extensions)
            button(ExtensionMenu, width - px(117), toolbar + px(8), L"\uEA86", L"Extensions (Alt+X)");
        button(Menu, width - px(41), toolbar + px(8), L"\uE712", L"Summit menu (Alt+F)");
        int used = px(extensions ? 125 : side && tor ? 213 : 87);
        // While a tab of this window has a player (Media Controls).
        if (hasMedia()) {
            button(MediaMenu, width - used - px(30), toolbar + px(8), L"\uE8D6", L"Media controls");
            used += px(38);
        }
        // Once there is a download (DownloadPanel.cpp).
        if (!app.downloads->items().empty()) {
            button(Downloads, width - used - px(30), toolbar + px(8), L"\uE896", tipFor(L"Downloads", "downloads"));
            used += px(38);
        }
        // In a narrow window the address goes first; the menu has it too.
        if (compact && width - used - px(38) - px(118) >= px(100)) {
            button(KeepAbove, width - used - px(30), toolbar + px(8), L"\uE718", above ? L"Do not keep above other windows" : L"Keep above other windows");
            used += px(38);
        }
        addressRect = { px(compact ? 118 : 152), toolbar + px(6), width - used, toolbar + px(42) };
        fieldMarks(button);
        // Buttons for the page, at the field's end.
        addressEnd = addressRect.right - px(12);
        for (const auto& each : pageButtons()) {
            addressEnd -= px(addressEnd == addressRect.right - px(12) ? 22 : 32);
            button(each.id, addressEnd, toolbar + px(8), each.glyph, each.help);
        }
    }
    layoutAddress();
    const int row = bookmarksRow();
    SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, px(500));
    layoutBookmarks(row ? RECT { start, inside ? top : barsTop + px(47), width, (inside ? top : barsTop + px(47)) + row } : RECT {}, [&](Button entry) {
        tool.uId = entry.id;
        tool.rect = entry.rect;
        tool.lpszText = const_cast<wchar_t*>(entry.help);
        buttons.push_back(entry);
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    });
    // Next to the page, below a bar that searches in it.
    const int device = responsive ? px(responsive->height()) : 0;
    if (responsive) responsive->place({ start, bars + top - device, width, bars + top });
    if (replacing) replacing->place({ start, barsTop + px(50) + row, width, bars + top - device });
    if (finding) {
        MoveWindow(find, width - px(371), barsTop + row + px(57), px(237), px(22), TRUE);
        button(FindPrev, width - px(112), barsTop + row + px(52), L"\uE70E", L"Previous match (Shift+Enter)");
        button(FindNext, width - px(78), barsTop + row + px(52), L"\uE70D", L"Next match (Enter)");
        button(EndFind, width - px(44), barsTop + row + px(52), L"\uE711", L"Close find (Esc)");
    }
    if (tabsInCaption()) {
        auto caption = [&](unsigned id, int fromRight, const wchar_t* glyph, const wchar_t* name) {
            int x = width - fromRight * captionWidth;
            buttons.push_back({ id, { x, top, x + captionWidth, top + px(38) }, glyph, name });
        };
        caption(MinimizeFrame, 3, L"\uE921", L"Minimize");
        if (IsZoomed(hwnd)) caption(ZoomFrame, 2, L"\uE923", L"Restore");
        else caption(ZoomFrame, 2, L"\uE922", L"Maximize");
        caption(CloseFrame, 1, L"\uE8BB", L"Close window");
    }
    if (noticed && tab() && tab()->captureKinds())
        button(StopCapture, width - px(42), noticeRect.top + px(2), L"\uE71A", L"Stop");
    else if (noticed && !noticeButtons.empty()) {
        // From the right, the first of them leftmost.
        auto dc = GetDC(hwnd);
        const Painter painter { dc };
        int end = width - px(10);
        for (size_t i = noticeButtons.size(); i--;) {
            const auto& label = noticeButtons[i].first;
            RECT area { end - painter.width(smallFont, label) - px(24), noticeRect.top + px(4), end, noticeRect.bottom - px(4) };
            buttons.push_back({ NoticeButton + unsigned(i), area, nullptr, label.c_str() });
            end = area.left - px(6);
        }
        // The arrow keys go from left to right.
        std::reverse(buttons.end() - std::ptrdiff_t(noticeButtons.size()), buttons.end());
        ReleaseDC(hwnd, dc);
    } else if (noticed) button(DismissNotice, width - px(42), noticeRect.top + px(2), L"\uE711", L"Close this notice");
    if (!IsRectEmpty(&toastRect)) {
        if (!toastButton.empty()) {
            RECT area { std::max(px(42), width - px(48) - px(28) - int(toastButton.size()) * px(9)), toastRect.top + px(4), width - px(48), toastRect.bottom - px(4) };
            buttons.push_back({ ToastAction, area, nullptr, toastButton.c_str() });
        }
        button(DismissToast, width - px(42), toastRect.top + px(2), L"\uE711", L"Close this message");
    }
}

// The field's text between the chip of a site search and what Tab would do.
// In place of the address field's icon (docs/mcp.md), or beside it.
void Window::fieldMarks(const PlaceButton& button)
{
    if (!remoteTip.empty()) button(RemoteControl, addressRect.left + px(2), addressRect.top + px(2), L"", remoteTip.c_str());
    if (tab() && tab()->offTheRecord)
        button(OffTheRecordMark, addressRect.left + px(remoteTip.empty() ? 2 : 34), addressRect.top + px(2), L"", L"This tab is off the record: it keeps no history, and its cookies and site data are forgotten when it leaves the site or closes");
}

// What the page on show offers, the most important first.
std::vector<Window::PageButton> Window::pageButtons()
{
    std::vector<PageButton> found;
    if (!agentTip.empty()) found.push_back({ StopAgent, L"\uE71A", agentTip.c_str() });
    if (tab() && !tab()->failed && (tab()->readerAvailable || tab()->readerActive))
        found.push_back({ ReaderView, L"\uE736", tab()->readerActive ? tipFor(L"Leave Reader view", "reader") : tipFor(L"Reader view", "reader") });
    feedsText = tab() && app.feeds ? app.feeds->button(*tab()) : std::wstring();
    if (!feedsText.empty()) found.push_back({ FeedButton, L"", feedsText.c_str() });
    if (tab() && app.translation && app.translation->offered(*tab()))
        found.push_back({ TranslateMenu, L"\uE8C1", app.translation->active(*tab()) ? L"Translated page: original or other languages" : L"Translate this page" });
    return found;
}

void Window::layoutAddress()
{
    if (IsRectEmpty(&addressRect)) return;
    auto dc = GetDC(hwnd);
    const Painter painter { dc };
    int left = addressRect.left + px((remoteTip.empty() ? 2 : 34) + (tab() && tab()->offTheRecord ? 32 : 0)), right = addressEnd - (addressEnd < addressRect.right - px(12) ? px(4) : 0);
    left = placeContainer(painter, placeConnection(painter, left, right), right);
    siteRect = hintRect = {};
    if (palette->site.Active()) {
        const int wide = std::min<int>(painter.width(smallFont, summit::win::wide(palette->site.Label())) + px(18), (right - left) / 2);
        siteRect = { left, addressRect.top + px(6), left + wide, addressRect.bottom - px(6) };
        left += wide + px(8);
    } else if (editing && !palette->hint.empty()) {
        const int wide = painter.width(smallFont, palette->hint) + painter.width(smallFont, L"Tab") + px(26);
        if (wide < (right - left) / 2) {
            hintRect = { right - wide, addressRect.top, right, addressRect.bottom };
            right -= wide + px(8);
        }
    }
    ReleaseDC(hwnd, dc);
    MoveWindow(address, left, addressRect.top + px(8), std::max(1, right - left), px(21), TRUE);
    showSite();
}

// Protected video (#608). One notice at a time, for the selected tab.
std::wstring Window::notice() const
{
    auto* current = tab();
    if (!current || fullscreen) return {};
    // A page using the camera, microphone or screen (#606) comes first.
    if (auto capture = current->captureNotice(); !capture.empty()) return capture;
    if (!current->status.empty()) return current->status;
    if (const auto translation = translationNotice()) return wide(translation->text);
    if (!app.unprotected.empty() && !app.unprotectedClosed) return app.unprotected;
    const auto& key = current->drmKeySystem;
    if (key.empty() || key == "-") return {};
    auto host = AddressHost(current->record.url);
    return protectedMediaNotice(*this, host.empty() ? "This site" : DisplayText(host, 80), key);
}

std::optional<TranslationNotice> Window::translationNotice() const
{
    auto* current = tab();
    if (!current || fullscreen || current->captureKinds() || !current->status.empty()) return std::nullopt;
    if (auto http = httpNotice()) return http;
    if (auto warning = warningNotice()) return warning;
    if (auto certificate = certificateNotice()) return certificate;
    if (!tor && current->failed && current->proxyScriptFailed)
        if (auto script = app.scriptNotice()) return script;
    if (app.captures)
        if (auto capture = app.captures->notice(*current)) return capture;
    if (app.translation)
        if (auto translation = app.translation->notice(*current)) return translation;
    if (!privateMode && !compact)
        if (auto safe = app.safeNotice()) return safe;
    if (!privateMode && app.extensions)
        if (auto text = app.extensions->blockingNotice(); !text.empty()) return TranslationNotice { std::move(text), {} };
    if (crashReportOffered(*this))
        return TranslationNotice { "Summit ended unexpectedly the last time.", { { "See Report…", kCrashReport }, { "Don’t Ask Again", kNoCrashReports } } };
    if (app.profileBack && !privateMode)
        return TranslationNotice { "Summit can read your profile again. Nothing is saved until Summit restarts.", { { "Restart Summit", "restart" } } };
    if (app.busyTabs)
        if (auto busy = app.busyTabs->notice(*this)) return busy;
    return regionalNotice(*this);
}

std::wstring Window::translationLook() const
{
    std::wstring look;
    if (tab() && app.translation && app.translation->offered(*tab())) look = app.translation->active(*tab()) ? L"active" : L"offered";
    if (const auto notice = translationNotice()) {
        look += L"#"; // one without buttons needs its room too
        for (const auto& [name, command] : notice->buttons) look += L"|" + wide(name);
    }
    return look;
}

void Window::translationChanged(Tab& changed)
{
    if (&changed != tab() || closing) return;
    if (translationLook() == translationShown) {
        // Only the text: how much has come.
        InvalidateRect(hwnd, &noticeRect, FALSE);
        return;
    }
    // Moving the page would close the list under the address field: later.
    if (palette && palette->visible()) {
        SetTimer(hwnd, noticeTimer, 500, nullptr);
        return;
    }
    noticeChanged(changed);
    if (const auto notice = translationNotice()) {
        // Every ordinary window has this one; Extensions.cpp says it once.
        if (!app.extensions || notice->text != app.extensions->blockingNotice()) announce(wide(notice->text));
    }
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
    if (!notice().empty()) showBars();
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
    auto title = !webApp.empty() ? (label(*tab()) == wide(webAppName) ? std::wstring() : label(*tab()) + L"  —  ") + wide(webAppName) : label(*tab()) + (tor ? L"  —  Summit Private Browsing with Tor" : privateMode ? L"  —  Summit Private" : L"  —  Summit");
    if (windowText(hwnd) != title) SetWindowTextW(hwnd, title.c_str());
    // With the focus in the field too, as long as nothing was typed: it is the
    // address of the page below.
    const auto now = windowText(address);
    if (!editing || (now == addressShown && !palette->site.Active())) {
        const auto& shown = tab()->asked.empty() ? record.url : tab()->asked;
        auto value = shown == "summit:home" ? std::wstring() : wide(shown);
        if (value != now) {
            fillAddress(value);
            if (editing) SendMessageW(address, EM_SETSEL, 0, -1);
        }
        addressShown = std::move(value);
        showSite();
    }
    connectionChanged();
    // The button for the page's feeds came or went with the page.
    if (app.feeds && feedsText != app.feeds->button(*tab())) layout();
    invalidateBars();
    if (!IsRectEmpty(&sideRect)) InvalidateRect(hwnd, &sideRect, FALSE);
}

// Of an ordinary window.
Colors usualColors(bool dark, COLORREF accent)
{
    Colors color;
    color.ink = dark ? RGB(233, 242, 242) : RGB(25, 44, 46);
    color.soft = dark ? RGB(164, 181, 188) : RGB(76, 96, 103);
    color.faint = dark ? RGB(99, 112, 118) : RGB(164, 176, 181);
    color.bar = dark ? RGB(40, 46, 52) : RGB(242, 246, 247);
    color.input = dark ? RGB(31, 35, 42) : RGB(255, 255, 255);
    color.strip = dark ? RGB(22, 33, 40) : RGB(220, 230, 234);
    color.over = dark ? RGB(60, 74, 80) : RGB(204, 218, 225);
    color.accent = accent;
    color.page = dark ? RGB(23, 29, 34) : RGB(251, 252, 251);
    return color;
}

Colors Window::colors() const
{
    auto color = usualColors(dark, accentShown);
    if (privateMode) { color.strip = RGB(41, 32, 62); color.bar = RGB(57, 47, 77); color.accent = RGB(197, 171, 255); }
    if (tor) { color.strip = RGB(36, 16, 52); color.bar = RGB(60, 28, 86); color.accent = RGB(214, 160, 255); }
    if (highContrast) {
        // Private and Tor windows too: their names are in the title.
        color.bar = color.input = color.strip = color.page = GetSysColor(COLOR_WINDOW);
        color.ink = color.soft = GetSysColor(COLOR_WINDOWTEXT);
        color.faint = GetSysColor(COLOR_GRAYTEXT);
        color.accent = GetSysColor(COLOR_HIGHLIGHT);
        color.over = mix(color.bar, color.ink, 25);
    }
    return color;
}

Colors Window::barColors() const
{
    const auto usual = colors();
    if (highContrast) return usual;
    const auto* shown = tab();
    return shown && shown->siteColor && shown->page && !shown->failed && app.profile.useWebsiteColors && !privateMode ? websitecolors::on(*shown->siteColor, usual) : usual;
}

unsigned Window::hit(POINT point) const
{
    if (fullscreen) return 0;
    for (const auto& button : buttons)
        if (PtInRect(&button.rect, point)) return button.enabled ? button.id : 0;
    if (PtInRect(&addressRect, point)) return AddressBar;
    return 0;
}
// What a tab without a page shows: the start page, Tor's state or an error.
void Window::paintStart(HDC buffer, const Colors& color, Tab& shown, RECT area, POINT origin)
{
    const auto [ink, soft, faint, bar, input, strip, over, accent, page] = color;
    const Painter painter { buffer };
    if (shown.mirror) {
        painter.fill(area, page);
        auto* owner = app.findTab(shown.id);
        const auto image = owner && app.pictures ? app.pictures->find(*owner) : nullptr;
        if (image) {
            auto dc = CreateCompatibleDC(buffer);
            auto old = SelectObject(dc, image);
            SetStretchBltMode(buffer, HALFTONE);
            StretchBlt(buffer, area.left, area.top, area.right - area.left, area.bottom - area.top,
                dc, 0, 0, PagePictures::kWidth, PagePictures::kHeight, SRCCOPY);
            SelectObject(dc, old);
            DeleteDC(dc);
        } else painter.text(area, font, ink, L"Click to use this tab here");
        return;
    }
    if (shown.popped) {
        const int middle = (area.top + area.bottom) / 2;
        painter.fill(area, page);
        painter.text({ area.left, middle - px(60), area.right, middle - px(20) }, icons, soft, L"\uE7F4");
        painter.text({ area.left, middle - px(16), area.right, middle + px(12) }, font, ink, L"The video plays in Picture in Picture.");
        painter.text({ area.left, middle + px(14), area.right, middle + px(40) }, smallFont, soft, L"Click here to bring it back.");
        return;
    }
    if (shown.page && !shown.failed) {
        if (shown.covered) painter.fill(area, app.tools->background(shown));
        return;
    }
    auto fill = [&](RECT r, COLORREF shade) { painter.fill(r, shade); };
    auto text = [&](RECT r, HFONT face, COLORREF shade, const wchar_t* caption) { painter.text(r, face, shade, caption); };
    // From here on x counts from the page's left edge.
    SetViewportOrgEx(buffer, area.left - origin.x, -origin.y, nullptr);
    auto width = area.right - area.left;
    fill({ 0, area.top, width, area.bottom }, page);
    auto y = area.top + (area.bottom - area.top) * 2 / 5;
    if (tor && !shown.failed) {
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
            : !shown.record.url.empty() ? L"Opens " + wide(DisplayAddress(shown.record.url)) + L" once connected."
            : L"Search with DuckDuckGo’s onion service or enter an address above. "
              L"Pages, cookies and site data of Tor windows stay in memory and end with the last Tor window.";
        RECT lines { px(40), y + px(36), width - px(40), y + px(112) };
        SelectObject(buffer, smallFont);
        SetTextColor(buffer, soft);
        DrawTextW(buffer, detail.c_str(), -1, &lines, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (state.phase == "failed")
            text({ 0, y + px(116), width, y + px(146) }, smallFont, accent, tryAgainWith(L"to try again, or choose other bridges from the Tor button").c_str());
        RECT limits { px(40), y + px(156), width - px(40), y + px(232) };
        SelectObject(buffer, smallFont);
        SetTextColor(buffer, soft);
        DrawTextW(buffer, L"Summit isn’t Tor Browser: sites can tell it apart from Tor Browser users. Use Tor Browser when your safety depends on it.",
            -1, &limits, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
    } else if (shown.failed) {
        auto taken = paintFailure(buffer, color, shown, area.top, area.bottom, width);
        OffsetRect(&taken, area.left, 0);
        if (&shown == tab()) failureRect = taken;
    } else {
        int side = px(80);
        auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
            IMAGE_ICON, side, side, LR_SHARED));
        DrawIconEx(buffer, (width - side) / 2, y - side - px(12), icon, side, side, 0, nullptr, DI_NORMAL);
        text({ 0, y, width, y + px(53) }, largeFont, ink, privateMode ? L"Summit Private" : L"Summit");
        auto hint = privateMode ? L"History and site data stay out of your regular profile."
            : L"Search with " + searchEngineName() + L" or enter an address above.";
        text({ px(16), y + px(57), width - px(16), y + px(87) }, font, soft, hint.c_str());
        text({ 0, y + px(122), width, y + px(153) }, smallFont, accent,
            startHints().c_str());
    }
    SetViewportOrgEx(buffer, -origin.x, -origin.y, nullptr);
}

// The start page's line of keys, as the person has them.
static std::wstring startHints()
{
    std::wstring hints;
    for (const auto& [command, words] : { std::pair { "focus-address", L"Address bar" }, { "new-tab", L"New tab" }, { "show-bookmarks", L"Bookmarks" } })
        if (const auto keys = shortcutFor(command); !keys.empty()) hints += (hints.empty() ? L"" : L"          ") + keys + L"    " + words;
    return hints;
}

// The field while a debugging client uses Summit: diagonal stripes and a robot.
static void stripes(HDC dc, RECT area, COLORREF color, int width)
{
    const int state = SaveDC(dc), height = area.bottom - area.top;
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    SelectObject(dc, GetStockObject(NULL_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    for (int x = area.left - height; x < area.right; x += 2 * width) {
        const POINT band[] { { x, area.bottom }, { x + height, area.top }, { x + height + width, area.top }, { x + width, area.bottom } };
        Polygon(dc, band, 4);
    }
    RestoreDC(dc, state);
}

static void paintRobot(HDC dc, RECT place, int side)
{
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), ui::robotSize, -ui::robotSize, 1, 32, BI_RGB };
    void* pixels = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) return;
    std::copy(ui::robotPixels.begin(), ui::robotPixels.end(), static_cast<uint32_t*>(pixels));
    auto source = CreateCompatibleDC(dc);
    auto old = SelectObject(source, bitmap);
    GdiAlphaBlend(dc, (place.left + place.right - side) / 2, (place.top + place.bottom - side) / 2, side, side, source, 0, 0, ui::robotSize, ui::robotSize,
        { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA });
    SelectObject(source, old);
    DeleteDC(source);
    DeleteObject(bitmap);
}

// The sign of a feed: a dot and two bows, drawn to the pixel at every scale.
static void paintFeedSign(HDC dc, RECT place, int side, COLORREF ink)
{
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB };
    void* pixels = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) return;
    constexpr int kFine = 4;
    auto* out = static_cast<uint32_t*>(pixels);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            int inside = 0;
            for (int n = 0; n < kFine * kFine; ++n) {
                const double across = (x + (n % kFine + .5) / kFine) / side, up = 1 - (y + (n / kFine + .5) / kFine) / side;
                const double bow = std::hypot(across, up), dot = std::hypot(across - .15, up - .15);
                inside += dot < .15 || (bow > .46 && bow < .62) || (bow > .82 && bow < .98);
            }
            const auto part = [&](int value) { return uint32_t(value * inside / (kFine * kFine)); };
            *out++ = part(255) << 24 | part(GetRValue(ink)) << 16 | part(GetGValue(ink)) << 8 | part(GetBValue(ink));
        }
    Painter { dc }.icon(bitmap, side, (place.left + place.right - side) / 2, (place.top + place.bottom - side) / 2);
    DeleteObject(bitmap);
}

// A masquerade mask, as air/OS draws it (src/ui/Chrome.cpp).
static void paintMask(HDC dc, RECT place, int side, COLORREF ink)
{
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB };
    void* pixels = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) return;
    constexpr int kFine = 4;
    // The right half's edge from the middle, above and below it.
    constexpr std::array<std::pair<double, double>, 4> upper { { { 0, -2 }, { 3, -4 }, { 9, -5 }, { 9, -5 } } }, lower { { { 0, 2.5 }, { 4, 5.5 }, { 8, 3 }, { 9, -5 } } };
    const auto edge = [](const auto& line, double at) {
        for (size_t i = 1; i < line.size(); ++i)
            if (at <= line[i].first) return line[i - 1].second + (line[i].second - line[i - 1].second) * (at - line[i - 1].first) / std::max(.001, line[i].first - line[i - 1].first);
        return line.back().second;
    };
    auto* out = static_cast<uint32_t*>(pixels);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            int inside = 0;
            for (int n = 0; n < kFine * kFine; ++n) {
                const double across = std::abs((x + (n % kFine + .5) / kFine) * 20 / side - 10), down = (y + (n / kFine + .5) / kFine) * 20 / side - 10;
                const bool eye = std::hypot((across - 4.5) / 2.4, down / 1.6) < 1;
                inside += across < 9 && down > edge(upper, across) && down < edge(lower, across) && !eye;
            }
            const auto part = [&](int value) { return uint32_t(value * inside / (kFine * kFine)); };
            *out++ = part(255) << 24 | part(GetRValue(ink)) << 16 | part(GetGValue(ink)) << 8 | part(GetBValue(ink));
        }
    Painter { dc }.icon(bitmap, side, (place.left + place.right - side) / 2, (place.top + place.bottom - side) / 2);
    DeleteObject(bitmap);
}

void Window::paint(HDC target, RECT dirty)
{
    if (!tab() || IsRectEmpty(&dirty)) return;
    const auto* split = shownTiling();
    const bool start = split || !tab()->page || tab()->failed || tab()->covered || tab()->popped;
    // Around a page of a device's size.
    if (RECT around {}; !start && tab()->responsive.active && IntersectRect(&around, &dirty, &pageRect)) {
        const auto color = colors();
        Painter { target }.fill(around, mix(color.bar, color.ink, 40));
    }
    if (!start && dirty.bottom > pageRect.top) {
        // The page paints itself: the bar above it and the sidebar are left.
        RECT above = dirty, beside {};
        above.bottom = pageRect.top;
        if (IntersectRect(&beside, &dirty, &sideRect) && dirty.top < pageRect.top && !EqualRect(&beside, &dirty)) {
            // With the address field in it the sidebar stands beside the bar too.
            if (sideRect.top < pageRect.top) {
                if (sideOnRight()) above.right = std::min(above.right, sideRect.left);
                else above.left = std::max(above.left, sideRect.right);
            }
            paint(target, above);
            paint(target, beside);
            return;
        }
        dirty = IsRectEmpty(&beside) ? above : beside;
    }
    if (dirty.right <= dirty.left || dirty.bottom <= dirty.top) return;
    auto buffer = CreateCompatibleDC(target);
    auto bitmap = CreateCompatibleBitmap(target, dirty.right - dirty.left, dirty.bottom - dirty.top);
    auto previous = SelectObject(buffer, bitmap);
    SetViewportOrgEx(buffer, -dirty.left, -dirty.top, nullptr);
    SetBkMode(buffer, TRANSPARENT);
    const auto color = colors();
    const auto [ink, soft, faint, bar, input, strip, over, accent, page] = color;
    const Painter painter { buffer };
    auto fill = [&](RECT r, COLORREF shade, int radius = 0) { painter.fill(r, shade, px(radius)); };
    auto text = [&](RECT r, HFONT face, COLORREF shade, const wchar_t* caption, UINT alignment = DT_CENTER) {
        painter.text(r, face, shade, caption, alignment);
    };
    if (!fullscreen) {
        const auto own = barColors();
        fill(tabRow, own.bar);
        if (!vertical() && !compact) fill({ 0, tabRow.top, tabRow.right, tabRow.top + px(38) }, strip);
        if (!IsRectEmpty(&noticeRect)) {
            auto message = notice();
            const bool translation = !noticeButtons.empty();
            const bool plain = translation || highContrast;
            fill(noticeRect, highContrast ? bar : translation ? mix(bar, accent, 14) : dark ? RGB(66, 54, 24) : RGB(255, 243, 205));
            auto words = plain ? ink : dark ? RGB(250, 236, 200) : RGB(74, 55, 0);
            auto kinds = tab() ? tab()->captureKinds() : 0;
            text({ noticeRect.left + px(10), noticeRect.top, noticeRect.left + px(38), noticeRect.bottom }, icons, words,
                translation ? app.captures && tab() && app.captures->notice(*tab()) ? L"\uE722" : noticeButtons.front().second == "proxy-none" ? L"\uE774" : noticeButtons.front().second == "unload" ? L"\uE945" : noticeButtons.front().second == "restart" || noticeButtons.front().second.starts_with("safe-") || noticeButtons.front().second == kCrashReport || (warningNotice() && !tab()->warning->offTheRecord && !tab()->warning->missingContainer) || certificateNotice() ? L"\uE7BA" : noticeButtons.front().second == kRegionalOn ? L"\uE72E" : warningNotice() ? L"\uE774" : L"\uE8C1" : kinds & 4 ? L"\uE7F4" : kinds & 2 ? L"\uE714" : kinds ? L"\uE720" : L"\uE7BA");
            LONG end = noticeRect.right - px(48);
            for (const auto& b : buttons) if (b.id == NoticeButton) end = b.rect.left - px(10);
            text({ noticeRect.left + px(42), noticeRect.top, end, noticeRect.bottom }, smallFont, words,
                message.c_str(), DT_LEFT);
        }
        if (!IsRectEmpty(&toastRect)) {
            fill(toastRect, mix(bar, accent, 14));
            text({ toastRect.left + px(14), toastRect.top, toastRect.right - px(140), toastRect.bottom }, smallFont, ink, toast.c_str(), DT_LEFT);
        }
        const bool inside = addressInside();
        paintStrip(painter, vertical() ? sideColors() : color);
        paintSideMedia(painter, sideColors(&sideMediaRect));
        auto field = addressRect;
        const bool asksOffTheRecord = tab()->warning && (tab()->warning->offTheRecord || tab()->warning->missingContainer);
        if (webApp.empty()) {
            fill(addressRect, editing ? accent : highContrast ? ink : strip, 9);
            InflateRect(&field, -px(editing ? 2 : 1), -px(editing ? 2 : 1));
            fill(field, input, 8);
        } else {
            // The page's title, and its site when it is not the app's.
            const auto site = appOutside();
            int left = addressRect.left + px(8);
            for (const auto& b : buttons) if (b.id == SiteInfo) left = b.rect.right + px(6);
            text({ left, addressRect.top, addressEnd - px(6), addressRect.bottom }, font, ink,
                (site.empty() ? label(*tab()) : site + L"  —  " + label(*tab())).c_str(), DT_LEFT);
        }
        if (!webApp.empty()) { }
        else if (!remoteTip.empty()) stripes(buffer, { field.left + px(3), field.top + px(1), field.right - px(3), field.bottom - px(1) },
            mix(input, RGB(240, 150, 40), dark ? 34 : 26), px(7));
        else if (const int past = tab()->offTheRecord ? px(32) : 0; connectionShown == Connection::None) text({ field.left + past + px(4), field.top, field.left + past + px(33), field.bottom }, icons,
            tab()->failed && !asksOffTheRecord && !highContrast ? RGB(216, 98, 58) : soft,
            asksOffTheRecord ? L"\uE774" : tab()->failed ? L"\uE7BA" : tab()->page && !editing ? L"\uE774" : L"\uE721");
        if (!IsRectEmpty(&siteRect)) {
            fill(siteRect, mix(input, accent, dark ? 35 : 16), 6);
            text(siteRect, smallFont, ink, wide(palette->site.Label()).c_str());
        }
        if (!IsRectEmpty(&hintRect)) {
            const int key = painter.width(smallFont, L"Tab") + px(12);
            const RECT cap { hintRect.left, hintRect.top + px(8), hintRect.left + key, hintRect.bottom - px(8) };
            fill(cap, mix(input, ink, 12), 4);
            text(cap, smallFont, soft, L"Tab");
            text({ cap.right + px(8), hintRect.top, hintRect.right, hintRect.bottom }, smallFont, soft, palette->hint.c_str(), DT_LEFT);
        }
        if (const int down = (inside ? tabRow.top - px(8) : addressRect.bottom) + bookmarksRow(); finding) fill({ tabRow.right - px(382), down + px(10), tabRow.right - px(124), down + px(42) }, input, 7);
        // The buttons of the row itself, not those of the tabs above it, the
        // address field and the messages under it.
        const auto onBar = [&, row = RECT { 0, addressRect.top, tabRow.right, addressRect.bottom + bookmarksRow() }](const RECT& r) {
            RECT both;
            return !inside && r.top >= row.top - px(4) && r.bottom <= row.bottom + px(4) && !IntersectRect(&both, &r, &addressRect);
        };
        for (auto& b : buttons) {
            const auto color = onBar(b.rect) ? own : !IsRectEmpty(&sideRect) && b.rect.left >= sideRect.left && b.rect.right <= sideRect.right && b.rect.top >= sideRect.top ? sideColors(&b.rect) : colors();
            const auto [ink, soft, faint, bar, input, strip, over, accent, page_] = color;
            auto* glyph = b.glyph;
            bool selected = false;
            auto page = tab()->page;
            switch (b.id) {
            case Back: b.enabled = tab()->canGoBack(); break;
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
            if (b.id == ReaderView) selected = tab()->readerActive;
            if (b.id == KeepAbove && (selected = above)) glyph = L"\uE840";
            if (b.id == TranslateMenu) selected = app.translation->active(*tab());
            if (b.id >= NoticeButton && b.id < NoticeButton + noticeButtons.size()) {
                // The first is what the notice is about.
                const bool main = b.id == NoticeButton && noticeButtons.size() > 1;
                fill(b.rect, main ? hover == b.id ? mix(accent, ink, 20) : accent : mix(strip, ink, hover == b.id ? 22 : 12), 5);
                text(b.rect, smallFont, main ? inkOn(accent) : ink, b.help);
                continue;
            }
            if (b.id == MinimizeFrame || b.id == ZoomFrame || b.id == CloseFrame) {
                auto foreground = ink;
                if (hover == b.id) {
                    fill(b.rect, highContrast ? GetSysColor(COLOR_HIGHLIGHT) : b.id == CloseFrame ? RGB(196, 43, 28) : over);
                    if (highContrast) foreground = GetSysColor(COLOR_HIGHLIGHTTEXT);
                    else if (b.id == CloseFrame) foreground = RGB(255, 255, 255);
                }
                text(b.rect, tinyIcons, foreground, glyph);
                continue;
            }
            if (b.id == SiteInfo) {
                paintConnection(painter, color, b);
                continue;
            }
            if (b.id == ContainerChip) {
                paintContainer(painter, color, b);
                continue;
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
            if (b.id >= BarEntry && b.id < BarEntryEnd) {
                paintBookmark(painter, color, b);
                continue;
            }
            if (b.id == MediaCard) continue; // paintSideMedia
            if (b.id >= SpaceButton && b.id < MoreSpaces) {
                paintSpace(painter, color, b);
                continue;
            }
            if (b.id == RemoteControl) {
                if (hover == b.id) fill(b.rect, over, 6);
                paintRobot(buffer, b.rect, px(ui::robotSize));
                continue;
            }
            if (b.id == OffTheRecordMark) {
                if (hover == b.id) fill(b.rect, over, 6);
                paintMask(buffer, b.rect, px(18), highContrast ? ink : dark ? RGB(197, 171, 255) : RGB(108, 72, 176));
                continue;
            }
            if (b.id == FeedButton) {
                if (hover == b.id) fill(b.rect, over, 6);
                paintFeedSign(buffer, b.rect, px(14), app.feeds->follows(*tab()) ? accent : ink);
                continue;
            }
            if (b.id == ToastAction) {
                fill(b.rect, hover == b.id ? mix(accent, ink, 20) : accent, 5);
                text(b.rect, smallFont, inkOn(accent), toastButton.c_str());
                continue;
            }
            if (hover == b.id && b.enabled) fill(b.rect, heldButton == b.id ? mix(over, ink, 14) : over, 6);
            if (b.id == Downloads) {
                paintDownloads(painter, color, b);
                continue;
            }
            if (b.id == NewTab && b.rect.right - b.rect.left > px(40)) {
                const int past = b.rect.left + px(32);
                text({ b.rect.left, b.rect.top, past, b.rect.bottom }, icons, ink, glyph);
                // Whole or not at all.
                if (const RECT words { past + px(2), b.rect.top, b.rect.right - px(4), b.rect.bottom }; painter.width(smallFont, L"New tab") <= words.right - words.left)
                    text(words, smallFont, ink, L"New tab", DT_LEFT);
                continue;
            }
            text(b.rect, icons, !b.enabled ? faint :
                selected ? accent : ink, glyph);
        }
        paintBarMark(painter, own);
        paintFocus(painter, focusInStrip || inside ? color : own);
        fill({ tabRow.left, tabRow.bottom - 1, tabRow.right, tabRow.bottom }, own.strip);
        if (tab()->loading) {
            LONG end = LONG(tabRow.right * std::clamp(tab()->progress, .03, 1.));
            if (!inside) fill({ 0, tabRow.bottom - px(2), end, tabRow.bottom }, own.accent);
            else if (const LONG left = addressRect.left + px(5), room = std::max<LONG>(0, addressRect.right - px(5) - left); room)
                fill({ left, addressRect.bottom + px(1), left + LONG(room * std::clamp(tab()->progress, .03, 1.)), addressRect.bottom + px(3) }, color.accent);
        }
    }
    if (start && dirty.bottom > pageRect.top) {
        if (split) {
            fill(pageRect, strip);
            // The pane the toolbar goes by.
            auto ring = frameOf(*tab());
            InflateRect(&ring, px(2), px(2));
            fill(ring, accent, 3);
            for (auto id : split->Tabs())
                if (auto* pane = findTab(id)) paintStart(buffer, color, *pane, frameOf(*pane), { dirty.left, dirty.top });
        } else paintStart(buffer, color, *tab(), pageRect, { dirty.left, dirty.top });
    }
    SetViewportOrgEx(buffer, -dirty.left, -dirty.top, nullptr);
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top,
        buffer, dirty.left, dirty.top, SRCCOPY);
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}
void Window::stepsMenu(unsigned button)
{
    KillTimer(hwnd, holdTimer);
    heldButton = 0;
    const auto place = std::ranges::find(buttons, button, &Button::id);
    if (!tab() || !tab()->page || place == buttons.end()) return;
    const auto list = WKPageGetBackForwardList(tab()->page);
    const int count = int(button == Back ? WKBackForwardListGetBackListCount(list) : WKBackForwardListGetForwardListCount(list));
    PopupMenu items;
    for (int step = 1; step <= count; ++step) {
        const auto item = WKBackForwardListGetItemAtIndex(list, button == Back ? -step : step);
        if (!item) break;
        PageRecord record;
        record.url = urlString(adopt(WKBackForwardListItemCopyURL(item)).get());
        record.title = utf8(string(adopt(WKBackForwardListItemCopyTitle(item)).get()));
        std::shared_ptr<const void> wanted(WKRetain(item), WKRelease);
        items.add(PopupMenu::plain(label(record)), [id = tab()->id, wanted] {
            // The page may have gone on while the menu was open.
            auto* tab = tabWithID(id);
            if (!tab || !tab->page) return;
            const auto list = WKPageGetBackForwardList(tab->page);
            for (int at = -int(WKBackForwardListGetBackListCount(list)); at <= int(WKBackForwardListGetForwardListCount(list)); ++at)
                if (at && WKBackForwardListGetItemAtIndex(list, at) == wanted.get()) {
                    tab->loadStart = LoadStart::Person;
                    tab->quiet.Starts(true);
                    WKPageGoToBackForwardListItem(tab->page, static_cast<WKBackForwardListItemRef>(wanted.get()));
                    return;
                }
        });
        items.icon(pageIcon(record.url, px(16), unrecorded()));
    }
    if (!count) return;
    POINT point { place->rect.left, place->rect.bottom };
    ClientToScreen(hwnd, &point);
    items.show(hwnd, point);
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
        AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), id, itemText(id, name).c_str());
    };
    auto submenu = [&](const wchar_t* name) {
        auto menu = CreatePopupMenu();
        AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), name);
        return menu;
    };
    auto separator = [](HMENU menu) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
    std::optional<PopupMenu> spaceItems;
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
        add(menu, HistoryMenu, L"Search &history\tCtrl+H");
        add(menu, UndoClose, L"Reopen closed tab\tCtrl+Shift+T", !privateMode && !app.closedID().empty());
        cleanedMenu(menu);
        if (!privateMode) add(menu, OtherDevicesTabs, L"Tabs from other de&vices");
        add(menu, ClearHistory, L"Clear history…\tCtrl+Shift+Del", !profile.history.empty() || (app.ownHistories && !app.ownHistories->Empty()) || !profile.closedSessions.empty() || !profile.recentlyCleaned.empty() || app.formValues() || !app.downloads->items().empty());
        separator(menu);
        pages(menu, app.historyOf(tab()).history, 30);
    };
    if (kind == TorMenu) {
        auto status = torStatus();
        add(root, 0, status.c_str(), false);
        separator(root);
        add(root, TorNewConnection, (L"New Tor connection for this &site\t" + shortcutFor("new-tor-circuit")).c_str(), app.torReady() && tab()->page);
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
        menuTabs = listedKeys();
        const auto here = menuTabs.size();
        for (unsigned i = 0; i < here; ++i)
            add(root, ChooseTab + i, escape(listed(menuTabs[i]).title).c_str(), true, tab() && tab()->id == menuTabs[i]);
        // Those of the other spaces, with the name of theirs.
        for (const auto& item : tabs) {
            if (inStrip(*item) || item->lockedAway()) continue;
            if (menuTabs.size() == here) separator(root);
            add(root, ChooseTab + unsigned(menuTabs.size()), escape(label(*item) + L" — " + spaceWords(*item)).c_str());
            menuTabs.push_back(item->id);
        }
        separator(root);
        add(root, CloseTab, L"Close current tab\tCtrl+W");
        add(root, CloseDuplicateTabs, L"Close &duplicate tabs", tabs.size() > 1);
        add(root, UnloadOtherTabs, L"&Unload other tabs", tabs.size() > 1);
        separator(root);
        add(root, VerticalTabs, L"&Vertical tabs", true, profile.verticalTabs);
    } else {
        if (compact) {
            add(root, OpenInMainWindow, webApp.empty() ? L"Open in &main window" : L"Open this page in &Summit");
            if (!privateMode && webApp.empty() && app.spaces().size() > 1) homeSpacesMenu(spaceItems.emplace(submenu(L"Open in s&pace"), SpaceItem));
            add(root, KeepAbove, L"&Keep above other windows", true, above);
            separator(root);
        }
        add(root, NewTab, L"New &tab\tCtrl+T");
        containerMenu(root);
        add(root, NewWindow, L"New &window\tCtrl+N");
        add(root, PrivateWindow, L"New &private window\tCtrl+Shift+N");
        add(root, TorWindow, L"New private window with T&or\tAlt+Shift+N");
        if (std::ranges::any_of(app.windows, [](auto& window) { return window->privateMode; })) add(root, LockPrivate, L"&Lock private windows");
        add(root, OpenFile, L"&Open file…\tCtrl+O");
        const bool shown = tab() && tab()->page && !tab()->failed;
        add(root, PrintPage, (L"P&rint…\t" + shortcutFor("print")).c_str(), shown);
        separator(root);
        if (!compact) {
            auto tabMenu = submenu(L"T&abs");
            const auto* current = strip.Find(tab()->id);
            add(tabMenu, PinTab, current && current->pinned ? L"Un&pin tab" : L"&Pin tab");
            add(tabMenu, GroupTab, L"New &group with this tab…", current && !current->pinned);
            add(tabMenu, RenameTab, L"Re&name tab…");
            add(tabMenu, TabIcon, L"C&hange icon…");
            add(tabMenu, DuplicateTab, L"&Duplicate tab", !tab()->record.url.empty());
            add(tabMenu, MuteTab, L"&Mute tab", true, tab()->muted);
            add(tabMenu, SplitView, tilingOf(tab()->id) ? L"End sp&lit view" : L"Sp&lit view", true);
            add(tabMenu, MoveTabBack, L"Move tab &back\tCtrl+Shift+PgUp");
            add(tabMenu, MoveTabForward, L"Move tab &forward\tCtrl+Shift+PgDn");
            add(tabMenu, TabToNewWindow, L"Move tab to ne&w window", tabs.size() > 1);
            add(tabMenu, OpenInSmallWindow, L"Open in small windo&w", available("small-window"));
            add(tabMenu, MergeWindows, L"Merge &all windows", available("merge-windows"));
            separator(tabMenu);
            add(tabMenu, TidyTabs, L"Tid&y tabs", tabs.size() > 1);
            add(tabMenu, SortBySite, L"Sort by &site", tabs.size() > 1);
            add(tabMenu, SortByTitle, L"Sort by &title", tabs.size() > 1);
            add(tabMenu, CloseDuplicateTabs, L"&Close duplicate tabs", tabs.size() > 1);
            add(tabMenu, UnloadOtherTabs, L"&Unload other tabs", tabs.size() > 1);
            add(tabMenu, UndoClose, L"&Reopen closed tab\tCtrl+Shift+T", !privateMode && !app.closedID().empty());
            separator(tabMenu);
            add(tabMenu, VerticalTabs, L"&Vertical tabs", true, profile.verticalTabs);
            add(tabMenu, SidebarCollapse, L"Tab &icons only", profile.verticalTabs, profile.verticalTabsCollapsed);
            if (spacesOn()) add(tabMenu, NewSpace, L"N&ew space…", app.spaces().size() < kMaxSpaces);
            if (!privateMode) add(tabMenu, NewLiveFolder, L"New &live folder…");
            const auto hours = CloseUnusedHours(profile.tabPreferences.closeUnusedHours);
            auto unused = CreatePopupMenu();
            AppendMenuW(tabMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(unused), L"Close tabs not used f&or");
            unsigned choice = CloseUnused;
            for (int one : kCloseUnusedChoices)
                add(unused, choice++, !one ? L"Never" : (std::to_wstring(one < 24 ? one : one / 24) + (one < 24 ? L" hours" : one == 24 ? L" day" : L" days")).c_str(), true, hours == one);
        }
        if (const auto panels = app.extensions ? app.extensions->sidebars().choices(*this) : std::vector<ExtensionSidebars::Choice>(); !panels.empty()) {
            auto sidebars = submenu(L"Sid&ebar");
            for (size_t i = 0; i < panels.size() && i < ExtensionPanelLimit; ++i) add(sidebars, ExtensionPanel + unsigned(i), escape(panels[i].title).c_str(), true, panels[i].shown);
            separator(sidebars);
            add(sidebars, CloseExtensionPanel, L"&Close sidebar", std::ranges::any_of(panels, &ExtensionSidebars::Choice::shown));
        }
        if (spacesOn()) spacesMenu(spaceItems.emplace(submenu(L"Spa&ces"), SpaceItem));
        auto bookmarks = submenu(L"&Bookmarks");
        const auto* marked = profile.bookmarks.FindURL(tab()->record.url);
        add(bookmarks, Star, ((marked ? L"&Remove bookmark\t" : L"&Bookmark this page\t") + shortcutFor("bookmark")).c_str(), tab()->page && !tab()->failed);
        add(bookmarks, EditBookmark, L"&Edit bookmark…", marked);
        if (!compact) add(bookmarks, BookmarkTabs, L"Bookmark all &tabs…");
        add(bookmarks, NewBookmarkFolder, L"New &folder…");
        if (!privateMode) add(bookmarks, AddReading, (L"Add to reading &list\t" + shortcutFor("add-reading-list")).c_str(), available("add-reading-list"));
        separator(bookmarks);
        const auto unread = CountUnread(profile.readingList);
        add(bookmarks, ShowReading, (L"Rea&ding list" + (unread ? L" (" + std::to_wstring(unread) + L" unread)" : std::wstring())).c_str());
        add(bookmarks, ShowFeeds, L"&Feeds");
        add(bookmarks, ShowBookmarks, (L"&Show all bookmarks\t" + shortcutFor("show-bookmarks")).c_str());
        if (!compact) add(bookmarks, BookmarksBar, (L"Bookmarks &bar\t" + shortcutFor("bookmarks-bar")).c_str(), true, profile.showBookmarksBar);
        separator(bookmarks);
        add(bookmarks, ImportBrowser, L"&Import from another browser…");
        add(bookmarks, ExportBookmarksFile, L"E&xport bookmarks…", profile.bookmarks.Count());
        separator(bookmarks);
        const auto items = [&](const BookmarkNode& folder) { return BookmarkMenuFolder(folder, profile.bookmarks, profile.history); };
        if (!profile.bookmarks.Bar().children.empty()) {
            auto bar = CreatePopupMenu();
            bookmarkItems(bar, items(profile.bookmarks.Bar()));
            AppendMenuW(bookmarks, MF_POPUP, reinterpret_cast<UINT_PTR>(bar), L"On the ba&r");
        }
        if (profile.bookmarks.Bar().children.empty() || !profile.bookmarks.Other().children.empty()) bookmarkItems(bookmarks, items(profile.bookmarks.Other()));
        history(submenu(L"&History"));
        add(root, Downloads, L"&Downloads\tCtrl+J");
        separator(root);
        auto zoom = submenu((L"&Zoom   " + wide(ZoomLabel(tab()->zoom))).c_str());
        add(zoom, ZoomIn, L"Zoom in\tCtrl++");
        add(zoom, ZoomOut, L"Zoom out\tCtrl+-");
        add(zoom, ZoomReset, L"Reset zoom\tCtrl+0");
        auto page = submenu(L"Pa&ge");
        const bool web = webPage();
        add(page, SavePage, (L"Sa&ve page as…\t" + shortcutFor("save-page")).c_str(), shown);
        add(page, SavePDF, (L"Save as P&DF…\t" + shortcutFor("save-pdf")).c_str(), shown);
        separator(page);
        add(page, ReaderView, tab()->readerActive ? L"Leave &Reader view\tCtrl+Alt+R" : L"&Reader view\tCtrl+Alt+R", web && (tab()->readerAvailable || tab()->readerActive));
        add(page, ReaderAlways, L"&Always use Reader on this site", web && !unrecorded(), web && readerAlways());
        if (tab()->offTheRecord) add(page, EndOffTheRecord, L"End off-the-record &visit");
        else if (!privateMode && webApp.empty()) add(page, GoOffTheRecord, L"Reload &off the record", tab()->canGoOffTheRecord());
        if (!tor) add(page, TranslatePage, L"&Translate page", web && !tab()->readerActive);
        if (!tor) add(page, TranslateText, L"Translate te&xt…");
        separator(page);
        if (!unrecorded() && syncsTabs(app)) appendSendMenu(page, *this);
        add(page, PopVideo, L"&Picture in Picture\tCtrl+Shift+P", web, tab()->popped);
        if (profile.autoPictureInPicture.enabled) add(page, AutoPicture, L"Automat&ic Picture in Picture on this site", web, app.tools->pictureAllowed(*tab()));
        if (!tor) {
            separator(page);
            add(page, DarkPages, L"&Dark pages", true, profile.darkPages.enabled);
            if (!unrecorded()) add(page, DarkPage, L"Dar&k page on this site", web && app.tools->darkPages(*tab()), web && app.tools->darkens(*tab()));
            add(page, ShowPageTweaks, L"Page t&weaks", web && !PageTweakHost(tab()->record.url).empty());
        }
        separator(page);
        auto capture = CreatePopupMenu();
        AppendMenuW(page, MF_POPUP, reinterpret_cast<UINT_PTR>(capture), L"&Capture");
        add(capture, CaptureVisible, L"Capture &visible page", web);
        add(capture, CapturePage, L"Capture &full page", web);
        add(capture, CaptureArea, L"Capture a&rea", web);
        add(page, JumpToSelection, L"&Jump to selection", tab()->page);
        add(page, FindSelection, L"&Use selection for find", tab()->page);
        add(page, CopyHighlightLink, L"Copy link with high&light", web);
        add(page, ReadAloud, readsAloud() ? L"Stop readin&g" : L"Read alou&d", tab()->page);
        add(page, SharePage, L"S&hare…", web);
        if (!privateMode && webApp.empty()) add(page, InstallApp, L"&Install as app…", available("install-app"));
        add(page, EmailPage, L"&E-mail page address", web);
        add(root, Find, L"&Find on page\tCtrl+F", tab()->page);
        add(root, Fullscreen, L"Full screen\tF11", true, fullscreen);
        if (!compact) {
            add(root, CompactModeOn, (L"C&ompact mode\t" + shortcutFor("compact-mode")).c_str(), true, compactMode);
            add(root, FocusModeOn, (L"Foc&us mode\t" + shortcutFor("focus-mode")).c_str(), true, focusMode);
        }
        // What is used now and then: the menu must fit on a small screen.
        auto tools = submenu(L"More too&ls");
        add(tools, NewSmallWindow, (L"New s&mall window\t" + shortcutFor("new-small-window")).c_str());
        add(tools, MediaMenu, L"Media &controls");
        add(tools, FindReplace, L"Fin&d and replace", tab()->page && !tab()->popped);
        // Since Last Visit: the next visit shows what changed since now.
        if (!privateMode && app.sinceLastVisit) app.sinceLastVisit->pageItem(tools, *tab());
        separator(tools);
        add(tools, ShowPrivacyReport, L"&Privacy report");
        add(tools, ShowTasks, L"Tas&k manager\tShift+Esc");
        separator(tools);
        add(tools, ViewSource, (L"&View page source\t" + shortcutFor("view-source")).c_str(), tab()->page && !tab()->failed);
        add(tools, Inspect, L"Web &Inspector\tF12", tab()->page);
        if (!tor) add(tools, ResponsiveMode, (L"Respo&nsive design mode\t" + shortcutFor("responsive-design")).c_str(), canBeResponsive(), tab()->responsive.active);
        if (tab()->captureChoiceSaved()) add(root, ForgetCapture, L"Forget camera and microphone choice for this site");
        separator(root);
        if (!privateMode) {
            add(root, ManageExtensions, (L"E&xtensions\t" + shortcutFor("extensions")).c_str(), !!app.extensions);
            add(root, SavedSignIns, L"Saved sign-&ins", !!app.sync);
            add(root, CloudSync, L"Summit S&ync", !!app.sync);
        }
        add(root, Preferences, L"&Settings\tCtrl+,");
        add(root, About, L"&About Summit");
        if (!webApp.empty()) add(root, RemoveApp, (L"Remove “" + wide(webAppName) + L"”…").c_str());
        add(root, Exit, L"Close window\tAlt+F4");
    }
    const auto choice = trackAtButton(*this, root, kind);
    DestroyMenu(root);
    if (choice && !(spaceItems && spaceItems->run(choice))) command(choice);
    menuURLs.clear();
}
}

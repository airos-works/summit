#include "MediaPanel.h"
#include "Menu.h"
#include "Palette.h"
#include "PictureInPicture.h"
#include "Script.h"
#include "TabCards.h"
#include "core/MediaControls.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <nlohmann/json.hpp>

namespace summit::win {
namespace {
constexpr wchar_t kClass[] = L"SummitMediaPanel";
constexpr int kWidth = 372, kCard = 116, kEdge = 14;
constexpr size_t kMost = 6;
constexpr UINT_PTR kPoll = 1, kLeft = 2;
// Closed by a click on its own button, which must not open it again.
ULONGLONG closedAt = 0;
}

std::wstring clockText(double seconds)
{
    const auto all = int64_t(std::max(0., seconds));
    wchar_t text[32];
    if (all >= 3600) swprintf(text, 32, L"%lld:%02lld:%02lld", all / 3600, all / 60 % 60, all % 60);
    else swprintf(text, 32, L"%lld:%02lld", all / 60, all % 60);
    return text;
}

void Window::toggleMedia()
{
    if (media) {
        media.reset();
        return;
    }
    if (GetTickCount64() - closedAt < 250) return;
    needBars();
    RECT client;
    GetClientRect(hwnd, &client);
    const int width = client.right;
    RECT anchor { width - px(41), tabRow.bottom - px(8), width - px(9), tabRow.bottom - px(8) };
    for (const auto& button : buttons)
        if (button.id == MediaMenu) anchor = button.rect;
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
    media = std::make_unique<MediaPanel>(*this, anchor);
}

bool Window::hasMedia() const
{
    return std::any_of(tabs.begin(), tabs.end(), [](const auto& tab) { return tab->page && !tab->lockedAway() && (tab->audible || tab->media.known); });
}

// The toolbar's music button comes and goes, and the open panel follows.
void Window::mediaChanged()
{
    const bool shown = std::any_of(buttons.begin(), buttons.end(), [](const auto& button) { return button.id == MediaMenu; });
    if (shown != hasMedia()) {
        // Moving the field would close the list under it: later.
        if (palette && palette->visible()) SetTimer(hwnd, noticeTimer, 500, nullptr);
        else layout();
    }
    invalidate();
    sideMediaChanged();
    if (media) media->refresh();
    if (card) card->refresh();
    systemMediaChanged();
}

bool Window::playPause(int command)
{
    Tab* last = nullptr;
    for (const auto& tab : tabs)
        if (tab->page && tab->media.heard && (!last || tab->media.heard > last->media.heard)) last = tab.get();
    if (!last) return false;
    const auto script = std::string("JSON.stringify(") + kMediaControls + "('" + (command == APPCOMMAND_MEDIA_PLAY ? "play" : command == APPCOMMAND_MEDIA_PAUSE ? "pause"
        : last->audible ? "pause" : "play") + "',0))";
    askWorld(*last, L"summit-media", script, {});
    return true;
}

MediaPanel::MediaPanel(Window& window, RECT anchor) : fWindow(window), fAnchor(anchor), fDpi(window.dpi)
{
    auto instance = GetModuleHandleW(nullptr);
    static const bool registered = [&] {
        WNDCLASSW type {};
        type.style = CS_DROPSHADOW;
        type.lpfnWndProc = procedure;
        type.hInstance = instance;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = kClass;
        return RegisterClassW(&type) != 0;
    }();
    if (!registered) return;
    fHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, kClass, L"Media controls", WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 0, 0, fWindow.hwnd, nullptr, instance, this);
    if (!fHwnd) return;
    const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
    DwmSetWindowAttribute(fHwnd, 33, &corner, sizeof(corner));
    fTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, fHwnd, nullptr, instance, nullptr);
    tipTheme(fTip, fWindow.dark);
    build();
    ShowWindow(fHwnd, SW_SHOW);
    SetFocus(fCards.empty() ? fHwnd : fCards.front().parts[Play]);
    ask();
    SetTimer(fHwnd, kPoll, 1000, nullptr);
}

MediaPanel::~MediaPanel()
{
    closedAt = GetTickCount64();
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
}

int MediaPanel::px(int value) const { return MulDiv(value, fDpi, 96); }

bool MediaPanel::key(MSG& msg)
{
    auto root = GetAncestor(msg.hwnd, GA_ROOT);
    wchar_t name[32];
    if (!root || !GetClassNameW(root, name, 32) || std::wstring_view(name) != kClass) return false;
    // Enter presses the button that has the focus, as Space does.
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && (SendMessageW(msg.hwnd, WM_GETDLGCODE, 0, 0) & DLGC_BUTTON)) {
        SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
        return true;
    }
    return IsDialogMessageW(root, &msg);
}

// Every loaded tab once, as a paused player may be in one that was quiet
// since before the panel was first opened.
void MediaPanel::ask()
{
    for (auto& tab : fWindow.tabs) if (tab->page && !tab->failed) ask(*tab);
}

void MediaPanel::ask(Tab& tab, const char* command, int value)
{
    if (!tab.page) return;
    // Only fixed command names and whole numbers enter the script.
    const auto script = std::string("JSON.stringify(") + kMediaControls + "('" + command + "'," + std::to_string(value) + "))";
    askWorld(tab, L"summit-media", script, [visit = tab.visit](Tab& tab, std::optional<std::string> answer) {
        if (tab.visit != visit || !answer) return;
        const auto data = nlohmann::json::parse(*answer, nullptr, false);
        if (!data.is_object()) return;
        auto text = [&](const char* name) {
            const auto found = data.find(name);
            return found != data.end() && found->is_string() ? wide(DisplayText(found->get<std::string>(), 200)) : std::wstring();
        };
        auto number = [&](const char* name) {
            const auto found = data.find(name);
            return found != data.end() && found->is_number() ? found->get<double>() : -1;
        };
        auto flag = [&](const char* name) {
            const auto found = data.find(name);
            return found != data.end() && found->is_boolean() && found->get<bool>();
        };
        auto& media = tab.media;
        media.known = data.contains("volume");
        media.title = text("title");
        media.artist = text("artist");
        media.paused = media.known ? flag("paused") : !tab.audible;
        media.seekable = flag("seekable");
        media.video = flag("video");
        media.volume = int(std::clamp(number("volume"), -1., 100.));
        media.time = number("time");
        media.duration = number("duration");
        tab.window.mediaChanged();
    });
}

void MediaPanel::refresh()
{
    if (!fHwnd) return;
    std::vector<int64_t> now;
    for (const auto& tab : fWindow.tabs)
        if (tab->page && (tab->audible || tab->media.known) && now.size() < kMost) now.push_back(tab->id);
    std::vector<int64_t> before;
    for (const auto& card : fCards) before.push_back(card.tab);
    if (now != before) {
        build();
        return;
    }
    for (auto& card : fCards)
        if (auto* tab = fWindow.findTab(card.tab)) update(card, *tab);
    InvalidateRect(fHwnd, nullptr, FALSE);
}

void MediaPanel::build()
{
    int part = -1;
    int64_t focused = 0;
    for (const auto& card : fCards)
        for (int i = 0; i < Parts; ++i) {
            if (card.parts[i] && card.parts[i] == GetFocus()) {
                part = i;
                focused = card.tab;
            }
        }
    for (const auto& card : fCards)
        for (auto control : card.parts) if (control) DestroyWindow(control);
    fCards.clear();
    auto instance = GetModuleHandleW(nullptr);
    for (const auto& tab : fWindow.tabs) {
        if (!tab->page || tab->lockedAway() || !(tab->audible || tab->media.known) || fCards.size() >= kMost) continue;
        Card card;
        card.tab = tab->id;
        const int base = int(fCards.size() + 1) * 100;
        for (int i = 0; i < Parts; ++i) {
            const bool slider = i >= Time;
            card.parts[i] = CreateWindowExW(0, slider ? TRACKBAR_CLASSW : L"BUTTON", L"", WS_CHILD | WS_TABSTOP
                | (slider ? TBS_HORZ | TBS_NOTICKS | TBS_BOTH : BS_OWNERDRAW), 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(base + i)), instance, nullptr);
            if (!slider) {
                TOOLINFOW tool { sizeof(TOOLINFOW), TTF_IDISHWND | TTF_SUBCLASS, fHwnd, UINT_PTR(card.parts[i]) };
                tool.lpszText = LPSTR_TEXTCALLBACKW;
                SendMessageW(fTip, TTM_ADDTOOLW, 0, LPARAM(&tool));
            }
        }
        SendMessageW(card.parts[Time], TBM_SETRANGE, FALSE, MAKELPARAM(0, 1000));
        SendMessageW(card.parts[Time], TBM_SETPAGESIZE, 0, 50);
        SendMessageW(card.parts[Volume], TBM_SETRANGE, FALSE, MAKELPARAM(0, 100));
        SendMessageW(card.parts[Volume], TBM_SETPAGESIZE, 0, 10);
        update(card, *tab);
        fCards.push_back(card);
    }
    layout();
    // The keyboard stays where it was, else at the first player.
    if (GetActiveWindow() == fHwnd) {
        HWND focus = fCards.empty() ? fHwnd : fCards.front().parts[Play];
        for (const auto& card : fCards)
            if (card.tab == focused && part >= 0) focus = card.parts[part];
        SetFocus(focus);
    }
}

void MediaPanel::layout()
{
    const int width = px(kWidth), rows = std::max<int>(1, int(fCards.size()));
    const int height = fCards.empty() ? px(64) : rows * px(kCard) + px(8);
    int top = px(4);
    for (auto& card : fCards) {
        card.area = { 0, top, width, top + px(kCard) };
        const int line = top + px(52), size = px(32);
        int left = px(kEdge) - px(4);
        for (int i = Rewind; i <= Skip; ++i, left += size + px(2)) MoveWindow(card.parts[i], left, line, size, size, TRUE);
        MoveWindow(card.parts[Mute], left + px(8), line, size, size, TRUE);
        MoveWindow(card.parts[Volume], left + px(8) + size, line + px(4), px(96), px(24), TRUE);
        MoveWindow(card.parts[Show], width - px(kEdge) + px(4) - size, line, size, size, TRUE);
        MoveWindow(card.parts[Pop], width - px(kEdge) + px(2) - 2 * size, line, size, size, TRUE);
        MoveWindow(card.parts[Time], px(kEdge) + px(44), top + px(86), width - 2 * px(kEdge) - px(88), px(24), TRUE);
        top += px(kCard);
    }
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&fAnchor, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const int left = std::clamp<int>(fWindow.addressInside() ? fAnchor.left : fAnchor.right - width, work.left, std::max<int>(work.left, work.right - width));
    const int y = std::clamp<int>(fAnchor.bottom + px(4), work.top, std::max<int>(work.top, work.bottom - height));
    SetWindowPos(fHwnd, nullptr, left, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void MediaPanel::update(Card& card, Tab& tab)
{
    const auto& media = tab.media;
    const auto name = media.title.empty() ? label(tab) : media.title;
    auto set = [&](Part part, const std::wstring& text, bool shown, bool enabled = true) {
        auto control = card.parts[part];
        if (windowText(control) != text) {
            SetWindowTextW(control, text.c_str());
            InvalidateRect(control, nullptr, FALSE);
        }
        if (bool(IsWindowEnabled(control)) != enabled) EnableWindow(control, enabled);
        const bool visible = GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE;
        if (visible != shown) ShowWindow(control, shown ? SW_SHOWNA : SW_HIDE);
    };
    set(Rewind, L"Back 10 seconds", true, media.seekable);
    set(Play, (media.paused ? L"Play " : L"Pause ") + name, true, media.known);
    set(Skip, L"Forward 10 seconds", true, media.seekable);
    set(Mute, tab.muted ? L"Unmute tab" : L"Mute tab", true);
    set(Pop, tab.popped ? L"Leave Picture in Picture" : L"Picture in Picture", media.video);
    set(Show, L"Show tab", true);
    set(Time, L"Position in " + name, media.seekable);
    set(Volume, L"Volume of " + name, media.volume >= 0);
    // Not under a hand that moves it.
    if (GetCapture() != card.parts[Time] && media.duration > 0)
        SendMessageW(card.parts[Time], TBM_SETPOS, TRUE, LPARAM(1000 * std::clamp(media.time / media.duration, 0., 1.)));
    if (GetCapture() != card.parts[Volume] && media.volume >= 0) SendMessageW(card.parts[Volume], TBM_SETPOS, TRUE, media.volume);
}

void MediaPanel::act(size_t index, Part part)
{
    if (index >= fCards.size()) return;
    auto& window = fWindow;
    auto* tab = window.findTab(fCards[index].tab);
    if (!tab) return;
    switch (part) {
    case Rewind: ask(*tab, "backward"); break;
    case Play: ask(*tab, tab->media.paused ? "play" : "pause"); break;
    case Skip: ask(*tab, "forward"); break;
    case Mute: window.mute(*tab, !tab->muted); refresh(); break;
    case Pop:
        // The page must be on screen to go; the panel is in its way.
        if (!tab->popped) window.selectTab(tab->id);
        window.app.pip->toggle(*tab);
        break;
    case Show: {
        const auto id = tab->id;
        window.media.reset(); // this
        window.selectTab(id);
        break;
    }
    default: break;
    }
}

void MediaPanel::paint()
{
    PAINTSTRUCT ps {};
    auto screen = BeginPaint(fHwnd, &ps);
    RECT client;
    GetClientRect(fHwnd, &client);
    auto dc = CreateCompatibleDC(screen);
    auto bitmap = CreateCompatibleBitmap(screen, client.right, client.bottom);
    auto old = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    const auto color = fWindow.colors();
    const Painter painter { dc };
    painter.fill(client, color.bar);
    if (fCards.empty()) painter.text(client, fWindow.font, color.soft, L"Nothing plays in this window.");
    for (size_t i = 0; i < fCards.size(); ++i) {
        const auto& area = fCards[i].area;
        const auto* tab = fWindow.findTab(fCards[i].tab);
        if (!tab) continue;
        if (i) painter.fill({ px(kEdge), area.top, area.right - px(kEdge), area.top + 1 }, mix(color.bar, color.ink, 14));
        const auto& media = tab->media;
        const int size = px(16);
        if (auto picture = icon(const_cast<Tab&>(*tab), size)) painter.icon(picture, size, px(kEdge), area.top + px(13));
        const auto host = wide(DisplayAddress(tab->record.url));
        const auto title = media.title.empty() ? label(*tab) : media.title;
        const auto below = media.artist.empty() ? host : media.artist + L"  ·  " + host;
        painter.text({ px(kEdge) + px(26), area.top + px(8), area.right - px(kEdge), area.top + px(30) }, fWindow.font, color.ink, title.c_str(), DT_LEFT);
        painter.text({ px(kEdge) + px(26), area.top + px(29), area.right - px(kEdge), area.top + px(48) }, fWindow.smallFont, color.soft, below.c_str(), DT_LEFT);
        if (!media.seekable) {
            if (media.known) painter.text({ px(kEdge), area.top + px(86), area.right - px(kEdge), area.top + px(110) }, fWindow.smallFont, color.soft,
                media.duration < 0 ? L"Live" : L"", DT_LEFT);
            else painter.text({ px(kEdge), area.top + px(86), area.right - px(kEdge), area.top + px(110) }, fWindow.smallFont, color.soft,
                L"This page’s player has no controls to use here.", DT_LEFT);
            continue;
        }
        painter.text({ px(kEdge), area.top + px(86), px(kEdge) + px(44), area.top + px(110) }, fWindow.smallFont, color.soft, clockText(media.time).c_str(), DT_LEFT);
        painter.text({ area.right - px(kEdge) - px(44), area.top + px(86), area.right - px(kEdge), area.top + px(110) }, fWindow.smallFont, color.soft, clockText(media.duration).c_str(), DT_RIGHT);
    }
    painter.frame(client, mix(color.bar, color.ink, 22), 1);
    BitBlt(screen, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(fHwnd, &ps);
}

void MediaPanel::paintButton(const DRAWITEMSTRUCT& item)
{
    const size_t index = item.CtlID / 100 - 1;
    const auto part = Part(item.CtlID % 100);
    const auto* tab = index < fCards.size() ? fWindow.findTab(fCards[index].tab) : nullptr;
    const auto color = fWindow.colors();
    const Painter painter { item.hDC };
    POINT point;
    GetCursorPos(&point);
    const bool over = WindowFromPoint(point) == item.hwndItem;
    painter.fill(item.rcItem, color.bar);
    if (over || (item.itemState & ODS_SELECTED)) painter.fill(item.rcItem, item.itemState & ODS_SELECTED ? mix(color.bar, color.ink, 20) : color.over, px(5));
    if (!tab) return;
    const wchar_t* glyph = part == Rewind ? L"\uEB9E" : part == Play ? tab->media.paused ? L"\uE768" : L"\uE769" : part == Skip ? L"\uEB9D"
        : part == Mute ? tab->muted ? L"\uE74F" : L"\uE767" : part == Pop ? L"\uE8A7" : L"\uE8AD";
    SetBkMode(item.hDC, TRANSPARENT);
    painter.text(item.rcItem, fWindow.icons, item.itemState & ODS_DISABLED ? color.faint : part == Play ? color.accent : color.ink, glyph);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) painter.frame(item.rcItem, color.accent, px(2));
}

LRESULT CALLBACK MediaPanel::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<MediaPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || self->fHwnd != hwnd) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT MediaPanel::handle(UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_DRAWITEM: paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
        SetDCBrushColor(HDC(w), fWindow.colors().bar);
        return LRESULT(GetStockObject(DC_BRUSH));
    case WM_SETCURSOR:
        for (const auto& card : fCards)
            for (int i = 0; i < Time; ++i) InvalidateRect(card.parts[i], nullptr, FALSE);
        break;
    case WM_TIMER:
        if (w == kLeft) {
            KillTimer(fHwnd, kLeft);
            if (GetActiveWindow() != fHwnd) PostMessageW(fHwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        for (auto& tab : fWindow.tabs) if (tab->audible || tab->media.known) ask(*tab);
        return 0;
    case WM_NOTIFY:
        if (auto* note = reinterpret_cast<NMHDR*>(l); note->code == TTN_GETDISPINFOW) {
            auto* info = reinterpret_cast<NMTTDISPINFOW*>(l);
            GetWindowTextW(HWND(note->idFrom), info->szText, ARRAYSIZE(info->szText));
            info->lpszText = info->szText;
        }
        return 0;
    case WM_HSCROLL:
        for (const auto& card : fCards)
            for (auto part : { Time, Volume }) {
                if (card.parts[part] != HWND(l)) continue;
                auto* tab = fWindow.findTab(card.tab);
                const int value = int(SendMessageW(HWND(l), TBM_GETPOS, 0, 0));
                // While it moves the player follows the volume; a seek waits
                // for the end of the drag.
                if (tab && part == Volume && LOWORD(w) != TB_ENDTRACK) ask(*tab, "volume", value);
                if (tab && part == Time && LOWORD(w) != TB_THUMBTRACK && LOWORD(w) != TB_ENDTRACK) ask(*tab, "seek", value * 10);
                return 0;
            }
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) {
            fWindow.media.reset(); // this
            return 0;
        }
        if (HIWORD(w) == BN_CLICKED && LOWORD(w) >= 100) act(LOWORD(w) / 100 - 1, Part(LOWORD(w) % 100));
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w)) SendMessageW(fWindow.hwnd, WM_NCACTIVATE, TRUE, 0);
        // A screen reader that moves the focus takes it away for a moment.
        else SetTimer(fHwnd, kLeft, 120, nullptr);
        return 0;
    case WM_DPICHANGED: case WM_CLOSE:
        fWindow.media.reset(); // this
        return 0;
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}
}

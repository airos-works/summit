#include "ReplaceBar.h"
#include "DialogLook.h"
#include "MainThread.h"
#include "Menu.h"
#include "Paint.h"
#include "Script.h"
#include "TabCards.h"
#include <commctrl.h>
#include <uxtheme.h>

namespace summit::win {
using findreplace::Action;
using State = findreplace::Result::State;
using Then = findreplace::Result::Then;

namespace {
constexpr wchar_t kBar[] = L"SummitReplaceBar";
constexpr wchar_t kWorld[] = L"summit-find-replace";
constexpr UINT_PTR kAgain = 1;
constexpr int kRow = 36, kEdge = 10, kField = 30;

std::wstring replacedText(int count, bool working)
{
    return L"Replaced " + std::to_wstring(count) + (working ? L"…" : L"");
}
}

ReplaceBar::ReplaceBar(Window& window) : fWindow(window)
{
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW type { sizeof(type) };
    type.lpfnWndProc = procedure;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = kBar;
    RegisterClassExW(&type);
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, kBar, L"Find and replace", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, window.hwnd, nullptr, instance, this)) return;
    auto make = [&](const wchar_t* control, const wchar_t* text, Part part, DWORD style) {
        return CreateWindowExW(0, control, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(part)), instance, nullptr);
    };
    // In the order of the Tab key.
    auto find = make(L"EDIT", L"", Find, ES_AUTOHSCROLL), with = make(L"EDIT", L"", With, ES_AUTOHSCROLL);
    make(L"BUTTON", L"Previous match", Previous, BS_OWNERDRAW);
    make(L"BUTTON", L"Next match", Next, BS_OWNERDRAW);
    make(L"BUTTON", L"&Match case", Case, BS_AUTOCHECKBOX);
    make(L"BUTTON", L"&Whole words", Words, BS_AUTOCHECKBOX);
    make(L"BUTTON", L"&Replace", One, BS_OWNERDRAW);
    make(L"BUTTON", L"Replace &all", All, BS_OWNERDRAW);
    make(L"BUTTON", L"&Undo", Undo, BS_OWNERDRAW);
    make(L"BUTTON", L"Close", Close, BS_OWNERDRAW);
    for (auto [field, name] : { std::pair { find, L"Find in the field" }, { with, L"Replace with" } }) {
        SendMessageW(field, EM_SETCUEBANNER, TRUE, LPARAM(name));
        SendMessageW(field, EM_SETLIMITTEXT, findreplace::kMaximumText, 0);
        accessibleName(field, name);
    }
    fTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, fHwnd, nullptr, instance, nullptr);
    for (auto [part, text] : { std::pair { Previous, L"Previous match (Shift+Enter)" }, { Next, L"Next match (Enter)" }, { Close, L"Close (Esc)" } }) {
        TOOLINFOW tool { sizeof(tool), TTF_IDISHWND | TTF_SUBCLASS, fHwnd, UINT_PTR(item(part)) };
        tool.lpszText = const_cast<wchar_t*>(text);
        SendMessageW(fTip, TTM_ADDTOOLW, 0, LPARAM(&tool));
    }
    restyle();
}

ReplaceBar::~ReplaceBar()
{
    ++*fSerial;
    // The page's field has the focus again, with the last match selected.
    if (auto* tab = fWindow.findTab(fTab); tab && tab->page) askWorld(*tab, kWorld, findreplace::Script(Action::End), {});
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
}

int ReplaceBar::height(int width) const { return narrow(width) ? 3 * kRow + 8 : 2 * kRow + 8; }

void ReplaceBar::place(const RECT& area)
{
    MoveWindow(fHwnd, area.left, area.top, area.right - area.left, area.bottom - area.top, TRUE);
    layout();
    ShowWindow(fHwnd, SW_SHOWNA);
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void ReplaceBar::restyle()
{
    for (auto child = GetWindow(fHwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        SendMessageW(child, WM_SETFONT, WPARAM(GetDlgCtrlID(child) == Find || GetDlgCtrlID(child) == With ? fWindow.font : fWindow.smallFont), TRUE);
        SetWindowTheme(child, fWindow.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    }
    SetWindowTheme(fTip, fWindow.dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    layout();
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void ReplaceBar::layout()
{
    RECT client;
    GetClientRect(fHwnd, &client);
    const bool three = narrow(client.right);
    const int edge = px(kEdge), gap = px(6), small = px(30), row = px(kRow), first = px(6);
    auto dc = GetDC(fHwnd);
    const Painter painter { dc };
    SelectObject(dc, fWindow.font);
    TEXTMETRICW metrics;
    GetTextMetricsW(dc, &metrics);
    auto wide = [&](Part part, int more) {
        auto text = windowText(item(part));
        std::erase(text, L'&');
        return painter.width(fWindow.smallFont, text) + px(more);
    };
    const int one = wide(One, 24), all = wide(All, 24), undo = wide(Undo, 24), matchCase = wide(Case, 28), words = wide(Words, 28);
    ReleaseDC(fHwnd, dc);
    auto put = [&](Part part, int x, int y, int width) { MoveWindow(item(part), x, first + y * row + (px(kField) - small) / 2, width, small, TRUE); };
    put(Close, client.right - edge - small, 0, small);
    // Both fields are as wide as the row with more beside it leaves.
    const int beside = three ? std::max(2 * small + gap + small + gap, one + all + 2 * gap) : std::max(2 * small + matchCase + words + small + 5 * gap, one + all + undo + px(170) + 4 * gap);
    const int field = std::clamp(int(client.right) - 2 * edge - beside, px(60), px(420));
    auto edit = [&](Part part, int index) {
        const int top = first + index * row;
        fFields[index] = { edge, top, edge + field, top + px(kField) };
        MoveWindow(item(part), edge + px(8), top + (px(kField) - metrics.tmHeight) / 2, field - px(16), metrics.tmHeight, TRUE);
    };
    edit(Find, 0);
    edit(With, 1);
    int x = edge + field + gap;
    put(Previous, x, 0, small);
    put(Next, x + small, 0, small);
    x += 2 * small + 2 * gap;
    if (three) x = edge;
    put(Case, x, three ? 2 : 0, matchCase);
    put(Words, x + matchCase + gap, three ? 2 : 0, words);
    const int options = x + matchCase + words + 3 * gap;
    x = edge + field + gap;
    put(One, x, 1, one);
    put(All, x + one + gap, 1, all);
    x = three ? options : x + one + all + 2 * gap;
    put(Undo, x, three ? 2 : 1, undo);
    ShowWindow(item(Undo), fCanUndo ? SW_SHOWNA : SW_HIDE);
    if (fCanUndo) x += undo + gap;
    fStatusArea = { x + px(4), first + (three ? 2 : 1) * row, client.right - edge, first + (three ? 2 : 1) * row + px(kField) };
}

void ReplaceBar::start()
{
    auto* tab = fWindow.tab();
    if (!tab || !tab->page) return;
    if (auto* before = fWindow.findTab(fTab); before && before != tab && before->page) askWorld(*before, kWorld, findreplace::Script(Action::End), {});
    fTab = tab->id;
    fCanUndo = fWorking = false;
    run(Action::Start);
}

// The fields or the options changed.
void ReplaceBar::options()
{
    auto now = fOptions;
    now.find = utf8(windowText(item(Find)));
    now.replace = utf8(windowText(item(With)));
    now.matchCase = SendMessageW(item(Case), BM_GETCHECK, 0, 0) == BST_CHECKED;
    now.wholeWord = SendMessageW(item(Words), BM_GETCHECK, 0, 0) == BST_CHECKED;
    now.withoutUndo = false;
    const bool same = now.find == fOptions.find && now.matchCase == fOptions.matchCase && now.wholeWord == fOptions.wholeWord;
    fOptions = std::move(now);
    if (same || !fTab) return;
    fCanUndo = fWorking = false;
    run(Action::Count);
}

void ReplaceBar::press(int part)
{
    if (part == Close) {
        fWindow.showReplace(false); // this
        return;
    }
    const bool usable = fLast.state == State::Ok || fLast.state == State::Refused || fLast.state == State::TooLong;
    if (!fTab || !usable || fWorking) return;
    switch (part) {
    case Next: run(Action::Next); break;
    case Previous: run(Action::Previous); break;
    case One: case All:
        if (!fLast.count) return;
        fReplaced = 0;
        fCanUndo = false;
        fWorking = part == All;
        fOptions.withoutUndo = false;
        run(part == All ? Action::ReplaceAll : Action::Replace);
        break;
    case Undo:
        if (!fCanUndo) return;
        fWorking = true;
        run(Action::UndoAll);
        break;
    }
}

void ReplaceBar::run(Action action)
{
    KillTimer(fHwnd, kAgain);
    auto* tab = fWindow.findTab(fTab);
    if (!tab || !tab->page) return answered(action, {});
    askWorld(*tab, kWorld, findreplace::Script(action, fOptions),
        [this, action, serial = ++*fSerial, current = std::weak_ptr(fSerial)](Tab&, std::optional<std::string> value) {
            if (const auto now = current.lock(); now && *now == serial) answered(action, value ? findreplace::ParseResult(*value) : std::nullopt);
        });
}

void ReplaceBar::answered(Action action, const std::optional<findreplace::Result>& result)
{
    if (!result) {
        fWorking = false;
        fLast = {};
        return show(wide(findreplace::Message(fLast)));
    }
    fLast = *result;
    fReplaced += result->replaced;
    if (result->state == State::Ok && result->next == Then::Continue) {
        if (action == Action::ReplaceAll) show(replacedText(fReplaced, true));
        fRepeat = action;
        SetTimer(fHwnd, kAgain, 20, nullptr);
        return;
    }
    if (result->state == State::Ok && result->next == Then::AskWithoutUndo) return askWithoutUndo(result->secondsLeft);
    fWorking = false;
    if (action == Action::Start) {
        if (!result->selection.empty()) {
            SetWindowTextW(item(Find), wide(result->selection).c_str()); // options(), which counts
            SendMessageW(item(Find), EM_SETSEL, 0, -1);
        }
        if (result->state == State::Ok && !fOptions.find.empty()) return run(Action::Count);
    }
    if (action == Action::ReplaceAll) fCanUndo = fReplaced > 0 && !fOptions.withoutUndo;
    if (action == Action::UndoAll) fCanUndo = false;
    if (auto why = findreplace::Message(*result); !why.empty()) show(wide(why));
    else if (action == Action::ReplaceAll) show(replacedText(fReplaced, false));
    else show(fOptions.find.empty() ? L"" : wide(findreplace::CountText(*result)));
}

// Later: this answers the page, and a dialog has a message loop of its own.
void ReplaceBar::askWithoutUndo(int seconds)
{
    onMain([this, seconds, serial = *fSerial, current = std::weak_ptr(fSerial)] {
        auto valid = [&] { const auto now = current.lock(); return now && *now == serial; };
        if (!valid()) return;
        const auto text = L"The field is so large that replacing everything in a way that can be undone takes about " + std::to_wstring(seconds) + L" seconds.\n\nReplace without Undo?";
        const int answer = showMessage(fWindow.hwnd, text.c_str(), L"Find and replace", MB_ICONQUESTION | MB_YESNOCANCEL | MB_DEFBUTTON3, L"&Without undo", L"With &undo");
        if (!valid()) return;
        if (answer == IDCANCEL) {
            fWorking = false;
            fCanUndo = fReplaced > 0;
            return show(fReplaced ? replacedText(fReplaced, false) : wide(findreplace::CountText(fLast)));
        }
        fOptions.withoutUndo = answer == IDYES;
        run(Action::ReplaceAll);
    });
}

void ReplaceBar::show(std::wstring text)
{
    const bool said = text != fStatus && !fWorking;
    fStatus = std::move(text);
    const bool usable = (fLast.state == State::Ok || fLast.state == State::Refused || fLast.state == State::TooLong) && !fWorking;
    const auto focus = GetFocus();
    for (auto part : { Previous, Next }) EnableWindow(item(part), usable);
    for (auto part : { One, All }) EnableWindow(item(part), usable && fLast.count > 0);
    layout();
    // The button with the focus went: the bar keeps it.
    if (focus && GetParent(focus) == fHwnd && (!IsWindowEnabled(focus) || !IsWindowVisible(focus))) SetFocus(item(With));
    InvalidateRect(fHwnd, nullptr, FALSE);
    if (said && !fStatus.empty()) fWindow.announce(fStatus);
}

bool ReplaceBar::owns(HWND control)
{
    wchar_t name[32];
    const auto bar = GetParent(control);
    return bar && GetClassNameW(bar, name, 32) && std::wstring_view(name) == kBar;
}

bool ReplaceBar::key(MSG& msg)
{
    const auto bar = GetParent(msg.hwnd);
    auto* self = reinterpret_cast<ReplaceBar*>(GetWindowLongPtrW(bar, GWLP_USERDATA));
    if (!self) return false;
    const bool field = msg.hwnd == self->item(Find) || msg.hwnd == self->item(With);
    const auto down = [](int key) { return GetKeyState(key) < 0; };
    if (msg.message == WM_KEYDOWN) {
        const auto key = msg.wParam;
        if (key == VK_ESCAPE) {
            self->press(Close);
            return true;
        }
        if (key == VK_RETURN && field) {
            self->press(down(VK_SHIFT) ? Previous : msg.hwnd == self->item(With) ? One : Next);
            return true;
        }
        if (key == VK_RETURN) {
            SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
            return true;
        }
        if (field && down(VK_CONTROL) && !down(VK_MENU)) {
            if (key == 'A') {
                SendMessageW(msg.hwnd, EM_SETSEL, 0, -1);
                return true;
            }
            // The field's own, not the tabs'.
            if (key == 'Z' || key == 'C' || key == 'V' || key == 'X') return false;
        }
        // The browser's keys.
        if (down(VK_CONTROL) || (key >= VK_F1 && key <= VK_F12)) return self->fWindow.handle(msg);
    }
    // Alt and a letter of the buttons is the bar's.
    if (msg.message == WM_SYSKEYDOWN && !wcschr(L"MWRAU", wchar_t(msg.wParam))) return self->fWindow.handle(msg);
    return IsDialogMessageW(bar, &msg);
}

LRESULT CALLBACK ReplaceBar::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) {
        auto* made = static_cast<ReplaceBar*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        made->fHwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(made));
    }
    auto* self = reinterpret_cast<ReplaceBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self && self->fHwnd == hwnd ? self->handle(msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}

LRESULT ReplaceBar::handle(UINT msg, WPARAM w, LPARAM l)
{
    const auto color = fWindow.colors();
    auto brush = [&](COLORREF back) {
        SetTextColor(HDC(w), color.ink);
        SetBkColor(HDC(w), back);
        SetDCBrushColor(HDC(w), back);
        return LRESULT(GetStockObject(DC_BRUSH));
    };
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_CTLCOLOREDIT: return brush(color.input);
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: return brush(color.bar);
    case WM_DRAWITEM: paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_NOTIFY: {
        // The dark theme leaves the text of a check box black: drawn here.
        const auto& draw = *reinterpret_cast<NMCUSTOMDRAW*>(l);
        if (draw.hdr.code != NM_CUSTOMDRAW || (draw.hdr.idFrom != Case && draw.hdr.idFrom != Words)) break;
        if (draw.dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
        RECT r = draw.rc;
        r.left += px(20);
        SetTextColor(draw.hdc, color.ink);
        SetBkMode(draw.hdc, TRANSPARENT);
        const bool cues = !(SendMessageW(fHwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL);
        DrawTextW(draw.hdc, windowText(draw.hdr.hwndFrom).c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_LEFT | (cues ? 0 : DT_HIDEPREFIX));
        if (draw.uItemState & CDIS_FOCUS) DrawFocusRect(draw.hdc, &r);
        return CDRF_SKIPDEFAULT;
    }
    case WM_LBUTTONDOWN:
        for (int i = 0; i < 2; ++i) {
            const POINT point { short(LOWORD(l)), short(HIWORD(l)) };
            if (PtInRect(&fFields[i], point)) SetFocus(item(i ? With : Find));
        }
        return 0;
    case WM_COMMAND: {
        const int part = LOWORD(w);
        if (part == Find || part == With) {
            if (HIWORD(w) == EN_CHANGE) options();
            // Back from the page, where a field may have the focus now.
            if (HIWORD(w) == EN_SETFOCUS && fTab && fLast.state != State::Ok) start();
        } else if (HIWORD(w) == BN_CLICKED) {
            if (part == Case || part == Words) options();
            else onMain([this, part = part == IDCANCEL ? int(Close) : part, current = std::weak_ptr(fSerial)] { if (!current.expired()) press(part); });
        }
        return 0;
    }
    case WM_TIMER:
        if (w == kAgain) run(fRepeat);
        return 0;
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}

void ReplaceBar::paint()
{
    buffered(fHwnd, [this](HDC dc, const RECT& client) {
        const auto color = fWindow.colors();
        const Painter painter { dc };
        painter.fill(client, color.bar);
        for (const auto& field : fFields) painter.fill(field, color.input, px(6));
        painter.text(fStatusArea, fWindow.smallFont, color.soft, fStatus.c_str(), DT_LEFT);
        painter.fill({ 0, client.bottom - 1, client.right, client.bottom }, mix(color.bar, color.ink, 22));
    });
}

void ReplaceBar::paintButton(const DRAWITEMSTRUCT& item)
{
    const auto color = fWindow.colors();
    const Painter painter { item.hDC };
    const bool disabled = item.itemState & ODS_DISABLED;
    const auto* glyph = item.CtlID == Previous ? L"\uE70E" : item.CtlID == Next ? L"\uE70D" : item.CtlID == Close ? L"\uE711" : nullptr;
    painter.fill(item.rcItem, color.bar);
    if (!glyph || (item.itemState & ODS_SELECTED)) painter.fill(item.rcItem, item.itemState & ODS_SELECTED ? mix(color.input, color.ink, 20) : color.input, px(6));
    if (glyph) painter.text(item.rcItem, fWindow.icons, disabled ? color.faint : color.ink, glyph);
    else {
        RECT area = item.rcItem;
        SelectObject(item.hDC, fWindow.smallFont);
        SetTextColor(item.hDC, disabled ? color.faint : color.ink);
        SetBkMode(item.hDC, TRANSPARENT);
        DrawTextW(item.hDC, windowText(item.hwndItem).c_str(), -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE | (item.itemState & ODS_NOACCEL ? DT_HIDEPREFIX : 0));
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) painter.frame(item.rcItem, color.accent, px(2));
}

void Window::showReplace(bool on)
{
    if (on && (!tab() || !tab()->page || tab()->popped)) return;
    if (!on && !replacing) return;
    if (on) {
        needBars();
        hideSearchButton();
        if (finding) showFind(false);
        if (fullscreen) toggleFullscreen();
        if (!replacing) replacing = std::make_unique<ReplaceBar>(*this);
        layout();
        // Before the focus leaves the page, which knows its field.
        replacing->start();
        SetFocus(GetDlgItem(replacing->hwnd(), 1));
        SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
    } else {
        const bool had = IsChild(replacing->hwnd(), GetFocus());
        replacing = nullptr;
        layout();
        if (had && tab() && tab()->child) tab()->focus();
    }
    invalidate();
}
}

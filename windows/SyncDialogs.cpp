#include "Menu.h"
#include "Sync.h"
#include "core/SyncPanel.h"
#include "core/SyncVault.h"
#include <windowsx.h>
#include <ctime>

namespace summit::win {
namespace {
using Kind = sync::RowKind;
constexpr int firstRow = 6000;

struct Settings {
    sync::Service& service;
    WindowsHello& hello;
    sync::Panel panel { &service };
    std::string authorize;
    std::vector<HWND> controls;
    std::wstring said; // the problem that a screen reader was told
    HWND dialog = nullptr;
    HFONT normal = nullptr, bold = nullptr;
    int top = 0, height = 0, maxHeight = 0;
    bool confirming = false;

    ~Settings() { if (bold) DeleteObject(bold); }
    int px(int n) const { return MulDiv(n, GetDpiForWindow(dialog), 96); }
    int page() const
    {
        RECT r {};
        GetClientRect(dialog, &r);
        return r.bottom;
    }
    void scroll(int to)
    {
        int next = std::clamp(to, 0, std::max(0, height - page()));
        if (next == top) return;
        for (auto child : controls) {
            RECT r {};
            GetWindowRect(child, &r);
            MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT*>(&r), 2);
            SetWindowPos(child, nullptr, r.left, r.top + top - next, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
        }
        top = next;
        SetScrollPos(dialog, SB_VERT, top, TRUE);
        RedrawWindow(dialog, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    void reveal(HWND control)
    {
        RECT r {};
        GetWindowRect(control, &r);
        MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT*>(&r), 2);
        if (r.top < 0) scroll(top + r.top - px(10));
        else if (r.bottom > page()) scroll(top + r.bottom - page() + px(10));
    }
    std::string read(const std::string& id)
    {
        int index = firstRow;
        for (const auto& row : panel.Rows()) {
            HWND child = GetDlgItem(dialog, index++);
            if (!child || id != row.id) continue;
            if (row.kind == Kind::Choice) return Button_GetCheck(child) == BST_CHECKED ? "1" : "0";
            if (!row.options.empty()) return panel.MenuValue(id, ComboBox_GetCurSel(child));
            auto text = windowText(child);
            auto value = utf8(text);
            SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
            return value;
        }
        return {};
    }
    void update()
    {
        if (confirming || !panel.Refresh()) return;
        const auto& rows = panel.Rows();
        for (auto child : controls) {
            if (SendMessageW(child, EM_GETPASSWORDCHAR, 0, 0)) {
                SetWindowTextW(child, L"");
                SendMessageW(child, EM_EMPTYUNDOBUFFER, 0, 0);
            }
            DestroyWindow(child);
        }
        controls.clear();
        top = 0;
        SCROLLINFO reset { sizeof(reset), SIF_RANGE | SIF_POS | SIF_PAGE | SIF_DISABLENOSCROLL, 0, 0 };
        SetScrollInfo(dialog, SB_VERT, &reset, TRUE);
        RECT client {};
        GetClientRect(dialog, &client);
        int margin = px(18), width = client.right - 2 * margin;
        int y = px(12), index = firstRow;
        HWND problem = nullptr;
        auto control = [&](int id, LPCWSTR type, DWORD style, const std::wstring& text, int x, int w, int h,
                           bool heading = false, DWORD ex = 0) {
            HWND child = CreateWindowExW(ex, type, text.c_str(), WS_VISIBLE | WS_CHILD | style,
                margin + x, y, w, h, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(heading && bold ? bold : normal), FALSE);
            controls.push_back(child);
            return child;
        };
        auto dc = GetDC(dialog);
        auto previous = SelectObject(dc, normal);
        for (const auto& row : rows) {
            int id = index++;
            auto title = wide(row.label);
            switch (row.kind) {
            case Kind::Heading:
            case Kind::Note:
            case Kind::Problem: {
                bool heading = row.kind == Kind::Heading;
                if (heading) y += px(6);
                RECT r { 0, 0, width, 0 };
                SelectObject(dc, heading && bold ? bold : normal);
                DrawTextW(dc, title.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
                int h = std::max(px(18), int(r.bottom) + px(2));
                const auto line = control(id, L"STATIC", SS_LEFT | SS_NOPREFIX, title, 0, width, h, heading);
                if (row.kind == Kind::Problem) problem = line;
                y += h + px(6);
                break;
            }
            case Kind::Provider:
            case Kind::Interval:
            case Kind::Text:
            case Kind::Password: {
                control(0, L"STATIC", SS_NOPREFIX | SS_CENTERIMAGE, title, 0, width, px(20));
                y += px(21);
                if (!row.options.empty()) {
                    HWND box = control(id, L"COMBOBOX", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, L"", 0, width, px(185));
                    for (const auto& option : row.options) {
                        auto index = ComboBox_AddString(box, wide(option.label).c_str());
                        if (option.id == row.value) ComboBox_SetCurSel(box, index);
                    }
                } else {
                    DWORD style = ES_AUTOHSCROLL | WS_TABSTOP | (row.kind == Kind::Password ? ES_PASSWORD : 0);
                    HWND edit = control(id, L"EDIT", style, wide(row.value), 0, width, px(25), false, WS_EX_CLIENTEDGE);
                    Edit_LimitText(edit, 4096);
                }
                y += px(34);
                break;
            }
            case Kind::Choice: {
                HWND button = control(id, L"BUTTON", WS_TABSTOP | BS_NOTIFY | BS_AUTOCHECKBOX, title, 0, width, px(22));
                Button_SetCheck(button, row.value == "1" ? BST_CHECKED : BST_UNCHECKED);
                y += px(24);
                break;
            }
            case Kind::Button:
            case Kind::Primary:
                control(id, L"BUTTON", WS_TABSTOP | BS_NOTIFY | (row.kind == Kind::Primary ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                    title, 0, width, px(30));
                if (row.kind == Kind::Primary) SendMessageW(dialog, DM_SETDEFID, id, 0);
                y += px(36);
                break;
            }
        }
        SelectObject(dc, previous);
        ReleaseDC(dialog, dc);
        height = y + px(10);
        if (maxHeight && !service.GetStatus().busy) {
            RECT frame {};
            GetWindowRect(dialog, &frame);
            int h = std::min(maxHeight, height + int(frame.bottom - frame.top) - page());
            if (h != frame.bottom - frame.top)
                SetWindowPos(dialog, nullptr, frame.left, (frame.top + frame.bottom - h) / 2, frame.right - frame.left, h,
                    SWP_NOZORDER | SWP_NOACTIVATE);
        }
        SCROLLINFO range { sizeof(range), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL,
            0, height - 1, static_cast<UINT>(page()), 0 };
        SetScrollInfo(dialog, SB_VERT, &range, TRUE);
        auto first = GetNextDlgTabItem(dialog, nullptr, FALSE);
        if (first) SendMessageW(dialog, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(first), TRUE);
        InvalidateRect(dialog, nullptr, TRUE);
        if (problem && windowText(problem) != said) sayProblem(problem, said = windowText(problem));
    }
    void press(int index, int event)
    {
        if (confirming || index < 0 || index >= panel.Rows().size()) return;
        const auto& row = panel.Rows()[index];
        if (row.kind == Kind::Provider ? event != CBN_SELCHANGE :
            ((row.kind != Kind::Button && row.kind != Kind::Primary) || event != BN_CLICKED)) return;
        auto action = row.id;
        auto field = [&](const auto& key) { return read(key); };
        if (panel.NeedsVerification(action, field)) {
            confirming = true;
            bool replacing = action.starts_with("keep-");
            auto text = replacing ? L"Replace the other saved passwords for this account with the one you chose?"
                                  : L"Include the selected sign-ins? Anyone who can unlock this vault can use them.";
            bool ok = MessageBoxW(dialog, text,
                L"Summit Sync", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
            if (ok && hello.available())
                ok = hello.verify(dialog, replacing ? L"Replace saved password" : L"Allow Summit to sync saved sign-ins");
            confirming = false;
            if (!ok) return;
        }
        said.clear();
        panel.Press(action, field);
        update();
        // The same mistake again: nothing was drawn anew.
        for (size_t i = 0; said.empty() && i < panel.Rows().size(); ++i)
            if (panel.Rows()[i].kind == Kind::Problem)
                sayProblem(GetDlgItem(dialog, firstRow + int(i)), said = wide(panel.Rows()[i].label));
    }
    static INT_PTR CALLBACK proc(HWND dialog, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_INITDIALOG) {
            auto& self = *reinterpret_cast<Settings*>(l);
            SetWindowLongPtrW(dialog, DWLP_USER, l);
            self.dialog = dialog;
            self.normal = reinterpret_cast<HFONT>(SendMessageW(dialog, WM_GETFONT, 0, 0));
            LOGFONTW font {};
            if (GetObjectW(self.normal, sizeof(font), &font)) {
                font.lfWeight = FW_SEMIBOLD;
                font.lfHeight = MulDiv(font.lfHeight, 6, 5);
                self.bold = CreateFontIndirectW(&font);
            }
            MONITORINFO screen { sizeof(screen) };
            if (GetMonitorInfoW(MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST), &screen)) {
                RECT r {};
                GetWindowRect(dialog, &r);
                int h = screen.rcWork.bottom - screen.rcWork.top - self.px(24);
                self.maxHeight = std::min(h, self.px(820));
                if (r.bottom - r.top > h)
                    SetWindowPos(dialog, nullptr, r.left, screen.rcWork.top + self.px(12), r.right - r.left, h, SWP_NOZORDER);
            }
            self.update();
            SetTimer(dialog, 1, 250, nullptr);
            return FALSE;
        }
        auto* self = reinterpret_cast<Settings*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (!self) return FALSE;
        switch (msg) {
        case WM_COMMAND: {
            int id = LOWORD(w), event = HIWORD(w);
            if (id == IDCANCEL) {
                if (self->service.GetStatus().busy && !self->service.GetStatus().connected) self->service.Cancel();
                EndDialog(dialog, IDCANCEL);
            }
            else if (id >= firstRow) {
                if (event == EN_SETFOCUS || event == BN_SETFOCUS || event == CBN_SETFOCUS)
                    self->reveal(reinterpret_cast<HWND>(l));
                else self->press(id - firstRow, event);
            }
            return TRUE;
        }
        case WM_TIMER:
            if (self->confirming) return TRUE;
            self->authorize = self->service.TakeAuthorizationURL();
            if (!self->authorize.empty()) EndDialog(dialog, IDOK);
            else self->update();
            return TRUE;
        case WM_MOUSEWHEEL:
            self->scroll(self->top - GET_WHEEL_DELTA_WPARAM(w) * self->px(65) / WHEEL_DELTA);
            return TRUE;
        case WM_VSCROLL: {
            SCROLLINFO info {sizeof(info), SIF_TRACKPOS};
            GetScrollInfo(dialog, SB_VERT, &info);
            int where = self->top;
            switch (LOWORD(w)) {
            case SB_PAGEUP: where -= self->page(); break;
            case SB_PAGEDOWN: where += self->page(); break;
            case SB_LINEUP: where -= self->px(22); break;
            case SB_LINEDOWN: where += self->px(22); break;
            case SB_THUMBPOSITION: case SB_THUMBTRACK: where = info.nTrackPos; break;
            case SB_TOP: where = 0; break;
            case SB_BOTTOM: where = self->height; break;
            }
            self->scroll(where);
            return TRUE;
        }
        case WM_CTLCOLORSTATIC: {
            int row = GetDlgCtrlID(reinterpret_cast<HWND>(l)) - firstRow;
            if (row < 0 || row >= self->panel.Rows().size() || self->panel.Rows()[row].kind != Kind::Problem) break;
            SetTextColor(reinterpret_cast<HDC>(w), RGB(153, 25, 25));
            SetBkMode(reinterpret_cast<HDC>(w), TRANSPARENT);
            return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_3DFACE));
        }
        }
        return FALSE;
    }
};

INT_PTR CALLBACK choiceProc(HWND dialog, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_INITDIALOG) {
        auto& self = *reinterpret_cast<ChoiceDialog*>(l);
        self.window = dialog;
        SetWindowTextW(dialog, self.title.c_str());
        SetDlgItemTextW(dialog, 410, self.site.c_str());
        SetDlgItemTextW(dialog, IDOK, self.action.c_str());
        HWND list = GetDlgItem(dialog, 411);
        auto dc = GetDC(list);
        auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0)));
        LONG width = 0;
        for (const auto& label : self.rows) {
            ListBox_AddString(list, label.c_str());
            SIZE size {};
            GetTextExtentPoint32W(dc, label.c_str(), int(label.size()), &size);
            width = std::max(width, size.cx);
        }
        SelectObject(dc, old);
        ReleaseDC(list, dc);
        ListBox_SetHorizontalExtent(list, width + 12);
        EnableWindow(GetDlgItem(dialog, IDOK), self.rows.size() == 1);
        if (self.rows.size() == 1) ListBox_SetCurSel(list, 0);
        SetFocus(GetDlgItem(dialog, IDCANCEL));
        return FALSE;
    }
    if (msg != WM_COMMAND) return FALSE;
    auto index = ListBox_GetCurSel(GetDlgItem(dialog, 411));
    if (LOWORD(w) == 411 && HIWORD(w) == LBN_SELCHANGE)
        EnableWindow(GetDlgItem(dialog, IDOK), index != LB_ERR);
    else if (LOWORD(w) == IDOK && index >= 0) EndDialog(dialog, index + 1);
    else if (LOWORD(w) == IDCANCEL) EndDialog(dialog, 0);
    else return FALSE;
    return TRUE;
}
}

std::string syncDialog(HWND window, sync::Service& service, WindowsHello& hello)
{
    Settings settings { service, hello };
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(103), window, Settings::proc,
            reinterpret_cast<LPARAM>(&settings)) == IDOK) return settings.authorize;
    return {};
}

int ChoiceDialog::run(HWND owner)
{
    auto answer = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(105), owner, choiceProc,
        reinterpret_cast<LPARAM>(this));
    window = nullptr;
    if (canceled || answer <= 0 || answer > rows.size()) return -1;
    return static_cast<int>(answer) - 1;
}

void ChoiceDialog::cancel()
{
    canceled = true;
    if (window) PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
}

void signInsDialog(HWND window, sync::LocalSignIns& store, WindowsHello& hello)
{
    if (hello.available() && !hello.verify(window, L"Manage saved Summit sign-ins")) return;
    for (;;) {
        std::vector<sync::SignInSummary> items;
        if (!store.Summaries(items)) {
            MessageBoxW(window, L"Couldn’t open saved sign-ins.", L"Summit", MB_ICONWARNING);
            return;
        }
        if (items.empty()) {
            MessageBoxW(window, L"No saved passwords or passkeys.", L"Summit", MB_OK);
            return;
        }
        ChoiceDialog dialog { L"Saved sign-ins", L"Choose a saved password or passkey to remove.", L"Remove…" };
        for (auto& entry : items) {
            auto type = entry.id.empty() ? L"Password" : entry.backedUp ? L"Passkey (backed up)" :
                entry.eligible ? L"Passkey" : L"Passkey (device only)";
            std::wstring label = wide(entry.site) + L"   ·   " + wide(DisplayText(entry.user, 150)) + L"   ·   " + type;
            std::time_t created = entry.created / 1000000;
            std::tm time {};
            wchar_t date[72] {};
            if (created && !localtime_s(&time, &created) && std::wcsftime(date, std::size(date), L"   ·   %x %X", &time))
                label += date;
            dialog.rows.push_back(std::move(label));
        }
        int choice = dialog.run(window);
        if (choice < 0) return;
        auto question = dialog.rows[choice] + L"\n\nRemove this sign-in? Deletions sync to your other devices when this category is enabled.";
        if (MessageBoxW(window, question.c_str(), L"Summit", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) continue;
        if (!store.Forget(items[choice])) {
            MessageBoxW(window, L"Couldn’t remove this sign-in.", L"Summit", MB_ICONWARNING);
            return;
        }
    }
}
}

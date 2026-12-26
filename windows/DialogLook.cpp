#include "DialogLook.h"
#include "Browser.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "core/ReadableColor.h"
#include <commctrl.h>

namespace summit::win {
namespace {
constexpr wchar_t kProblem[] = L"SummitProblem";
constexpr UINT_PTR kLook = 21, kCopy = 22;

LRESULT CALLBACK lookProc(HWND dialog, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    const bool dark = data;
    switch (message) {
    case WM_NCDESTROY:
        RemoveWindowSubclass(dialog, lookProc, kLook);
        break;
    case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: case WM_CTLCOLORLISTBOX: {
        const bool wrong = message == WM_CTLCOLORSTATIC && GetPropW(reinterpret_cast<HWND>(l), kProblem);
        if (!dark && !wrong) break;
        const auto brush = dark ? dialogColor(message, w, l, true) : DefSubclassProc(dialog, message, w, l);
        // High contrast has its own colours.
        if (wrong && !appearance().highContrast) SetTextColor(reinterpret_cast<HDC>(w), dark ? RGB(255, 138, 118) : RGB(153, 25, 25));
        return brush;
    }
    case WM_NOTIFY: {
        // The dark theme leaves the text of a check box black: drawn here.
        const auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(l);
        wchar_t type[16] {};
        if (!dark || draw->hdr.code != NM_CUSTOMDRAW || !GetClassNameW(draw->hdr.hwndFrom, type, 16) || _wcsicmp(type, L"Button")
            || (GetWindowLongW(draw->hdr.hwndFrom, GWL_STYLE) & BS_TYPEMASK) != BS_AUTOCHECKBOX) break;
        if (draw->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
        RECT r = draw->rc;
        r.left += MulDiv(18, GetDpiForWindow(dialog), 96);
        SetTextColor(draw->hdc, IsWindowEnabled(draw->hdr.hwndFrom) ? RGB(233, 240, 242) : RGB(150, 162, 170));
        SetBkMode(draw->hdc, TRANSPARENT);
        const bool cues = !(SendMessageW(dialog, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL);
        DrawTextW(draw->hdc, windowText(draw->hdr.hwndFrom).c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_LEFT | (cues ? 0 : DT_HIDEPREFIX));
        if (draw->uItemState & CDIS_FOCUS) DrawFocusRect(draw->hdc, &r);
        return CDRF_SKIPDEFAULT;
    }
    case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_SYSCOLORCHANGE: {
        const auto result = DefSubclassProc(dialog, message, w, l);
        if (dark != darkMode() || message == WM_SYSCOLORCHANGE) followTheme(dialog);
        return result;
    }
    }
    return DefSubclassProc(dialog, message, w, l);
}

// Ctrl+C copies the text, as in Windows' message boxes.
LRESULT CALLBACK copyProc(HWND control, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    if (message == WM_NCDESTROY) RemoveWindowSubclass(control, copyProc, kCopy);
    if (message == WM_KEYDOWN && w == 'C' && GetKeyState(VK_CONTROL) < 0) {
        copyText(GetParent(control), *reinterpret_cast<const std::wstring*>(data));
        return 0;
    }
    return DefSubclassProc(control, message, w, l);
}

// The height of a text at 100 %, before its dialog is there: run() scales it.
int heightOf(HWND owner, const std::wstring& text, int width, int size = 13, int weight = FW_NORMAL)
{
    if (text.empty()) return 0;
    const int scale = GetDpiForWindow(owner);
    auto dc = GetDC(owner);
    const auto face = CreateFontW(-MulDiv(size, scale, 96), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto old = SelectObject(dc, face);
    RECT r { 0, 0, MulDiv(width, scale, 96), 0 };
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, old);
    DeleteObject(face);
    ReleaseDC(owner, dc);
    return MulDiv(r.bottom, 96, scale) + 6;
}

// A text as an edit control has it.
std::wstring editText(const std::wstring& text)
{
    std::wstring lines;
    for (auto c : text.substr(0, 60000)) {
        if (c == L'\r') continue;
        if (c == L'\n') lines += L'\r';
        lines += c;
    }
    return lines;
}

class MessageDialog final : public PanelDialog {
public:
    MessageDialog(const std::wstring& text, UINT type, const wchar_t* yes, const wchar_t* no)
        : text(text), type(type), yes(yes), no(no) { }
    ~MessageDialog() override { if (shownGlyph) DestroyIcon(shownGlyph); }

    int ask(HWND owner, const std::wstring& title)
    {
        const int needed = heightOf(owner, text, kWidth - 2 * kMargin - (glyph() ? kGlyph : 0));
        scrolls = needed > kMost;
        const int answer = int(run(owner, title, kWidth, kMargin + std::clamp(needed, glyph() ? 32 : 20, int(kMost)) + 20 + 30 + kMargin));
        const auto kind = type & MB_TYPEMASK;
        // Escape and the close box.
        return answer == IDCANCEL ? kind == MB_OK ? IDOK : kind == MB_YESNO ? IDNO : IDCANCEL : answer;
    }

private:
    enum { kWidth = 440, kMargin = 16, kGlyph = 46, kMost = 340 };
    enum { Text = 10, Glyph };

    PCWSTR glyph() const
    {
        switch (type & MB_ICONMASK) {
        case MB_ICONWARNING: return IDI_WARNING;
        case MB_ICONERROR: return IDI_ERROR;
        case MB_ICONINFORMATION: return IDI_INFORMATION;
        }
        // A question's own text says that it is one.
        return nullptr;
    }
    HWND create() override
    {
        // It stays the system's: shared, and drawn at the size it has here.
        if (glyph()) add(L"STATIC", L"", SS_ICON | SS_REALSIZECONTROL, Glyph);
        restyled();
        if (scrolls) {
            add(L"EDIT", editText(text), WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, Text, WS_EX_CLIENTEDGE);
        } else add(L"STATIC", text, SS_NOPREFIX | SS_EDITCONTROL, Text);
        const auto kind = type & MB_TYPEMASK;
        std::vector<std::pair<int, const wchar_t*>> all;
        if (kind == MB_YESNO || kind == MB_YESNOCANCEL) all = { { IDYES, yes ? yes : L"&Yes" }, { IDNO, no ? no : L"&No" } };
        else all = { { IDOK, yes ? yes : L"OK" } };
        if (kind == MB_YESNOCANCEL || kind == MB_OKCANCEL) all.push_back({ IDCANCEL, kind == MB_OKCANCEL && no ? no : L"Cancel" });
        const auto place = (type & MB_DEFMASK) == MB_DEFBUTTON2 ? 1u : (type & MB_DEFMASK) == MB_DEFBUTTON3 ? 2u : 0u;
        HWND first = nullptr;
        for (size_t i = 0; i < all.size(); ++i) {
            const bool chosen = i == std::min<size_t>(place, all.size() - 1);
            const auto button = add(L"BUTTON", all[i].second, WS_TABSTOP | (chosen ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), all[i].first);
            SetWindowSubclass(button, copyProc, kCopy, reinterpret_cast<DWORD_PTR>(&text));
            if (!chosen) continue;
            first = button;
            SendMessageW(hwnd, DM_SETDEFID, WPARAM(all[i].first), 0);
        }
        MessageBeep(type & MB_ICONMASK);
        return first;
    }
    void restyled() override
    {
        HICON next = nullptr;
        if (const auto control = item(Glyph); control && SUCCEEDED(LoadIconWithScaleDown(nullptr, glyph(), px(32), px(32), &next))) {
            SendMessageW(control, STM_SETICON, reinterpret_cast<WPARAM>(next), 0);
            if (const auto old = std::exchange(shownGlyph, next)) DestroyIcon(old);
        }
    }
    void layout(int width, int height) override
    {
        const int margin = px(kMargin), bottom = height - margin - px(30), left = margin + (glyph() ? px(kGlyph) : 0);
        place(Glyph, margin, margin, px(32), px(32));
        // One line stands at the middle of the icon.
        const int room = bottom - px(20) - margin, tall = scrolls ? room : textHeight(font, text, width - margin - left);
        place(Text, left, margin + (glyph() && tall < px(32) ? (px(32) - tall) / 2 : 0), width - margin - left, room);
        int right = width - margin;
        for (int id : { int(IDCANCEL), int(IDNO), int(IDYES), int(IDOK) }) {
            if (!item(id)) continue;
            const int wide = buttonWidth(id);
            place(id, right - wide, bottom, wide, px(30));
            right -= wide + px(8);
        }
    }
    void command(int id, int) override { if (id == IDOK || id == IDYES || id == IDNO) finish(id); }

    const std::wstring text;
    const UINT type;
    const wchar_t* const yes;
    const wchar_t* const no;
    bool scrolls = false;
    HICON shownGlyph = nullptr;
};

class TextDialog final : public PanelDialog {
public:
    TextDialog(const std::wstring& text, const std::wstring& value) : value(value), text(text) { }
    bool ask(HWND owner, const std::wstring& title)
    {
        const int needed = text.empty() ? 0 : heightOf(owner, text, kWidth - 2 * kMargin);
        scrolls = needed > kMost;
        const int words = needed ? std::min(needed, int(kMost)) + 8 : 0;
        return run(owner, title, kWidth, kMargin + words + kField + 20 + kButton + kMargin) == IDOK;
    }
    std::wstring value;

private:
    enum { kWidth = 440, kMargin = 16, kMost = 240, kField = 26, kButton = 30 };
    enum { Text = 10, Field };
    HWND create() override
    {
        if (scrolls) add(L"EDIT", editText(text), WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, Text, WS_EX_CLIENTEDGE);
        else if (!text.empty()) add(L"STATIC", text, SS_NOPREFIX | SS_EDITCONTROL, Text);
        const auto field = add(L"EDIT", value, WS_TABSTOP | ES_AUTOHSCROLL, Field, WS_EX_CLIENTEDGE);
        SendMessageW(field, EM_SETSEL, 0, -1);
        add(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
        return field;
    }
    void layout(int width, int height) override
    {
        const int margin = px(kMargin), bottom = height - margin - px(kButton), field = bottom - px(20) - px(kField);
        if (item(Text)) place(Text, margin, margin, width - 2 * margin, field - px(8) - margin);
        place(Field, margin, field, width - 2 * margin, px(kField));
        const int cancel = buttonWidth(IDCANCEL), ok = std::max(buttonWidth(IDOK), cancel);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(kButton));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(kButton));
    }
    void command(int id, int) override
    {
        if (id != IDOK) return;
        value = windowText(item(Field));
        finish(IDOK);
    }

    const std::wstring text;
    bool scrolls = false;
};

class TaskDialog final : public PanelDialog {
public:
    explicit TaskDialog(const TASKDIALOGCONFIG& config) : config(config)
    {
        for (UINT i = 0; i < config.cButtons; ++i) all.push_back({ config.pButtons[i].nButtonID, config.pButtons[i].pszButtonText });
        if (config.dwCommonButtons & TDCBF_CANCEL_BUTTON) all.push_back({ IDCANCEL, L"Cancel" });
        links = config.dwFlags & TDF_USE_COMMAND_LINKS;
        // A long list scrolls.
        listed = config.cRadioButtons > 6;
    }
    ~TaskDialog() override
    {
        if (shownGlyph) DestroyIcon(shownGlyph);
        if (large) DeleteObject(large);
    }
    int ask()
    {
        const auto owner = config.hwndParent;
        const int room = kWidth - 2 * kMargin - left();
        const int head = heightOf(owner, words(config.pszMainInstruction), room, 16, FW_SEMIBOLD), body = heightOf(owner, words(config.pszContent), room);
        int height = kMargin + std::max(head + (body ? body + kGap : 0), glyph() ? 32 : 0) + kGap;
        if (config.cRadioButtons) height += (listed ? kList : int(config.cRadioButtons) * kLine) + kGap;
        if (config.pszVerificationText) height += kLine + kGap;
        height += links ? int(all.size()) * (kButton + 6) - 6 : kButton + 8;
        return int(run(owner, words(config.pszWindowTitle), kWidth, height + kMargin));
    }
    int radio = 0;
    bool checked = false;

private:
    enum { kWidth = 460, kMargin = 16, kGlyph = 46, kGap = 10, kLine = 26, kList = 190, kButton = 30 };
    // Beside the buttons' own ids, which the caller chose.
    enum { Head = 30001, Body, Glyph, Check, List, Radio = 30100 };
    static std::wstring words(PCWSTR text) { return text ? text : L""; }
    int left() const { return glyph() ? kGlyph : 0; }
    PCWSTR glyph() const
    {
        return config.pszMainIcon == TD_WARNING_ICON ? IDI_WARNING : config.pszMainIcon == TD_ERROR_ICON ? IDI_ERROR
            : config.pszMainIcon == TD_INFORMATION_ICON ? IDI_INFORMATION : nullptr;
    }
    HWND create() override
    {
        if (glyph()) add(L"STATIC", L"", SS_ICON | SS_REALSIZECONTROL, Glyph);
        add(L"STATIC", words(config.pszMainInstruction), SS_NOPREFIX | SS_EDITCONTROL, Head);
        add(L"STATIC", words(config.pszContent), SS_NOPREFIX | SS_EDITCONTROL, Body);
        restyled();
        const auto start = config.nDefaultRadioButton;
        if (listed) {
            const auto list = add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, List);
            for (UINT i = 0; i < config.cRadioButtons; ++i) {
                SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(config.pRadioButtons[i].pszButtonText));
                if (!i || config.pRadioButtons[i].nButtonID == start) SendMessageW(list, LB_SETCURSEL, i, 0);
            }
        } else for (UINT i = 0; i < config.cRadioButtons; ++i) {
            const auto one = add(L"BUTTON", PopupMenu::plain(config.pRadioButtons[i].pszButtonText), BS_AUTORADIOBUTTON | (i ? 0 : WS_GROUP | WS_TABSTOP), Radio + int(i));
            if (config.pRadioButtons[i].nButtonID == start || (!start && !i)) SendMessageW(one, BM_SETCHECK, BST_CHECKED, 0);
        }
        if (config.pszVerificationText)
            SendMessageW(add(L"BUTTON", config.pszVerificationText, WS_GROUP | WS_TABSTOP | BS_AUTOCHECKBOX, Check), BM_SETCHECK,
                config.dwFlags & TDF_VERIFICATION_FLAG_CHECKED ? BST_CHECKED : BST_UNCHECKED, 0);
        HWND first = nullptr;
        for (size_t i = 0; i < all.size(); ++i) {
            const bool chosen = all[i].first == config.nDefaultButton;
            const auto button = add(L"BUTTON", all[i].second, (i ? 0 : WS_GROUP) | WS_TABSTOP | (links ? BS_LEFT : 0) | (chosen ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), all[i].first);
            if (!chosen) continue;
            first = button;
            SendMessageW(hwnd, DM_SETDEFID, WPARAM(all[i].first), 0);
        }
        started = GetTickCount64();
        SetWindowSubclass(hwnd, clickProc, kClick, reinterpret_cast<DWORD_PTR>(this));
        tell(hwnd, TDN_CREATED);
        if (config.pfCallback && (config.dwFlags & TDF_CALLBACK_TIMER)) SetTimer(hwnd, 1, 200, nullptr);
        MessageBeep(config.pszMainIcon == TD_WARNING_ICON ? MB_ICONWARNING : MB_OK);
        return first;
    }
    void restyled() override
    {
        const auto next = CreateFontW(-px(16), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        SendMessageW(item(Head), WM_SETFONT, reinterpret_cast<WPARAM>(next), FALSE);
        if (const auto old = std::exchange(large, next)) DeleteObject(old);
        HICON icon = nullptr;
        if (const auto control = item(Glyph); control && SUCCEEDED(LoadIconWithScaleDown(nullptr, glyph(), px(32), px(32), &icon))) {
            SendMessageW(control, STM_SETICON, reinterpret_cast<WPARAM>(icon), 0);
            if (const auto old = std::exchange(shownGlyph, icon)) DestroyIcon(old);
        }
    }
    void layout(int width, int height) override
    {
        const int margin = px(kMargin), at = margin + px(left()), room = width - margin - at;
        place(Glyph, margin, margin, px(32), px(32));
        const auto tall = [&](HFONT face, int id) {
            const auto text = windowText(item(id));
            if (text.empty()) return 0;
            auto dc = GetDC(hwnd);
            const auto old = SelectObject(dc, face);
            RECT r { 0, 0, std::max(1, room), 0 };
            DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
            SelectObject(dc, old);
            ReleaseDC(hwnd, dc);
            return int(r.bottom);
        };
        const int head = tall(large, Head), body = tall(font, Body);
        place(Head, at, margin, room, head);
        place(Body, at, margin + head + px(kGap), room, body);
        int y = margin + std::max(head + (body ? body + px(kGap) : 0), glyph() ? px(32) : 0) + px(kGap);
        if (listed) {
            place(List, at, y, room, px(kList));
            y += px(kList + kGap);
        } else if (config.cRadioButtons) {
            for (UINT i = 0; i < config.cRadioButtons; ++i, y += px(kLine)) place(Radio + int(i), at, y, room, px(kLine - 2));
            y += px(kGap);
        }
        place(Check, at, y, room, px(kLine - 2));
        if (links) {
            for (size_t i = 0; i < all.size(); ++i)
                place(all[i].first, at, height - margin - px(int(all.size() - i) * (kButton + 6) - 6), room, px(kButton));
            return;
        }
        int right = width - margin;
        for (auto one = all.rbegin(); one != all.rend(); ++one) {
            const int wide = buttonWidth(one->first);
            place(one->first, right - wide, height - margin - px(kButton), wide, px(kButton));
            right -= wide + px(8);
        }
    }
    bool notify(const NMHDR& header) override
    {
        // As PanelDialog does for check boxes.
        if (!dark || header.code != NM_CUSTOMDRAW || int(header.idFrom) < Radio || int(header.idFrom) >= Radio + int(config.cRadioButtons)) return false;
        const auto& draw = reinterpret_cast<const NMCUSTOMDRAW&>(header);
        SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, CDRF_DODEFAULT);
        if (draw.dwDrawStage == CDDS_PREPAINT) {
            RECT r = draw.rc;
            r.left += px(18);
            SetTextColor(draw.hdc, color.ink);
            SetBkMode(draw.hdc, TRANSPARENT);
            DrawTextW(draw.hdc, windowText(header.hwndFrom).c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
            if (draw.uItemState & CDIS_FOCUS) DrawFocusRect(draw.hdc, &r);
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
        }
        return true;
    }
    // Before the dialog goes: what was chosen.
    void answer()
    {
        checked = SendMessageW(item(Check), BM_GETCHECK, 0, 0) == BST_CHECKED;
        for (UINT i = 0; i < config.cRadioButtons; ++i)
            if (listed ? SendMessageW(item(List), LB_GETCURSEL, 0, 0) == LRESULT(i) : SendMessageW(item(Radio + int(i)), BM_GETCHECK, 0, 0) == BST_CHECKED)
                radio = config.pRadioButtons[i].nButtonID;
    }
    bool closing() override
    {
        answer();
        return true;
    }
    void click(int id)
    {
        const auto known = std::ranges::any_of(all, [id](const auto& one) { return one.first == id; });
        // A question that is taken back has no Cancel button.
        if (!(known ? IsWindowEnabled(item(id)) != FALSE : id == IDCANCEL && (config.dwFlags & TDF_ALLOW_DIALOG_CANCELLATION))) return;
        answer();
        finish(id);
    }
    void command(int id, int code) override
    {
        // A double click on the list is the first button.
        if (id == List && code == LBN_DBLCLK) click(all.front().first);
        else if (id != List && !code) click(id);
    }
    void tell(HWND dialog, UINT event, WPARAM w = 0)
    {
        if (config.pfCallback) config.pfCallback(dialog, event, w, 0, config.lpCallbackData);
    }
    void timer(UINT_PTR) override { tell(hwnd, TDN_TIMER, WPARAM(GetTickCount64() - started)); }
    static LRESULT CALLBACK clickProc(HWND dialog, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
    {
        auto& self = *reinterpret_cast<TaskDialog*>(data);
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(dialog, clickProc, kClick);
            self.tell(dialog, TDN_DESTROYED);
        }
        if (message == TDM_CLICK_BUTTON) {
            self.click(int(w));
            return 0;
        }
        if (message == TDM_ENABLE_BUTTON) {
            if (const auto button = GetDlgItem(dialog, int(w)); button && (IsWindowEnabled(button) != FALSE) != (l != 0)) EnableWindow(button, l != 0);
            return 0;
        }
        return DefSubclassProc(dialog, message, w, l);
    }
    static constexpr UINT_PTR kClick = 23;

    const TASKDIALOGCONFIG& config;
    std::vector<std::pair<int, std::wstring>> all;
    bool links = false, listed = false;
    HFONT large = nullptr;
    HICON shownGlyph = nullptr;
    ULONGLONG started = 0;
};
}

Appearance appearance()
{
    Appearance now;
    now.dark = darkMode();
    HIGHCONTRASTW contrast { sizeof(contrast) };
    now.highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON);
    // Settings, Personalization, Colors: 0xAABBGGRR, a COLORREF with alpha.
    DWORD accent = 0, size = sizeof(accent);
    if (!RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr, &accent, &size)) now.accent = accent & 0xffffff;
    if (now.highContrast) {
        now.window = GetSysColor(COLOR_WINDOW);
        now.text = GetSysColor(COLOR_WINDOWTEXT);
        now.selected = GetSysColor(COLOR_HIGHLIGHT);
    }
    return now;
}

namespace {
// A COLORREF has its red last.
uint32_t swapped(uint32_t color) { return (color & 255) << 16 | (color & 0xff00) | (color >> 16 & 255); }
}

COLORREF accentOn(COLORREF back, COLORREF otherwise)
{
    const auto chosen = appearance().accent;
    return chosen == CLR_INVALID ? otherwise : COLORREF(swapped(ReadableOn(swapped(chosen), swapped(back))));
}

COLORREF inkOn(COLORREF back) { return COLORREF(swapped(TextOn(swapped(back)))); }

const wchar_t* iconFace()
{
    static const bool fluent = [] {
        LOGFONTW wanted {};
        wanted.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(wanted.lfFaceName, L"Segoe Fluent Icons");
        bool found = false;
        auto dc = GetDC(nullptr);
        EnumFontFamiliesExW(dc, &wanted, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM out) {
            *reinterpret_cast<bool*>(out) = true;
            return 0;
        }, reinterpret_cast<LPARAM>(&found), 0);
        ReleaseDC(nullptr, dc);
        return found;
    }();
    return fluent ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
}

void followTheme(HWND dialog)
{
    const bool dark = darkMode();
    SetWindowSubclass(dialog, lookProc, kLook, dark);
    themeDialog(dialog, dark);
    // Its own scroll bar.
    setWindowTheme(dialog, dark ? L"DarkMode_Explorer" : nullptr);
}

namespace {
constexpr wchar_t kEmpty[] = L"SummitEmpty";
constexpr wchar_t kAccentStays[] = L"SummitAccentStays";
constexpr UINT_PTR kButtons = 24, kEdge = 25;

// Not the way out of a question: "Cancel" beside a button that deletes stays plain.
bool goesOn(HWND button)
{
    const int id = GetDlgCtrlID(button);
    if (id != IDCANCEL && id != IDNO) return true;
    const auto text = PopupMenu::plain(windowText(button));
    return text == L"Close" || text == L"OK" || text == L"Done";
}

LRESULT CALLBACK buttonsProc(HWND dialog, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (message == WM_NCDESTROY) {
        RemovePropW(dialog, kAccentStays);
        RemoveWindowSubclass(dialog, buttonsProc, kButtons);
    }
    if (message != WM_NOTIFY || reinterpret_cast<const NMHDR*>(l)->code != NM_CUSTOMDRAW) return DefSubclassProc(dialog, message, w, l);
    const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(l);
    const auto button = draw.hdr.hwndFrom;
    wchar_t type[16] {};
    if (!GetClassNameW(button, type, 16) || _wcsicmp(type, L"Button") || draw.dwDrawStage != CDDS_PREPAINT
        || !(GetPropW(dialog, kAccentStays) ? GetDlgCtrlID(button) == IDOK : (GetWindowLongW(button, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON) || !IsWindowEnabled(button) || appearance().highContrast || !goesOn(button))
        return DefSubclassProc(dialog, message, w, l);
    const UINT dpi = GetDpiForWindow(button);
    const auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
    const auto back = dialogBack(darkMode()), accent = accentOn(back, GetSysColor(COLOR_HIGHLIGHT));
    const auto shade = mix(accent, back, draw.uItemState & CDIS_SELECTED ? 20 : draw.uItemState & CDIS_HOT ? 10 : 0), ink = inkOn(shade);
    const Painter paint { draw.hdc };
    const auto inside = [](RECT r, int by) { return RECT { r.left + by, r.top + by, r.right - by, r.bottom - by }; };
    paint.fill(draw.rc, back);
    const auto cues = SendMessageW(dialog, WM_QUERYUISTATE, 0, 0);
    if ((draw.uItemState & CDIS_FOCUS) && !(cues & UISF_HIDEFOCUS)) {
        paint.fill(draw.rc, inkOn(back), px(5));
        paint.fill(inside(draw.rc, px(2)), back, px(4));
        paint.fill(inside(draw.rc, px(3)), shade, px(3));
    } else paint.fill(inside(draw.rc, px(1)), shade, px(4));
    const auto old = SelectObject(draw.hdc, reinterpret_cast<HFONT>(SendMessageW(button, WM_GETFONT, 0, 0)));
    SetTextColor(draw.hdc, ink);
    SetBkMode(draw.hdc, TRANSPARENT);
    auto words = inside(draw.rc, px(6));
    DrawTextW(draw.hdc, windowText(button).c_str(), -1, &words, DT_SINGLELINE | DT_VCENTER | (GetWindowLongW(button, GWL_STYLE) & BS_LEFT ? DT_LEFT : DT_CENTER)
        | (cues & UISF_HIDEACCEL ? DT_HIDEPREFIX : 0));
    SelectObject(draw.hdc, old);
    return CDRF_SKIPDEFAULT;
}

bool ownDrawn(HWND list) { return GetWindowLongW(list, GWL_STYLE) & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE); }

enum : DWORD_PTR { List, Text, Line };

LRESULT CALLBACK edgeProc(HWND control, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR kind)
{
    const bool list = kind == List;
    const auto empty = [&] { return list && !ownDrawn(control) && DefSubclassProc(control, LB_GETCOUNT, 0, 0) == 0; };
    switch (message) {
    case WM_NCDESTROY:
        RemovePropW(control, kEmpty);
        RemoveWindowSubclass(control, edgeProc, kEdge);
        break;
    case WM_SETFOCUS: case WM_KILLFOCUS: {
        const auto result = DefSubclassProc(control, message, w, l);
        RedrawWindow(control, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | (empty() ? RDW_ERASE : 0));
        return result;
    }
    case LB_ADDSTRING: case LB_INSERTSTRING: {
        // The words were where there are no lines yet.
        const bool first = empty();
        const auto result = DefSubclassProc(control, message, w, l);
        if (first) InvalidateRect(control, nullptr, TRUE);
        return result;
    }
    case WM_PAINT: {
        // No focus rectangle around a line that is not there.
        if (!empty()) break;
        PAINTSTRUCT ps {};
        const auto dc = BeginPaint(control, &ps);
        RECT area {};
        GetClientRect(control, &area);
        const auto brush = reinterpret_cast<HBRUSH>(SendMessageW(GetParent(control), WM_CTLCOLORLISTBOX, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(control)));
        FillRect(dc, &area, brush ? brush : GetSysColorBrush(COLOR_WINDOW));
        if (const auto text = static_cast<const wchar_t*>(GetPropW(control, kEmpty))) {
            if (!appearance().highContrast) SetTextColor(dc, mix(GetBkColor(dc), GetTextColor(dc), 70));
            SetBkMode(dc, TRANSPARENT);
            const auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0)));
            DrawTextW(dc, text, -1, &area, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(dc, old);
        }
        EndPaint(control, &ps);
        return 0;
    }
    case WM_NCPAINT: {
        const auto result = DefSubclassProc(control, message, w, l);
        const UINT dpi = GetDpiForWindow(control);
        const int edge = (GetWindowLongW(control, GWL_EXSTYLE) & WS_EX_CLIENTEDGE ? GetSystemMetricsForDpi(SM_CXEDGE, dpi) : 0)
            + (GetWindowLongW(control, GWL_STYLE) & WS_BORDER ? GetSystemMetricsForDpi(SM_CXBORDER, dpi) : 0);
        const bool dark = darkMode(), contrast = appearance().highContrast;
        // Windows' own edge is right for one line when it is light, and in contrast themes, which show no focus on the others.
        if (!edge || (kind == Line && (contrast || !dark)) || (contrast && GetFocus() != control)) return result;
        const auto back = dialogBack(dark), line = GetFocus() == control ? accentOn(back, GetSysColor(COLOR_HIGHLIGHT)) : mix(back, inkOn(back), 35);
        const bool plain = !list && (GetWindowLongW(control, GWL_STYLE) & ES_READONLY);
        const auto dc = GetWindowDC(control);
        RECT r {};
        GetWindowRect(control, &r);
        OffsetRect(&r, -r.left, -r.top);
        const Painter paint { dc };
        if (contrast) {
            paint.frame(r, GetSysColor(COLOR_HIGHLIGHT), edge);
            ReleaseDC(control, dc);
            return result;
        }
        const int thin = std::clamp(MulDiv(1, dpi, 96), 1, edge);
        if (edge > thin) paint.frame(r, plain ? back : dialogField(dark), edge);
        paint.frame(r, line, thin);
        ReleaseDC(control, dc);
        return result;
    }
    }
    return DefSubclassProc(control, message, w, l);
}
}

void lookOfButtons(HWND dialog) { SetWindowSubclass(dialog, buttonsProc, kButtons, 0); }

void keepAccent(HWND dialog) { SetPropW(dialog, kAccentStays, HANDLE(1)); }

void lookOfControl(HWND control)
{
    wchar_t type[16] {};
    GetClassNameW(control, type, 16);
    const bool list = !_wcsicmp(type, L"ListBox");
    if (!list && _wcsicmp(type, L"Edit")) return;
    SetWindowSubclass(control, edgeProc, kEdge, list ? List : GetWindowLongW(control, GWL_STYLE) & ES_MULTILINE ? Text : Line);
    RedrawWindow(control, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
}

void setEmptyText(HWND list, const wchar_t* text)
{
    if (GetPropW(list, kEmpty) == text) return;
    SetPropW(list, kEmpty, const_cast<wchar_t*>(text));
    InvalidateRect(list, nullptr, TRUE);
}

void markProblem(HWND text) { SetPropW(text, kProblem, HANDLE(1)); }

HRESULT showTaskDialog(const TASKDIALOGCONFIG* config, int* button, int* radio, BOOL* checked)
{
    if (!config->hwndParent || !IsWindow(config->hwndParent)) return TaskDialogIndirect(config, button, radio, checked);
    TaskDialog dialog(*config);
    const int answer = dialog.ask();
    if (answer <= 0) return E_FAIL;
    if (button) *button = answer;
    if (radio) *radio = dialog.radio;
    if (checked) *checked = dialog.checked;
    return S_OK;
}

POINT dialogPlace(HWND owner, SIZE dialog)
{
    RECT over {};
    GetWindowRect(owner ? owner : GetDesktopWindow(), &over);
    bool page = false;
    wchar_t type[64] {};
    if (owner && GetClassNameW(owner, type, 64) && !wcscmp(type, windowClass) && !IsIconic(owner))
        if (const auto* window = reinterpret_cast<const Window*>(GetWindowLongPtrW(owner, GWLP_USERDATA)); window && !IsRectEmpty(&window->pageRect)) {
            over = window->pageRect;
            MapWindowPoints(owner, nullptr, reinterpret_cast<POINT*>(&over), 2);
            page = true;
        }
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&over, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    LONG x = (over.left + over.right - dialog.cx) / 2, y = over.top + (over.bottom - over.top - dialog.cy) / 3;
    if (page) {
        x = std::max(x, over.left);
        y = std::max(y, over.top);
    }
    // Whole on the screen comes first: its buttons must be reached.
    return { std::max(work.left, std::min(x, work.right - dialog.cx)), std::max(work.top, std::min(y, work.bottom - dialog.cy)) };
}

std::optional<std::wstring> askText(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& value)
{
    TextDialog dialog(text, value);
    if (!dialog.ask(owner, title)) return std::nullopt;
    return std::move(dialog.value);
}

int showMessage(HWND owner, const std::wstring& text, const std::wstring& title, UINT type, const wchar_t* yes, const wchar_t* no)
{
    // Without a window of Summit's: before the first, or while it ends.
    if (!owner || !IsWindow(owner)) return MessageBoxW(nullptr, text.c_str(), title.c_str(), type);
    return MessageDialog(text, type, yes, no).ask(owner, title);
}

} // namespace summit::win

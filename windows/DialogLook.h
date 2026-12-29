#pragma once

#include <windows.h>
#include <commctrl.h>
#include <optional>
#include <string>

namespace summit::win {

// What the person chose in Windows for colours. In high contrast everything is
// drawn in the system's own.
struct Appearance {
    bool dark = false, highContrast = false;
    COLORREF accent = CLR_INVALID; // none known
    // Of high contrast.
    COLORREF window = 0, text = 0, selected = 0;
    bool operator==(const Appearance&) const = default;
};
Appearance appearance();
// The person's accent colour, moved as far as needed to be read on `back`.
COLORREF accentOn(COLORREF back, COLORREF otherwise);
// Black or white, for text on a colour.
COLORREF inkOn(COLORREF);

// The icons of Windows 11, or those of Windows 10 with the same numbers.
const wchar_t* iconFace();

// For a dialog made from Prompt.rc: light or dark as Windows' apps are, also
// when that changes while it is open. Call it in WM_INITDIALOG, and again after
// controls were added.
void followTheme(HWND dialog);
// For every dialog, by themeDialog(): the button that Enter presses has the
// accent colour, and lists and text boxes the same thin edge everywhere.
void lookOfButtons(HWND dialog);
void lookOfControl(HWND control);
// The accent color stays on the OK button, also while another has the focus:
// for buttons that show colors.
void keepAccent(HWND dialog);
// What a list says while nothing is in it. The text must stay: it isn't copied.
void setEmptyText(HWND list, const wchar_t* text);
// A sentence in such a dialog that says what is wrong: in red.
void markProblem(HWND text);

// Where a dialog of this size opens. Over a browser window that is over its
// page, never over the toolbar, the tabs or the sidebar: a page that asks
// something must not hide where one is.
POINT dialogPlace(HWND owner, SIZE dialog);

// A page's prompt(): a question and a field; nullopt when cancelled.
std::optional<std::wstring> askText(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& value);

// MessageBoxW's arguments and answers, in the look of Summit's other dialogs:
// a system message box stays light. yes, no: what the buttons do ("Remove"),
// in place of OK or Yes, and of No or Cancel.
int showMessage(HWND owner, const std::wstring& text, const std::wstring& title, UINT type = MB_OK, const wchar_t* yes = nullptr, const wchar_t* no = nullptr);

// TaskDialogIndirect with what Summit uses of it: an icon, the question, text,
// radio buttons, a check box, the buttons (also one below the other), and the
// timer with TDM_CLICK_BUTTON. Windows' own is light in dark mode too.
HRESULT showTaskDialog(const TASKDIALOGCONFIG*, int* button, int* radio, BOOL* checked);

} // namespace summit::win

#pragma once

#include <windows.h>
#include <commctrl.h>
#include <string>

namespace summit::win {

// For a dialog made from Prompt.rc: light or dark as Windows' apps are, also
// when that changes while it is open. Call it in WM_INITDIALOG, and again after
// controls were added.
void followTheme(HWND dialog);
// A sentence in such a dialog that says what is wrong: in red.
void markProblem(HWND text);

// MessageBoxW's arguments and answers, in the look of Summit's other dialogs:
// a system message box stays light. yes, no: what the buttons do ("Remove"),
// in place of OK or Yes, and of No or Cancel.
int showMessage(HWND owner, const std::wstring& text, const std::wstring& title, UINT type = MB_OK, const wchar_t* yes = nullptr, const wchar_t* no = nullptr);

// TaskDialogIndirect with what Summit uses of it: an icon, the question, text,
// radio buttons, a check box, the buttons (also one below the other), and the
// timer with TDM_CLICK_BUTTON. Windows' own is light in dark mode too.
HRESULT showTaskDialog(const TASKDIALOGCONFIG*, int* button, int* radio, BOOL* checked);

} // namespace summit::win

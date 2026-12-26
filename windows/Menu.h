#pragma once

#include <windows.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::win {

// A pop-up menu whose items carry what they do. show() runs the chosen item
// once the menu is gone, so an item may close the window.
class PopupMenu {
public:
    PopupMenu() : fActions(std::make_shared<Actions>()), fMenu(CreatePopupMenu()), fOwned(true) { }
    // Items in a menu of numbered commands, which stays the caller's: they
    // have the numbers after `first`, and run() does what a chosen one says.
    PopupMenu(HMENU menu, UINT first) : fActions(std::make_shared<Actions>()), fMenu(menu), fOwned(false) { fActions->first = first; }
    bool run(UINT choice);
    PopupMenu(const PopupMenu&) = delete;
    PopupMenu(PopupMenu&& other) : fActions(other.fActions), fMenu(other.fMenu), fOwned(std::exchange(other.fOwned, false)) { }
    ~PopupMenu() { if (fOwned) DestroyMenu(fMenu); }

    // label may have "&" mnemonics and "\tCtrl+T"; names from pages go
    // through plain() first.
    void add(const std::wstring& label, std::function<void()> action, bool enabled = true, bool checked = false, bool radio = false);
    PopupMenu sub(const std::wstring& label, bool enabled = true);
    // For the item added last; the bitmap stays the caller's.
    void icon(HBITMAP);
    void separator();
    static std::wstring plain(std::wstring, size_t limit = 60);
    // point: screen coordinates. False when nothing was chosen.
    bool show(HWND owner, POINT point, UINT flags = TPM_LEFTALIGN);
private:
    struct Actions {
        std::vector<std::function<void()>> list;
        UINT first = 0;
        UINT last() const { return first + UINT(list.size()); }
    };
    PopupMenu(HMENU menu, std::shared_ptr<Actions> actions) : fActions(std::move(actions)), fMenu(menu), fOwned(false) { }
    std::shared_ptr<Actions> fActions;
    HMENU fMenu;
    bool fOwned;
};

// A disc of a color for a menu's item, a ring when it is one; side pixels.
// Ticked for the one that is chosen: a menu shows a picture in place of its
// own mark. Kept: nobody deletes it.
// edged: with a thin line around it, for colors as light or dark as what is behind.
HBITMAP colorDot(COLORREF, bool ring, int side, bool ticked = false, bool edged = false);

// A small dialog of labelled text fields, in the window's font and colours
// (Dialogs for names and addresses). nullopt when cancelled. `shown` is the
// dialog while it is open: WM_COMMAND with IDCANCEL closes it.
struct FormField {
    std::wstring label, value, hint;
    size_t limit = 4096;
    // Emoji to pick for it, with what a screen reader calls each.
    std::vector<std::pair<std::wstring, std::wstring>> choices {};
    // A password; and the field to start in, when it is not the first.
    bool secret = false, start = false;
    // Beside the field before it, for a form with many short ones.
    bool beside = false;
};
// What is wrong with an entry, and in which field; no text: nothing.
struct FormProblem {
    size_t field = 0;
    std::wstring text;
};
// `check` looks at the values before the dialog closes. What it finds wrong is
// shown under the field, spoken, and the dialog stays with what was typed.
std::optional<std::vector<std::wstring>> askForm(HWND owner, const std::wstring& title, const std::vector<FormField>&,
    const std::wstring& accept = L"OK", const std::wstring& text = {}, HWND* shown = nullptr,
    std::function<FormProblem(const std::vector<std::wstring>&)> check = {});
// Has a screen reader say a sentence that appeared beside a field (#839).
void sayProblem(HWND control, const std::wstring& text);
// A question with a button that goes on, Cancel (the default) and,
// when `option` is not null, a check box ("Don’t ask again").
// `guarded`: a key or click meant for the page does not accept it, for half a
// second after it opened.
bool askQuestion(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& accept,
    const wchar_t* optionText = nullptr, bool* option = nullptr, HWND* shown = nullptr, bool guarded = false);

// Asks for a keyboard shortcut for a command: the keys as core/Shortcuts.h
// writes them, or nullopt when cancelled. `conflict` says what saving does.
// read: what a key press is, as kept (empty: no shortcut) and as shown; for the keys of extensions.
using ShortcutReader = std::function<std::pair<std::string, std::wstring>(const MSG&)>;
std::optional<std::string> askShortcut(HWND owner, const std::wstring& command, std::function<std::wstring(const std::string&)> conflict, ShortcutReader read = {});

// What an empty text field says, in a colour that can be read in the dark
// too (EM_SETCUEBANNER's cannot).
// A visual style by name, for a control of its own look.
void setWindowTheme(HWND, const wchar_t* name);
// The tips of a window, in its colors.
void tipTheme(HWND tip, bool dark);
void setCue(HWND edit, const std::wstring& text);

// Dark mode for pop-up menus, dialogs and common controls.
bool darkMode();
void allowDarkMenus();
void themeDialog(HWND dialog, bool dark);
// What is behind such a dialog's controls, and in its lists and fields.
COLORREF dialogBack(bool dark);
COLORREF dialogField(bool dark);
// WM_CTLCOLOR* for a themed dialog; 0 when the default is right.
LRESULT dialogColor(UINT message, WPARAM, LPARAM, bool dark);

} // namespace summit::win

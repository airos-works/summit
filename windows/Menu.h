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
    PopupMenu(const PopupMenu&) = delete;
    PopupMenu(PopupMenu&& other) : fActions(other.fActions), fMenu(other.fMenu), fOwned(std::exchange(other.fOwned, false)) { }
    ~PopupMenu() { if (fOwned) DestroyMenu(fMenu); }

    // label may have "&" mnemonics and "\tCtrl+T"; names from pages go
    // through plain() first.
    void add(const std::wstring& label, std::function<void()> action, bool enabled = true, bool checked = false, bool radio = false);
    PopupMenu sub(const std::wstring& label, bool enabled = true);
    void separator();
    static std::wstring plain(std::wstring, size_t limit = 60);
    // point: screen coordinates. False when nothing was chosen.
    bool show(HWND owner, POINT point, UINT flags = TPM_LEFTALIGN);
private:
    using Actions = std::vector<std::function<void()>>;
    PopupMenu(HMENU menu, std::shared_ptr<Actions> actions) : fActions(std::move(actions)), fMenu(menu), fOwned(false) { }
    std::shared_ptr<Actions> fActions;
    HMENU fMenu;
    bool fOwned;
};

// A small dialog of labelled text fields, in the window's font and colours
// (Dialogs for names and addresses). nullopt when cancelled.
struct FormField {
    std::wstring label, value, hint;
    size_t limit = 4096;
};
std::optional<std::vector<std::wstring>> askForm(HWND owner, const std::wstring& title, const std::vector<FormField>&,
    const std::wstring& accept = L"OK", const std::wstring& text = {});
// A question with a button that goes on, Cancel (the default) and,
// when `option` is not null, a check box ("Don’t ask again").
bool askQuestion(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& accept,
    const wchar_t* optionText = nullptr, bool* option = nullptr);

// Dark mode for pop-up menus, dialogs and common controls.
bool darkMode();
void allowDarkMenus();
void themeDialog(HWND dialog, bool dark);
// WM_CTLCOLOR* for a themed dialog; 0 when the default is right.
LRESULT dialogColor(UINT message, WPARAM, LPARAM, bool dark);

} // namespace summit::win

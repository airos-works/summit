#pragma once

#include "core/SiteSearch.h"
#include <windows.h>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// The Preferences window (docs/windows.md). A page is a list of rows made
// from data; PreferencePages.cpp has them all, this window draws them.
namespace summit::win {
struct Application;

struct PreferenceRow {
    enum class Kind { Heading, Toggle, Choice, Text, Action, List, Note };
    Kind kind = Kind::Note;
    // core/SettingsIndex's id; unique in the window.
    std::string id;
    std::wstring title, detail;
    bool enabled = true;
    // Toggle
    bool on = false;
    std::function<void(bool)> toggle;
    // Choice
    std::vector<std::wstring> choices;
    int chosen = -1;
    std::function<void(int)> choose;
    // Text: commit returns what is wrong, or "".
    std::wstring text, hint;
    std::function<std::wstring(const std::wstring&)> commit;
    // The window has what was typed as `text`, and what is wrong as `detail`.
    bool wrong = false;
    // Action, and List's buttons: they get the selected item or -1.
    struct Button {
        std::wstring label;
        std::function<void(int)> action;
        bool needsItem = false;
    };
    std::vector<Button> buttons;
    // List: "left\tright"; `empty` when there are none.
    std::vector<std::wstring> items;
    int select = -1; // the item to choose now, for one that moved or is new
    std::wstring empty;
    // Other words to find it by, when SettingsIndex has no line for it.
    std::wstring words;
};

struct PreferencePage {
    std::string id;
    std::wstring title;
    const wchar_t* glyph;
    std::vector<PreferenceRow> rows;
};

// The dialog for a search engine of the user's own; without an id it is new.
void editEngine(Application&, CustomEngine, HWND over = nullptr);

// PreferencePages.cpp. Called again after every change.
std::vector<PreferencePage> preferencePages(Application&);
// Where a command is in the list "shortcuts-search", or -1.
int shortcutItem(std::string_view command);
// ContainerPreferences.cpp; only with an engine that has containers.
PreferencePage containersPage(Application&);
// The page for a "settings:<section>" of core/Commands, or "".
std::string_view preferencePageFor(std::string_view section);

// Opens the window (or brings it up), at a page and one of its rows.
void showPreferences(std::string_view page = {}, std::string_view row = {});
// After a setting changed elsewhere, while the window is open.
void refreshPreferences();
// Shows what Arc's shortcuts would change (#1373); true when they were taken over.
bool askArcShortcuts(Application&, HWND owner);
// The window for dialogs a row opens, or null.
HWND preferencesWindow();
// The message loop's keys and tabs for this window.
bool preferencesMessage(MSG&);
}

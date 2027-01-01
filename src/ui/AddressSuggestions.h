#pragma once
#include <Messenger.h>
#include <Rect.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class BBitmap;
class BWindow;

namespace summit {
// One line of the list under the address field.
struct SuggestionRow {
    // Command and Calculator: the command palette (#631, core/Commands.h).
    enum class Kind { Visit, Search, History, Bookmark, Extension, Command, Calculator, Site, Space, PinFolder };
    Kind kind = Kind::History;
    std::string title;
    // Dimmer text after the title: the short address, or "Search with …".
    std::string detail;
    // Where choosing the row goes.
    std::string url;
    // What the address field shows while the row is selected with the arrow keys.
    std::string fill;
    // The site's icon, or null.
    std::shared_ptr<const BBitmap> icon;
    // An extension's suggestion (Kind::Extension, omnibox): the title in
    // styled runs (OmniboxMarkup), the text onInputEntered gets, and whether
    // Shift+Delete removes it (onDeleteSuggestion).
    struct Run {
        enum Style : uint8_t { Plain = 0, Match = 1, Dim = 2, URL = 4 };
        std::string text;
        uint8_t style = Plain;
    };
    std::vector<Run> runs;
    std::string content;
    bool deletable = false;
    // A page that Shift+Delete takes out of the history, and one whose site
    // need not be suggested again (#1365).
    bool removable = false, avoidable = false;
    int64 tabID = 0;
    std::string engineID;
    // Kind::Command: the command's id, and its keys, drawn at the row's end.
    std::string command;
    std::string shortcut;
    // The open tab Return goes to (#722).
    bool preferred = false;
};

// Chrome's suggestion markup (<match>, <dim>, <url>, nested, with XML
// entities) as runs; text that is not markup is one plain run.
std::vector<SuggestionRow::Run> OmniboxMarkup(const std::string& description);

// The list of suggestions under the address field (Firefox's address bar
// list). It is a window of its own that never takes the focus: the address
// field keeps it, and its window moves the selection with the arrow keys. A
// click on a row sends kSuggestionChosen ("index") to the browser window.
class AddressSuggestions {
public:
    explicit AddressSuggestions(BWindow* owner);
    ~AddressSuggestions();
    AddressSuggestions(const AddressSuggestions&) = delete;
    AddressSuggestions& operator=(const AddressSuggestions&) = delete;

    // Shows rows under the address field (its frame in screen coordinates).
    // No rows hides the list.
    void Show(BRect fieldScreenFrame, std::vector<SuggestionRow> rows);
    // Rows that came late for the same text: the row under the pointer and
    // the selected one stay where they are (#722, core/AddressField.h).
    void Update(BRect fieldScreenFrame, std::vector<SuggestionRow> rows);
    static constexpr int32 kMaximumRows = 9;
    // Keep the selected and hovered rows in place when a search replies.
    void InsertSearches(BRect fieldScreenFrame, std::vector<SuggestionRow> rows, size_t place);
    void Hide();
    bool IsShowing() const { return fShowing; }
    // The selected row, -1 for none.
    int32 Selected() const { return fSelected; }
    void Select(int32 index);
    const std::vector<SuggestionRow>& Rows() const { return fRows; }

private:
    class ListWindow;
    void Place(BRect fieldScreenFrame, std::vector<SuggestionRow> rows);
    BWindow* fOwner;
    ListWindow* fWindow = nullptr;
    std::vector<SuggestionRow> fRows;
    int32 fSelected = -1;
    bool fShowing = false;
};
}

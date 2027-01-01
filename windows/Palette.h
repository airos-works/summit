#pragma once

#include "Browser.h"
#include "core/AddressField.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"

// The list under the address field: pages, open tabs, searches, !bangs,
// commands, the calculator and quick create (docs/windows.md).
namespace summit::win {
struct Window;
struct PaletteRow {
    enum class Kind { Search, Bang, Page, Bookmark, Tab, Command, Settings, Calculator, Create, Site, Space, Folder };
    Kind kind = Kind::Search;
    std::wstring title, detail, shortcut;
    // What the field shows for it, and what Enter opens.
    std::string text;
    int64_t tab = 0;
    std::string place; // a space or a folder of pins (#1354)
    // A one-off search with this engine, a command's id, or the sum's result.
    std::string engine, command, result;
    // Tab's search of one site: what it is entered with.
    std::string site;
    // Enter does this without choosing it first (AddressRow::enter).
    bool first = false;
    // The first row, "Go to": what Enter makes of the text, or the completed address.
    bool typed = false;
    std::string address;
    // What it is in the shared order (core/AddressField.h).
    AddressRow::What what = AddressRow::What::Page;
    bool page() const { return kind == Kind::Page || kind == Kind::Bookmark || kind == Kind::Site || kind == Kind::Create; }
};

class Palette {
public:
    enum class Where { Here, NewTab, Behind };
    explicit Palette(Window& window) : window(window) { }
    ~Palette();
    void create();
    void theme();
    bool visible() const { return list && IsWindowVisible(list); }
    // The address field changed; `forward` when a character was added at its
    // end, which may complete the address in the field.
    void typed();
    void hide();
    // Up, Down, Page Up and Page Down.
    bool move(unsigned key);
    // Shift+Delete on a row of the history.
    bool removePage() { return removePage(selected); }
    // Escape: whether the list was there to be closed.
    bool escape();
    // Enter in the field.
    // word: www. and .com around one word (Ctrl+Enter).
    void accept(Where, bool word = false);
    // Whether go() would search for it.
    bool wouldSearch(const std::string& text) const;
    void draw(const DRAWITEMSTRUCT&);
    int rowHeight() const;

    // Tab to search a site (core/SiteSearch.h): its chip is in the field.
    SiteSearchMode site;
    std::wstring hint;
    bool enterSite();
    bool backspace();
    void leaveSite();

    // The search engine's suggestions (SearchSuggestions.cpp): what is known
    // of them goes, as with the history.
    void forgetSearches();

    HWND list = nullptr;
    std::vector<PaletteRow> rows;
    bool composing = false;

private:
    static LRESULT CALLBACK listProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK fieldProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    bool enterSite(const std::string& typed);
    void build(bool complete);
    PaletteRow row(const AddressRow&) const;
    void show();
    void place();
    void addToList(const PaletteRow&, int at = -1);
    void suggestSearches(AddressMatches&);
    void stopSearches();
    bool askSearches(UINT_PTR timer);
    void searchesArrived(uint64_t request, int status, const std::string& body, int64_t retryAfter);
    PaletteRow searchRow(const Suggestion&) const;
    void select(int);
    void choose(int, Where);
    void go(const std::string& text, Where);
    void open(const std::string& url, Where, bool typed, const std::string& title = {}, const std::string& http = {});
    void run(const std::string& command);
    void fieldMenu(POINT screen);
    bool removePage(int row);
    void rebuild();
    void rowMenu(int row, POINT screen);

    Window& window;
    std::string text; // as typed, without the completion
    Autofill fill;
    int selected = -1, hovered = -1;
    POINT pointer { -1, -1 };
    SearchSuggestions searches;
    SearchEngine askedEngine;
    uint64_t question = 0;
    std::shared_ptr<Palette*> alive = std::make_shared<Palette*>(this);
};
}

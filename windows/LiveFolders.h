#pragma once

#include "Browser.h"
#include "core/LiveFolders.h"
#include <commctrl.h>

namespace summit::win {

// Live folders (#737, core/LiveFolders.h, docs/live-folders.md): their lists,
// when they are asked for, and the requests. Nothing runs without a folder,
// and nothing it reads is stored.
class LiveFolders {
public:
    explicit LiveFolders(Application&);
    ~LiveFolders();
    const std::vector<live::Folder>& folders() const { return app.profile.liveFolders; }
    const live::Folder* find(const std::string& id) const;
    // None in private and Tor windows.
    // Those of the space on show.
    std::vector<live::Folder> foldersFor(const Window&) const;
    const live::State& state(const std::string& id) const;
    // What to say instead of rows, or below them; empty for nothing.
    std::string message(const live::Folder&) const;
    // Adds the folder (an empty id) or changes it. What is wrong, or empty.
    std::string save(live::Folder);
    void remove(const std::string& id);
    void setCollapsed(const std::string& id, bool);
    void refresh(const std::string& id);
    void tell(); // the windows: their folders changed
    // Selects the tab that shows it, else opens one.
    void open(Window&, const std::string& url, bool background = false);
    // Makes the window's list once there is a folder for it.
    void attach(Window&);
    // A window's list came to show: asks for what is due.
    void shown();
    // The profile's folders, or the switch for this connection, changed.
    void changed();

private:
    void ask(const live::Folder&);
    bool visible(const live::Folder&) const;
    void schedule();
    void readFeeds(bool again);
    Application& app;
    std::map<std::string, live::State> states;
    std::map<std::string, uint64_t> asking;
    uint64_t nextRequest = 1;
    UINT_PTR timer = 0;
};

// The folders of one window, below its vertical tabs.
class LiveList {
public:
    explicit LiveList(Window&);
    // Its height for this room; 0: nothing to show.
    int wanted(int width, int room);
    void place(const RECT&); // empty: hidden
    void restyle();
    void refresh();
    bool on() const { return tree && IsWindowVisible(tree); }
    HWND hwnd() const { return tree; }
    void focus();
    // WM_NOTIFY and WM_CONTEXTMENU of the window; true when it was for this.
    bool notify(const NMHDR&, LRESULT&);
    bool menu(HWND from, POINT screen);
    // A key pressed in the list that leaves it.
    bool key(const MSG&);

private:
    struct Line {
        enum Kind { Folder, Row, Link, Note } kind;
        std::string folder, url;
        std::wstring text, detail, tip;
        live::Row::State state = live::Row::State::Open;
        bool collapsed = false;
        bool operator==(const Line&) const = default;
    };
    std::vector<Line> lines() const;
    const Line* at(HTREEITEM) const;
    int units(const Line&, int width) const;
    int height() const;
    void fit();
    void choose(const Line&, bool background);
    LRESULT draw(NMTVCUSTOMDRAW&);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    Window& window;
    HWND tree = nullptr;
    std::vector<Line> shown;
    std::vector<HTREEITEM> items; // as shown
    int width = 0;
    bool filling = false;
};

// The dialog for a new folder (an empty id) or an existing one.
void editLiveFolder(Window&, const std::string& id = {});

} // namespace summit::win

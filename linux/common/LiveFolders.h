// Summit for Linux: live folders (#737, core/LiveFolders.h,
// docs/live-folders.md), shared by the GNOME and KDE sidebars: the folders'
// lists, when they are asked for, and the requests. Nothing runs without a
// folder, and nothing it reads is stored.
#pragma once

#include "core/LiveFolders.h"

#include <glib.h>

#include <map>
#include <memory>
#include <string>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

class LiveFolders {
public:
    explicit LiveFolders(Browser&);
    ~LiveFolders();
    const std::vector<summit::live::Folder>& folders() const;
    // The folders this window's sidebar has: none in private, Tor and web
    // app windows; those of its space and of every space.
    std::vector<summit::live::Folder> foldersFor(const Window&) const;
    const summit::live::State& state(const std::string& id) const;
    // What to say instead of rows; empty when there is nothing to say.
    std::string message(const summit::live::Folder&) const;
    // Adds the folder (an empty id) or changes it. What is wrong, or empty.
    std::string save(summit::live::Folder);
    void remove(const std::string& id);
    void setCollapsed(const std::string& id, bool);
    void refresh(const std::string& id);
    // Its own name, or its list's or feed's.
    std::string name(const summit::live::Folder&) const;
    // The feeds Summit follows, for a folder's editor: id and title.
    std::vector<std::pair<std::string, std::string>> feeds() const;
    // The feeds, their posts or what was read changed (Feeds).
    void feedsChanged();
    // Selects the tab that shows it, else opens one.
    void open(Window&, const std::string& url, bool background = false);
    // A window's sidebar shows, changed its space or was uncovered: asks for
    // what is due.
    void shown();
    // The profile's folders changed elsewhere (Forget This Site).
    void changed();

private:
    void readFeeds(bool again);
    void ask(const summit::live::Folder&);
    void tell();
    bool visible(const summit::live::Folder&) const;
    void schedule();
    Browser& fBrowser;
    std::map<std::string, summit::live::State> fStates;
    std::map<std::string, uint64_t> fAsking;
    uint64_t fNextRequest = 1;
    guint fTimer = 0;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

} // namespace summit::desktop

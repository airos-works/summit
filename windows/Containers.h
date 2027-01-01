#pragma once

#include "Browser.h"
#include <WebKit/WKWebsiteDataStoreRef.h>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace summit::win {

// Containers (#1032, docs/windows.md): tabs whose cookies, site data, cache and
// connections are their own. A container is a store with a folder in the
// profile, Containers\<id>; the list is Containers\containers.json, which the
// engine keeps, as extensions change it too. The rules are those of the other
// platforms (core/ContainerRules.h). Ordinary windows only: private and Tor
// windows have none. Everything here is for the UI thread.
class Containers {
public:
    struct Container {
        uint32_t id = 0;
        // color and icon: Firefox's names.
        std::string name, color, icon;
    };
    // Null with an engine that has no containers, or when they are turned off
    // (SUMMIT_CONTAINERS=0): then nothing in Summit shows them.
    static std::unique_ptr<Containers> start(Application&);
    ~Containers();

    const std::vector<Container>& all() const { return list; }
    const Container* find(uint32_t id) const;
    // id, or 0 for one that is gone.
    uint32_t known(uint32_t id) const { return find(id) ? id : 0; }
    bool temporary(uint32_t id) const;
    // By its name, as the rules for links name it; 0: there is none.
    uint32_t named(const std::string& name) const;
    // For the profile's pins, which keep a container by its name and have
    // nothing of temporary ones.
    std::string pinName(uint32_t id) const;
    // Also by an earlier name.
    uint32_t pinNumber(const std::string& name) const;
    // Where the pin opens; kUnknownContainer: this device has none of its
    // name, and the person is asked before anything is loaded (Pins.h).
    uint32_t ofPin(const std::string& id) const;
    // The same for a tab, which keeps its own where that is there.
    uint32_t ofPinTab(const Tab&) const;
    // Questions that need no answer any more: the container is there again, or
    // the pin was answered in another window.
    void findAgain();

    // Its store, made on first use; null when there is no such container.
    WKWebsiteDataStoreRef store(uint32_t id);
    // Whose store it is; 0 for any other.
    uint32_t of(WKWebsiteDataStoreRef) const;
    // The stores that were made, and before clearing also those of containers
    // that have a folder: each has to be cleared.
    std::vector<WKWebsiteDataStoreRef> stores() const;
    void each(const std::function<void(uint32_t id, WKWebsiteDataStoreRef)>&) const;
    std::vector<WKWebsiteDataStoreRef> storesWithData();

    // 0: it could not be made.
    uint32_t create(const std::string& name, const std::string& color, const std::string& icon);
    uint32_t createTemporary();
    // An empty value stays as it was.
    bool update(uint32_t id, const std::string& name, const std::string& color, const std::string& icon);
    // Its tabs close and its data goes.
    void remove(uint32_t id);
    void clearData(uint32_t id, std::function<void()> done);
    // Extensions change them as well (Extensions.cpp).
    void changed(const std::string& event, uint32_t id);

    // What a New tab command opens: in the container of the window's space,
    // else as Preferences say (New tabs open in).
    uint32_t forNewTab(const Window&);
    void setForNewTab(int64_t choice);
    // choice: a container, kNewTabsNoContainer or kNewTabsTemporary. The tab,
    // or null when a temporary container could not be made.
    Tab* open(Window&, int64_t choice, const std::string& url = {}, Tab* opener = nullptr, bool select = true);
    void reopen(Tab&, int64_t choice);

    // Always open this site in. site: empty where a page can have no rule.
    static std::string site(const Tab&);
    uint32_t ruleOf(const Tab&) const;
    bool setRule(const std::string& host, uint32_t id);
    void alwaysOpenIn(Tab&, uint32_t id);
    // After Sync or a change of the list: names and numbers of the rules.
    void resolveRules();
    // A navigation of the tab's page (not of a frame) before its request:
    // true when it opens in another container instead.
    // added: the navigation is one of a new tab that the page opens.
    bool route(Tab&, const std::string& url, bool redirect, bool form, bool byPerson, bool added, bool behind = false);

    // Temporary containers go with their last tab. A closed tab keeps its for
    // two minutes, for Reopen closed tab and Undo.
    void tabClosed(uint32_t id);
    void check();
    // Before the first window: those of the last run go, and the tabs of the
    // session that is restored get new ones.
    void prepareTemporary();

    // ContainerMenus.cpp
    void newTabMenu(PopupMenu&, Window&);
    void tabMenu(PopupMenu&, Tab&);

    static COLORREF color(const std::string& name);

private:
    explicit Containers(Application&);
    void load();
    std::map<uint32_t, std::string> lasting() const; // the names, without temporary ones
    void forget(uint32_t id);
    void later(unsigned seconds);
    void dropClosed(const std::function<bool(uint32_t id)>&);
    void put(Tab&, uint32_t id, const std::string& url);

    Application& app;
    const fs::path folder;
    std::vector<Container> list;
    std::map<uint32_t, Owned<WKWebsiteDataStoreRef>> made;
    // When a temporary container was made, and when a tab of one was closed.
    std::map<uint32_t, int64_t> madeAt, closedAt;
    UINT_PTR timer = 0;
};

// The names and the values of the nine colours and the thirteen icons.
struct ContainerLook { const char* value; const wchar_t* name; };
std::vector<ContainerLook> containerColors();
std::vector<ContainerLook> containerIcons();
// A disc in the container's colour, a ring for a temporary one; side pixels.
HBITMAP containerDot(const std::string& color, bool temporary, int side);

} // namespace summit::win

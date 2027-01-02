#pragma once

#include "Browser.h"
#include "core/SinceLastVisit.h"
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKUserContentControllerRef.h>
#include <future>

namespace summit::win {

// Since Last Visit (docs/since-last-visit.md), as air/OS's: Track
// Changes in a page's menu and the ⋯ menu, the page script in the top frame of regular windows' pages
// (WinSync's content controller; private windows have none), its messages,
// and the tracked pages in since-last-visit\ beside the profile. UI thread,
// except where noted.
class WinSinceLastVisit {
public:
    explicit WinSinceLastVisit(Application&, std::optional<sincelastvisit::ContainerList> containers);
    // The script and its handler, into the controller the regular windows'
    // pages share: again each time WinSync empties it.
    using Install = void (*)(WKUserContentControllerRef, WKStringRef, WKStringRef, WKScriptMessageHandlerCallback, const void*);
    void install(WKUserContentControllerRef, Install);
    // Clearing history, and a new "stop tracking pages not visited for" (on
    // a thread).
    void forgetAll();
    void forgetSince(int64_t since); // seconds since 1970; 0 for all
    void forgetSite(const std::string& site);
    void forgetContainer(uint32_t container); // deleted, or new
    void prune(int days);
    // The ⋯ menu's Track Changes (or Stop Tracking Changes) for the tab's
    // page, the settings submenu's items, and their commands (Window.cpp).
    void pageItem(HMENU menu, Tab&);
    // Whether the tab's page is tracked; nullopt when it cannot be.
    std::optional<bool> tracks(const Tab&) const;
    void menu(HMENU settings, bool enabled);
    bool command(unsigned id, Tab* current);
    // The tracked pages' keys, for Preferences.
    std::vector<std::string> tracked() const;
    void stop(const std::string& key) { store->Untrack(key); }
    sincelastvisit::Store& kept() { return *store; }

private:
    static void message(WKScriptMessageRef, WKCompletionListenerRef, const void*);
    void track(Tab&);
    void untrack(Tab&);
    Application& app;
    std::shared_ptr<sincelastvisit::Store> store;
    std::shared_future<void> loaded; // the store has been read
    // The settings submenu's tracked pages (store keys), as it was built.
    std::vector<std::string> pages;
};

}

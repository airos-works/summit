#pragma once

#include "Browser.h"
#include "core/SinceLastVisit.h"
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKUserContentControllerRef.h>

namespace summit::win {

// Since Last Visit (docs/since-last-visit.md), as air/OS's: the page script
// in the top frame of regular windows' pages (WinSync's content controller;
// private windows have none), its messages, and the remembered pages in
// since-last-visit\ beside the profile. UI thread, except where noted.
class WinSinceLastVisit {
public:
    explicit WinSinceLastVisit(Application&);
    // The script and its handler, into the controller the regular windows'
    // pages share: again each time WinSync empties it.
    using Install = void (*)(WKUserContentControllerRef, WKStringRef, WKStringRef, WKScriptMessageHandlerCallback, const void*);
    void install(WKUserContentControllerRef, Install);
    // Clearing history, and a new "remember pages for" (on a thread).
    void forgetAll();
    void prune(int days);
    // The settings submenu's items and their commands (Window.cpp).
    void menu(HMENU settings, bool enabled);
    bool command(unsigned id);

private:
    static void message(WKScriptMessageRef, WKCompletionListenerRef, const void*);
    Application& app;
    std::shared_ptr<sincelastvisit::Store> store;
    std::vector<std::string> offSites;
};

}

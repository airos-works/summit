#pragma once

#include "Browser.h"

namespace summit::win {
class ExtensionCommands;
class ExtensionSidebars;
constexpr UINT syncExtensionTabs = WM_APP + 3;

class WinExtensions final {
public:
    explicit WinExtensions(Application&);
    ~WinExtensions();
    bool starting() const;
    // None was loaded in Safe Mode; turning them on loads them as a start does.
    bool offForSafeMode() const;
    void turnOnAfterSafeMode();
    // At a start: an extension that blocks has its rules from the last run, and
    // they do not work yet (#1072).
    bool blockingRulesPending();
    // The installed ones, as a JSON list for the debugging tools.
    std::string describe() const;
    // What they ask of the browser, their menu items and keys (#946); null while none runs.
    ExtensionCommands* commands() const;
    // Their panels beside the page (#1086).
    ExtensionSidebars& sidebars() const;
    // The next page is for this address, which may be an extension's (true);
    // empty: for no extension.
    bool prepare(const std::string& url);
    void changed(Window&);
    void sync(Window&);
    void closed(Window&);
    void menu(Window&);
    void manage(Window&);
    // The manager with the question about this package.
    void install(Window&, const fs::path& package);
    // On an extension's page in one of the stores, in an ordinary window:
    // Install Extension, or Manage Extension (core/StoreOffer.h).
    void offer(Tab&);
    // From time to time: looks for updates that are due.
    void update();
    void offerChosen(Tab&, const std::string& link);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
}

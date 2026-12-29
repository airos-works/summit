#pragma once

#include "Browser.h"

namespace summit { struct DownloadRecord; }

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
    // Whether pages wait because an extension that blocks is loading, or its
    // rules do not work yet (#1072, #1314): at a start, after installing it,
    // turning it on or an update (#1213). PagesWaitForRules() has the limits.
    // inTimer: asked from a timer, when no other message was left.
    bool pagesWaitForRules(bool inTimer);
    // What the ordinary windows say meanwhile; empty for nothing.
    std::string blockingNotice() const;
    // The installed ones, as a JSON list for the debugging tools.
    std::string describe() const;
    // chrome.management's ExtensionInfo of one, as JSON (empty: not installed),
    // or of all for an empty identifier.
    std::string management(const std::string& identifier) const;
    // What they ask of the browser, their menu items and keys (#946); null while none runs.
    ExtensionCommands* commands() const;
    // Their panels beside the page (#1086).
    ExtensionSidebars& sidebars() const;
    // The next page is for this address, which may be an extension's (true);
    // empty: for no extension.
    bool prepare(const std::string& url);
    void changed(Window&);
    void pageDownload(const char* event, uint64_t, const DownloadRecord&);
    void sync(Window&);
    void moreUnloaded(Window&); // makes the next pages for its unloaded tabs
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

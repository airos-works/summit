#pragma once

#include "Browser.h"

namespace summit::win {
constexpr UINT syncExtensionTabs = WM_APP + 3;

class WinExtensions final {
public:
    explicit WinExtensions(Application&);
    ~WinExtensions();
    bool starting() const;
    // None was loaded in Safe Mode; turning them on loads them as a start does.
    bool offForSafeMode() const;
    void turnOnAfterSafeMode();
    // The installed ones, as a JSON list for the debugging tools.
    std::string describe() const;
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

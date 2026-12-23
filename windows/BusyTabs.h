#pragma once

#include "Browser.h"
#include "core/EnergySaver.h"

namespace summit::win {

// The warning about a site whose hidden tabs keep a processor core busy
// (#820). When to warn is energy::BusyMonitor's; one notice at a time, in the
// notice bar of a window that can be seen.
class BusyTabs {
public:
    explicit BusyTabs(Application&);
    ~BusyTabs();
    // The setting changed.
    void apply();
    std::optional<TranslationNotice> notice(const Window&) const;
    void command(const std::string& answer);

private:
    void check();
    void show(Window*);
    bool stands() const;

    Application& app;
    energy::BusyMonitor monitor;
    std::map<int64_t, int64_t> seen; // tab, when it was last on screen
    std::optional<energy::BusyMonitor::Warning> warning;
    const Window* place = nullptr; // where it shows; compared only
    UINT_PTR timer = 0;
};

}

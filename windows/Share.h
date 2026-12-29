#pragma once

#include "Browser.h"

namespace summit::win {

// What goes to the system's share dialog (#816). A file stays in memory: the
// program that gets it asks for its bytes.
struct ShareItem {
    struct File {
        std::wstring name;
        std::shared_ptr<const std::vector<uint8_t>> data;
    };
    std::string title, text, url;
    std::vector<File> files;
};

// The dialog, one at a time in a window. `done` hears once whether something
// was shared. False when Windows cannot show it.
bool share(Window&, ShareItem, std::function<void(bool shared)> done = {});

// The window is in front again: ends a share whose dialog went without a word.
void shareReturned(Window&);

// navigator.share() of the tab's pages, with an engine that has it.
bool canTakeShares();
void takeShares(Tab&);
void leaveShares(Tab&);

}

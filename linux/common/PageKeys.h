// Summit for Linux: keys that a page may use before Summit's command does
// (#1224, docs/browser-ui.md "Keyboard shortcuts"): Find, Save, Print, Reload
// and zoom. All others are Summit's, whatever the page does.
#pragma once

#include <functional>
#include <span>
#include <string>
#include <string_view>

#include <wpe/webkit.h>

namespace summit::desktop {

// The commands of the registry (core/Commands.h) whose keys a page may have.
std::span<const std::string_view> PageKeyCommands();

struct PageKey {
    // The key as the engine is given it (WPE's and X's keyval).
    unsigned keyval = 0;
    // One of PageKeyCommands(): its choice in Preferences counts.
    std::string command;
    // What the person reads: "Ctrl+F", "Find in Page".
    std::string keysLabel, label;
    // Summit's command, when the page leaves the key alone or doesn't answer.
    std::function<void()> run;
    std::function<void(const std::string&)> notice;
};

// Whether the page gets this press first: then the caller sends it to the page
// at once, and to nobody else. False: Summit's command runs as always.
bool OfferKey(WebKitWebView*, PageKey);

} // namespace summit::desktop

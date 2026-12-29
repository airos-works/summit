#pragma once
// Scripts of Summit's own in a page's isolated worlds: evaluated once with
// their text answer (#710, #711, #740), and installed with a message handler
// while a setting is on (#719, #720, #732, #739). The page cannot see them.
#include <wpe/webkit.h>

#include <functional>
#include <optional>
#include <string>

namespace summit::desktop {

// The name of an isolated world, or null for the page's own, as the engine's
// calls take it. The engine drops a named world, with everything its scripts
// left there, as soon as nothing refers to it, and a call that names one does
// so only while it runs. This keeps the world for as long as Summit runs, so
// every call that names one goes through it (tools/test_linux_worlds.py).
const char* HeldWorld(const char* world);

// The value of an expression in the top frame, as text; nullopt when the
// page went away or the script failed. "true" and "false" for booleans.
void EvaluateText(WebKitWebView*, const std::string& expression, const char* world, std::function<void(std::optional<std::string>)> done = {});

// A user script at document start and a handler for its messages, in a world
// of a view's user content (shared by a page and those it opened).
struct WorldScript {
    const char* world;
    const char* handler;
    const char* script;
    // What an open page is told when the script goes; may be null.
    const char* stop = nullptr;
    bool allFrames = true;
    void (*message)(WebKitUserContentManager*, const std::string& text) = nullptr;
};
// Puts it in, or takes it away; nothing when it is so already. A page that
// is open gets it too, so a setting works without a reload.
void SetWorldScript(WebKitWebView*, const WorldScript&, bool on);

} // namespace summit::desktop

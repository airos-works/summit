#pragma once

#include "Browser.h"
#include <optional>

namespace summit::win {
// Runs a script in a tab's page and hands back the text it answers. The page
// shares the world the script runs in, so the answer is the page's word:
// parse it as such.
using PageAnswer = std::function<void(Tab&, std::optional<std::string>)>;
// `body` is the body of an async function with `arguments` as its
// parameters; it returns a string. `done` is not called when the tab is gone,
// and gets nullopt when the page refused or failed.
void callPage(Tab&, std::string_view body, const std::vector<std::pair<const wchar_t*, std::string>>& arguments, PageAnswer done);
// Like the others here it runs in a task of its own, without a user gesture.
// An expression as the page scripts of src/core are.
void askPage(Tab&, std::string_view expression, PageAnswer done);

// The same in a script world of Summit's own, which a page's scripts cannot
// reach, when the engine offers that; otherwise in the page's world.
void askWorld(Tab&, const wchar_t* world, std::string_view expression, PageAnswer done);
// In a page that no tab has; nothing when it is gone or the engine has no worlds.
void askHidden(WKPageRef, const wchar_t* world, std::string_view expression, std::function<void(std::optional<std::string>)> done);
bool ownWorlds();

// The tab with this id in any window.
Tab* tabWithID(int64_t id);

// BlockElement.cpp (#907): Block Element… of a page's menu, from a point in
// the pixels of the page's window.
bool canBlockElement(const Tab&);
void blockElement(Tab&, POINT at);

// SearchEngines.cpp: Add Search Engine for a page that describes its own (#721).
void addPageEngine(Window&);
}

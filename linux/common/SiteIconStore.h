#pragma once
// The engine's store of site icons ("icondatabase" in a session's cache
// folder) keeps the address of every page beside its icon, so it goes with
// the history. A mark in the folder says that nothing cleared is left in it;
// a folder without the mark is emptied before the engine opens it.
#include <filesystem>
#include <functional>
#include <wpe/webkit.h>

namespace summit::desktop {

// Before the session's site icons are turned on.
void PrepareSiteIcons(WebKitNetworkSession*);
// The same for containers that no tab has opened yet; folder holds theirs.
void PrepareContainerSiteIcons(const std::filesystem::path& folder);

// Empties the store, also of what the database keeps of deleted rows. done
// is called on this thread. What does not get that far, Summit's end
// included, is made good by the next start.
void ClearSiteIcons(WebKitNetworkSession*, std::function<void()> done);

}

#pragma once
#include "ExtensionCatalog.h"
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace summit {
// One installed extension's look at its store for a newer version (#481),
// as air/OS's ExtensionUpdater, Linux and Android do it: the Chrome Web
// Store's update service or Firefox Add-ons' API, then the download of a
// newer version, checked as a store installation is (identity).
struct ExtensionUpdateCheck {
    // The installed extension: its identity, store ("chrome" or "firefox",
    // InstalledExtension::source) and version.
    std::string identifier, source, version;
    // What was found: the store's newer version (empty when there is none),
    // why the check failed, the store's verdict on the extension ("malware",
    // "disabled" by Mozilla, "removed" from the store, #447), and whether
    // Firefox Add-ons no longer lists it.
    std::string newVersion, error, verdict;
    bool unlisted = false;
    // The downloaded new version, staged in the catalog (when newer).
    std::unique_ptr<StagedExtensionPackage> package;
};
// Blocks for the network: run it on a thread of its own. downloadRoot holds
// the downloads while they run.
void CheckExtensionStoreUpdate(ExtensionUpdateCheck&, const ExtensionCatalog&, const std::filesystem::path& downloadRoot,
    const std::atomic<bool>& cancelled);
// What a new version asks for beyond what the user approved for the
// installed one (its permissions, then its sites not covered by an approved
// pattern for every site, then a new startup page): empty when an update may install without asking.
std::vector<std::string> ExtensionAccessBeyond(const InstalledExtension& approved, const std::vector<std::string>& permissions,
    const std::vector<std::string>& origins, const std::string& previousStartupURL = {}, const std::string& nextStartupURL = {});

// What an update is loaded with. The engine carries the replaced version's
// grants over (with their expiry) and adds what it is passed, so an update
// never widens what the user allowed:
// - permissions: only those new in this version, never userScripts (it has a
//   switch of its own, off until the user turns it on);
// - origins: those new in this version, unless they overlap a site the
//   replaced version asked for and the user withheld or limited; and those a
//   lasting grant covers that this version cannot keep as it is (<all_urls>
//   when it now asks for *://*/*), so that "all sites" stays all sites.
// Call it only for an update that asks for nothing new or that the user
// approved. granted: the site access before the update (origin, expiry in ms
// or 0 for always), as SetExtensionHostAccess answers.
struct ExtensionUpdateGrants {
    std::vector<std::string> permissions, origins;
};
ExtensionUpdateGrants ExtensionGrantsForUpdate(const InstalledExtension& replaced, const std::vector<std::string>& permissions,
    const std::vector<std::string>& origins, const std::vector<std::pair<std::string, double>>& granted);
// "granted" of SetExtensionHostAccess's JSON answer; empty when unreadable.
std::vector<std::pair<std::string, double>> ExtensionGrantedSites(const std::string& answerJSON);
// The required permissions an installed extension starts with: the engine
// grants those an older engine lacked. Without userScripts, which stays as
// the user left it (in the saved grants).
std::vector<std::string> ExtensionStartupPermissions(std::vector<std::string> required);
}

#pragma once
#include "ExtensionCatalog.h"
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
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
// pattern for every site): empty when an update may install without asking.
std::vector<std::string> ExtensionAccessBeyond(const InstalledExtension& approved, const std::vector<std::string>& permissions,
    const std::vector<std::string>& origins);
}

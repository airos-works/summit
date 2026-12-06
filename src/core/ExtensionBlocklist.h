#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace summit {
// Known-malicious extensions (#447). Summit fetches a public list once a day
// and turns off an installed extension it names, saying why; the user may
// turn it on again. New installations of listed extensions are refused.
//
// The list: chrome-mal-ids of The Privacy Commons Institute (CC BY 4.0),
// Chrome and Edge extension IDs one per line, "ID  # name [category]".
// Entries it marks [divergent] (its own analysis disagreed with the
// contributing source) are left out. SUMMIT_EXTENSION_BLOCKLIST_URL (https)
// replaces the address, for tests.
inline constexpr const char* kExtensionBlocklistURL
    = "https://raw.githubusercontent.com/The-Privacy-Commons-Institute/chrome-mal-ids/master/data/current-list.txt";
inline constexpr const char* kExtensionBlocklistCredit
    = "the chrome-mal-ids list of malicious extensions (The Privacy Commons Institute, CC BY 4.0)";
std::string ExtensionBlocklistURL();
// Identifier -> what the list says of it ("name [category]", may be empty).
std::map<std::string, std::string> ParseExtensionBlocklist(std::string_view text);
// The saved copy, in the extensions folder.
std::filesystem::path ExtensionBlocklistPath(const std::filesystem::path& extensionsRoot);
std::map<std::string, std::string> LoadExtensionBlocklist(const std::filesystem::path& extensionsRoot);
// Saves a downloaded list in place of the old one; refuses a text that names
// no extension (an error page), keeping the old one.
bool SaveExtensionBlocklist(const std::filesystem::path& extensionsRoot, const std::string& text, std::string& error);
// A day after the saved copy was fetched (or there is none).
bool ExtensionBlocklistDue(const std::filesystem::path& extensionsRoot, int64_t now);
// The reason shown for a listed extension.
std::string ExtensionBlocklistReason(const std::string& label);
}

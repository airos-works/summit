#pragma once
#include "Address.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// A file of an installed extension package, as the profile keeps it: a CRX3,
// ZIP or XPI archive (stored or deflated entries, checked against their CRC),
// or an unpacked folder. name is the path inside the package
// ("icons/48.png"). Nothing when the file is missing, damaged or larger than
// limit. Only reads; nothing in the package is run.
std::optional<std::string> ReadExtensionPackageFile(const std::filesystem::path& package, std::string name,
    size_t limit = 4 * 1024 * 1024);
// Read just the signed archive bytes from an already verified component.
std::optional<std::string> ReadZipMember(std::string_view bytes, std::string_view name, size_t limit);

// Resolve a Firefox theme's header image against the applying extension's base URL.
// The returned name is suitable for ReadExtensionPackageFile.
std::string ExtensionThemeFramePath(const nlohmann::json& arguments);

// The raster image (PNG, usually) of the extension's own icon that suits size
// pixels best: the smallest of the manifest's "icons" at least that large,
// else the largest, else its toolbar action's default icon. Empty when the
// package has none Summit can read.
std::string ExtensionIconData(const std::filesystem::path& package, int size);

// Whether the package excludes access to private windows. A missing or
// unreadable manifest leaves the caller's existing decision in force.
std::optional<bool> ExtensionExcludesPrivateBrowsing(const std::filesystem::path& package, const std::string& identifier);

// What a loaded extension's manifest asks the browser to hand it (#379):
// chrome_url_overrides bookmarks and history, chrome_settings_overrides
// homepage and search provider, and Firefox's protocol_handlers, as absolute URLs (paths resolved
// against baseURL, the extension's address ending in "/"). Handlers keep
// their %s.

struct ExtensionOverrides {
    std::string bookmarks, history, homepage;
    std::optional<SearchEngine> searchProvider;
    struct Handler { std::string scheme, name, url; };
    std::vector<Handler> protocolHandlers;
};
ExtensionOverrides ParseExtensionOverrides(const std::string& manifestText, const std::string& baseURL, const std::string& identifier = {});

// First placement of an MV2 browser action or MV3 action. Empty for other manifests.
std::string ExtensionDefaultActionArea(const nlohmann::json& manifest);
// The first HTTP(S) startup URL from a prepared, localized manifest.
std::string ExtensionStartupURL(const nlohmann::json& manifest);

std::optional<SearchEngine> ReadExtensionSearchProvider(const std::filesystem::path& package,
    const std::string& baseURL, const std::string& identifier);

// A Safari web extension, as macOS ships it: an app (Name.app) whose
// Contents/PlugIns has an app extension (Name Extension.appex) with the web
// extension in its Contents/Resources (manifest.json and the rest), or that
// .appex itself. The Resources folder of the first such extension, to import
// unpacked; nothing for anything else.
std::optional<std::filesystem::path> SafariWebExtensionResources(const std::filesystem::path& bundle);

// A Safari web extension in a ZIP archive with no manifest.json of its own:
// a macOS app or .appex zipped (Example.app/Contents/PlugIns/Example
// Extension.appex/Contents/Resources/, also inside a folder) or an iOS app
// (.ipa: Payload/Example.app/PlugIns/Example Extension.appex/, flat). The
// archive path of the first such web extension folder, ending in "/", in name
// order; nothing for anything else (an extension archive, a damaged one).
std::optional<std::string> SafariWebExtensionArchiveFolder(const std::filesystem::path& archive);

// Writes the members of archive under folder (as SafariWebExtensionArchiveFolder
// gives it) into destination, a new directory: at most 10,000 entries, 64 MiB
// a file and limit bytes in all, each checked against its CRC. Paths that
// leave the folder, and symbolic links, are refused. Throws
// std::runtime_error with the reason. For a signed package, expectedBase
// is the offset where the verifier says the ZIP starts.
void ExtractArchiveFolder(const std::filesystem::path& archive, const std::string& folder,
    const std::filesystem::path& destination, uint64_t limit, std::optional<uint64_t> expectedBase = {});
}

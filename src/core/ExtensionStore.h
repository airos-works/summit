#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace summit {
inline constexpr const char* kChromeExtensionStore = "https://chromewebstore.google.com/category/extensions";
inline constexpr const char* kFirefoxExtensionStore = "https://addons.mozilla.org/en-US/firefox/extensions/";
struct ExtensionStoreItem {
    enum class Store { Chrome, Firefox } store;
    std::string identifier;
    std::string requestURL;
};
// Only extension detail pages on the two official HTTPS stores are accepted.
std::optional<ExtensionStoreItem> ParseExtensionStoreURL(std::string_view);
// The Chrome version Summit names to the store: the one its extensions see in
// their user agent (extensionPageUserAgent() in the engine). For an extension
// whose minimum_chrome_version is higher the store answers 204 without a
// package, and its update check offers nothing.
inline constexpr const char* kChromeStoreVersion = "140.0";
// The address of an item's current package.
std::string ChromePackageURL(const std::string& identifier);
struct FirefoxStoreFile {
    std::string url, identifier, hash;
    uint64_t size;
};
// Validate Mozilla's metadata before fetching a signed package. Throws on
// unavailable add-ons, malformed fields or an unexpected download origin.
FirefoxStoreFile ParseFirefoxStoreFile(std::string_view);
// The text of one of Mozilla's translated fields (a string, or one per
// language with "_default" naming the add-on's own language).
std::string FirefoxTranslatedText(const nlohmann::json& field);

}

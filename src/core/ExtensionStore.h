#pragma once
#include <nlohmann/json.hpp>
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
// The text of one of Mozilla's translated fields (a string, or one per
// language with "_default" naming the add-on's own language).
std::string FirefoxTranslatedText(const nlohmann::json& field);

}

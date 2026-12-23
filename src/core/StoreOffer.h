#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace summit {
// What Summit puts on an extension's page in the Chrome Web Store or on
// Firefox Add-ons. For an extension that is not installed: a modal dialog in
// the middle of the page (Install Extension or Cancel) that, once cancelled,
// becomes a small card at the top so the page can be read. For an installed
// one: only the small card, with Manage Extension.
struct StoreOffer {
    std::string name;
    bool installed = false;
    // Installed, but turned off in the Extensions window.
    bool disabled = false;
    // A secret of the browser window that the card's links carry, so that
    // only they count as the card's buttons.
    std::string token;
    // The store's item (its identifier or slug): a dialog cancelled on one of
    // the item's pages stays a card on its other pages in the same document
    // (the stores move between them without loading a new one).
    std::string item;
    // The store's name for the dialog's text ("Chrome Web Store", "Firefox
    // Add-ons"), or empty.
    std::string store;
};
// The card's links are summit-extension:ACTION?token=TOKEN, ACTION being
// install, manage or dismiss. The engine loads no such address: a click on
// one reaches the browser as B_WEBKIT_SCHEME_OPEN_REQUESTED.
inline constexpr const char* kStoreOfferScheme = "summit-extension";
std::string StoreOfferLink(const std::string& action, const std::string& token);
struct StoreOfferChoice {
    std::string action, token;
};
std::optional<StoreOfferChoice> ParseStoreOfferLink(std::string_view url);
// A script for BWebKitView::EvaluateJavaScriptIsolated() that shows the card
// (in place of one shown before) or, given none, takes it away. The card is
// built in a closed shadow root from elements and a constructed style sheet:
// store pages enforce Trusted Types and may refuse inline styles. What it
// remembers from one run to the next is in its world: always the same one of
// the page, and never the page's own.
std::string StoreOfferScript(const StoreOffer* offer);
// The extension's name from a store page's title: "Dark Reader - Chrome Web
// Store", "Dark Reader – Get this Extension for 🦊 Firefox (en-US)".
std::string StoreItemNameFromTitle(std::string_view title);
// Whether a Firefox Add-ons page's title says it shows an extension (not a
// theme, dictionary or language pack), so that its dialog can be shown before
// Mozilla's API has named the add-on. False when the title does not tell
// (other languages, the add-on's other pages): then wait for the API.
bool StoreTitleShowsExtension(std::string_view title);
// The store's name for StoreOffer::store.
inline constexpr const char* kChromeStoreName = "Chrome Web Store";
inline constexpr const char* kFirefoxStoreName = "Firefox Add-ons";
}

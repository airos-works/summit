#include "core/ExtensionStore.h"
#include "core/StoreOffer.h"
#include "core/ExtensionStoreDownload.h"
#include <iostream>

int main()
{
    using namespace summit;
    unsigned checks = 0;
    auto check = [&](bool value, const std::string& label) {
        ++checks;
        if (!value) { std::cerr << "FAIL: " << label << '\n'; std::exit(1); }
    };
    const std::string id = "eimadpbcbfnmbkopoojfekhnkhdbieeh";
    for (auto url : {"https://chromewebstore.google.com/detail/dark-reader/" + id,
            "https://chromewebstore.google.com/detail/" + id + "?hl=en#reviews",
            "https://chrome.google.com/webstore/detail/dark-reader/" + id + "/",
            "  https://CHROMEWEBSTORE.GOOGLE.COM:443/detail/" + id + "  ",
            // Names in other scripts are percent-encoded; the item's other pages.
            "https://chromewebstore.google.com/detail/%E7%BF%BB%E8%AF%91/" + id,
            "https://chromewebstore.google.com/detail/dark-reader/" + id + "/reviews",
            "https://chromewebstore.google.com/detail/" + id + "/support"}) {
        auto item = ParseExtensionStoreURL(url);
        check(item && item->store == ExtensionStoreItem::Store::Chrome && item->identifier == id
            && item->requestURL.find("acceptformat=crx3") != std::string::npos, url);
    }
    for (auto url : {"https://addons.mozilla.org/en-US/firefox/addon/darkreader/",
            "https://addons.mozilla.org/firefox/addon/darkreader/?utm_source=summit",
            "https://addons.mozilla.org/de/firefox/addon/darkreader",
            "https://addons.mozilla.org/en-US/firefox/addon/darkreader/reviews/",
            "https://addons.mozilla.org/en-US/firefox/addon/darkreader/versions/?page=2",
            "https://addons.mozilla.org/en-US/android/addon/darkreader/",
            "https://addons.mozilla.org/android/addon/darkreader/privacy/"}) {
        auto item = ParseExtensionStoreURL(url);
        check(item && item->store == ExtensionStoreItem::Store::Firefox && item->identifier == "darkreader"
            && item->requestURL == "https://addons.mozilla.org/api/v5/addons/addon/darkreader/", url);
    }
    {
        auto item = ParseExtensionStoreURL("https://addons.mozilla.org/ja/firefox/addon/%E7%BF%BB%E8%A8%B3/");
        check(item && item->identifier == "%E7%BF%BB%E8%A8%B3"
            && item->requestURL == "https://addons.mozilla.org/api/v5/addons/addon/%E7%BF%BB%E8%A8%B3/", "encoded slug");
    }
    for (const std::string& url : std::initializer_list<std::string> {"http://addons.mozilla.org/firefox/addon/darkreader/",
            "https://addons.mozilla.org.evil.test/firefox/addon/darkreader/",
            "https://addons.mozilla.org@evil.test/firefox/addon/darkreader/",
            "https://evil.test@addons.mozilla.org/firefox/addon/darkreader/",
            "https://addons.mozilla.org:444/firefox/addon/darkreader/",
            "https://addons.mozilla.org/firefox/addon/../",
            "https://addons.mozilla.org/firefox/addon/%2e%2e/",
            "https://addons.mozilla.org/firefox/addon/%2e/",
            "https://addons.mozilla.org/firefox/addon/a%2fb/",
            "https://addons.mozilla.org/firefox/addon/a%5cb/",
            "https://addons.mozilla.org/firefox/addon/a%0ab/",
            "https://addons.mozilla.org/firefox/addon/a%zz/",
            "https://addons.mozilla.org/firefox/addon/a%2/",
            "https://addons.mozilla.org/firefox/addon/darkreader/../x",
            "https://addons.mozilla.org/firefox/addon/darkreader//x",
            "https://addons.mozilla.org/firefox/addons/darkreader/",
            "https://addons.mozilla.org/thunderbird/addon/darkreader/",
            "https://addons.mozilla.org/en-US/firefox/extensions/",
            "https://addons.mozilla.org/en-US/firefox/",
            "https://chromewebstore.google.com/",
            "https://chromewebstore.google.com/category/extensions",
            "https://chromewebstore.google.com/detail/dark-reader/" + id + "/..",
            "https://chromewebstore.google.com/detail/%2e%2e/" + id,
            "https://addons.mozilla.org/firefox/addon/dark\\reader/",
            "https://addons.mozilla.org/firefox/addon/darkreader\n/",
            "https://chromewebstore.google.com/detail/dark-reader/short",
            "https://chromewebstore.google.com/detail/qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq",
            kChromeExtensionStore, kFirefoxExtensionStore, "file:///extension.xpi"})
        check(!ParseExtensionStoreURL(url), url);

    // The card on store pages.
    const std::string token = "0123456789abcdef0123456789abcdef";
    check(StoreOfferLink("install", token) == "summit-extension:install?token=" + token, "offer link");
    for (const char* action : {"install", "manage", "dismiss"}) {
        auto choice = ParseStoreOfferLink(StoreOfferLink(action, token));
        check(choice && choice->action == action && choice->token == token, std::string("offer choice ") + action);
    }
    for (const char* url : {"summit-extension:remove?token=abc", "summit-extension:install?token=", "summit-extension:install",
            "summit-extension:install?token=ABC", "summit-extension:install?token=ab cd", "summit-extensions:install?token=ab",
            "https://example.com/?token=ab", "summit-extension:"})
        check(!ParseStoreOfferLink(url), std::string("bad offer link ") + url);
    StoreOffer offer { "Dark \"Reader\" </script> %OFFER% %STYLE%", false, false, token };
    auto script = StoreOfferScript(&offer);
    check(script.find("\"Install Extension\"") != std::string::npos && script.find("Manage Extension") == std::string::npos, "install card");
    check(script.find("summit-extension:install?token=" + token) != std::string::npos, "install link");
    check(script.find("\"Dark \\\"Reader\\\" </script> %OFFER% %STYLE%\"") != std::string::npos, "name kept as a JSON string");
    check(script.find("%LOGO%") == std::string::npos && script.find("summit-offer-logo-rock-front") != std::string::npos, "logo");
    check(script.find("attachShadow({ mode: 'closed' })") != std::string::npos && script.find("innerHTML") == std::string::npos,
        "built from elements in a closed shadow root");
    check(script.find("\"modal\":true") != std::string::npos && script.find("showModal()") != std::string::npos
        && script.find("'Cancel'") != std::string::npos, "not installed: a modal dialog with Cancel");
    offer.item = "darkreader";
    offer.store = kFirefoxStoreName;
    script = StoreOfferScript(&offer);
    check(script.find("\"item\":\"darkreader\"") != std::string::npos && script.find("\"store\":\"Firefox Add-ons\"") != std::string::npos,
        "item and store");
    check(script.find(token) != std::string::npos && script.find("JSON.stringify([offer.name, offer.detail, offer.label, offer.store, offer.modal])")
        != std::string::npos, "what is compared carries no link secret");
    check(script.find("data-summit") == std::string::npos && script.find("dataset.summit") == std::string::npos
        && script.find("host.setAttribute(") == std::string::npos, "the element on the page is not marked");
    offer.installed = true;
    offer.disabled = true;
    script = StoreOfferScript(&offer);
    check(script.find("\"Manage Extension\"") != std::string::npos && script.find("turned off") != std::string::npos
        && script.find("summit-extension:manage?token=" + token) != std::string::npos, "manage card");
    check(script.find("\"modal\":false") != std::string::npos, "installed: the card only");
    offer.name = std::string("bad \xff utf-8");
    check(StoreOfferScript(&offer).find("const offer = {") != std::string::npos, "invalid UTF-8 replaced");
    check(StoreOfferScript(nullptr).find("const offer = null;") != std::string::npos, "removal script");
    check(StoreItemNameFromTitle("Dark Reader - Chrome Web Store") == "Dark Reader", "Chrome title");
    check(StoreItemNameFromTitle("uBlock Origin \xe2\x80\x93 Get this Extension for \xf0\x9f\xa6\x8a Firefox (en-US)") == "uBlock Origin", "Firefox title");
    check(StoreItemNameFromTitle("  Plain  ") == "Plain", "plain title");
    check(StoreTitleShowsExtension("Dark Reader \xe2\x80\x93 Get this Extension for \xf0\x9f\xa6\x8a Firefox (en-US)"), "extension title");
    check(!StoreTitleShowsExtension("Dracula \xe2\x80\x93 Get this Theme for \xf0\x9f\xa6\x8a Firefox (en-US)"), "theme title");
    check(!StoreTitleShowsExtension("Reviews for Dark Reader \xe2\x80\x93 Add-ons for Firefox (en-US)"), "other page title");
    check(!StoreTitleShowsExtension("Dark Reader \xe2\x80\x93 Holen Sie sich diese Erweiterung f\xc3\xbcr \xf0\x9f\xa6\x8a Firefox (de)"),
        "other language");

    const auto metadata = nlohmann::json::parse(R"({"type": "extension", "guid": "a@example.com", "current_version": {"file": {"status": "public", "url": "https://addons.mozilla.org/firefox/downloads/file/7/sample.xpi", "size": 42, "hash": "sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}}})");
    auto parsed = ParseFirefoxStoreFile(metadata.dump());
    check(parsed.identifier == "a@example.com" && parsed.size == 42 && parsed.hash == "sha256:" + std::string(64, 'a')
        && parsed.url == metadata["current_version"]["file"]["url"].get<std::string>(), "Mozilla download");
    auto rejected = [&](auto key, auto value) {
        auto invalid = metadata;
        invalid[nlohmann::json::json_pointer(key)] = value;
        try { ParseFirefoxStoreFile(invalid.dump()); }
        catch (const std::runtime_error&) { return true; }
        return false;
    };
    check(rejected("/type", "theme") && rejected("/guid", "") && rejected("/is_disabled", true)
        && rejected("/status", "disabled") && rejected("/current_version/file/status", "pending"), "unavailable add-ons");
    check(rejected("/current_version/file/url", "https://example.com/firefox/downloads/file/1")
        && rejected("/current_version/file/url", "https://addons.mozilla.org/firefox/downloads/file/1\n")
        && rejected("/current_version/file/hash", "sha256:" + std::string(64, 'g')), "invalid package origin or digest");
    for (auto size : {0, -1, 134217729}) check(rejected("/current_version/file/size", size), "invalid size");
    check(rejected("/current_version/file/size", 1.5), "fractional size");

    // Mozilla's translated names.
    check(FirefoxTranslatedText(nlohmann::json("Dark Reader")) == "Dark Reader", "plain name");
    check(FirefoxTranslatedText(nlohmann::json::parse(R"({"en-US": "Dark Reader"})")) == "Dark Reader", "en-US name");
    check(FirefoxTranslatedText(nlohmann::json::parse(R"({"en-GB": "Notefox", "en-US": null, "_default": "en-GB"})")) == "Notefox",
        "_default names the language");
    check(FirefoxTranslatedText(nlohmann::json::parse(R"({"_default": "de", "fr": "Lecteur"})")) == "Lecteur", "any language");
    check(FirefoxTranslatedText(nlohmann::json::parse(R"({"_default": "de"})")).empty(), "no name");
    std::cout << checks << " extension store checks passed\n";
}

#include "ExtensionStore.h"
#include "Address.h"
#include <algorithm>
#include <vector>
#include <stdexcept>

namespace summit {
FirefoxStoreFile ParseFirefoxStoreFile(std::string_view text)
{
    if (text.size() > 2 * 1024 * 1024) throw std::runtime_error("Mozilla returned too much metadata.");
    try {
        const auto addon = nlohmann::json::parse(text);
        if (addon.at("type") != "extension" || addon.value("is_disabled", false) || addon.value("status", "") == "disabled")
            throw std::runtime_error("This store item is not an available browser extension.");
        const auto& file = addon.at("current_version").at("file");
        if (file.at("status") != "public") throw std::runtime_error("This extension version is not publicly available.");
        if (!file.at("size").is_number_unsigned()) throw std::runtime_error("Invalid extension size.");
        FirefoxStoreFile result { file.at("url").get<std::string>(), addon.at("guid").get<std::string>(),
            file.at("hash").get<std::string>(), file.at("size").get<uint64_t>() };
        constexpr std::string_view prefix = "https://addons.mozilla.org/firefox/downloads/file/";
        if (result.url.compare(0, prefix.size(), prefix) || result.url.size() == prefix.size()
            || std::any_of(result.url.begin(), result.url.end(), [](unsigned char c) { return c <= 32 || c == 127 || c == '\\'; }))
            throw std::runtime_error("Mozilla returned an unexpected package address.");
        if (result.identifier.empty() || result.hash.size() != 71 || result.hash.compare(0, 7, "sha256:")
            || result.hash.find_first_not_of("0123456789abcdef", 7) != std::string::npos
            || !result.size || result.size > 128 * 1024 * 1024)
            throw std::runtime_error("Mozilla returned invalid package verification data.");
        return result;
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("Mozilla returned invalid extension metadata.");
    }
}

std::string ChromePackageURL(const std::string& identifier)
{
    return std::string("https://clients2.google.com/service/update2/crx?response=redirect&prodversion=") + kChromeStoreVersion
        + "&acceptformat=crx3&x=id%3D" + identifier + "%26uc";
}

std::optional<ExtensionStoreItem> ParseExtensionStoreURL(std::string_view input)
{
    const std::string url = Trim(input);
    if (url.size() > 4096 || url.compare(0, 8, "https://") != 0
        || std::any_of(url.begin(), url.end(), [](unsigned char c) { return c <= 32 || c == 127 || c == '\\'; }))
        return {};
    const auto slash = url.find('/', 8);
    if (slash == std::string::npos) return {};
    std::string host = url.substr(8, slash - 8);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; });
    if (host.size() > 4 && host.compare(host.size() - 4, 4, ":443") == 0) host.resize(host.size() - 4);
    const auto end = url.find_first_of("?#", slash);
    auto path = url.substr(slash + 1, end == std::string::npos ? end : end - slash - 1);
    if (!path.empty() && path.back() == '/') path.pop_back();
    std::vector<std::string> parts;
    for (size_t start = 0; start <= path.size();) {
        const auto next = path.find('/', start);
        parts.push_back(path.substr(start, next == std::string::npos ? next : next - start));
        if (next == std::string::npos) break;
        start = next + 1;
    }
    auto validSlug = [](const std::string& slug) {
        return !slug.empty() && slug.size() <= 255 && slug != "." && slug != ".."
            && std::all_of(slug.begin(), slug.end(), [](unsigned char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
            });
    };
    // A name in a store's address may be percent-encoded (names in other
    // scripts: "/detail/%E7%BF%BB%E8%AF%91/ID"). Decoded, it must still be one
    // path segment, and not "." or "..".
    auto validEncodedSlug = [&validSlug](const std::string& slug) {
        if (slug.empty() || slug.size() > 255) return false;
        std::string decoded;
        for (size_t i = 0; i < slug.size(); ++i) {
            const unsigned char c = slug[i];
            if (c == '%') {
                auto hex = [](char digit) {
                    return digit >= '0' && digit <= '9' ? digit - '0' : digit >= 'a' && digit <= 'f' ? digit - 'a' + 10
                        : digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1;
                };
                if (i + 2 >= slug.size()) return false;
                const int high = hex(slug[i + 1]), low = hex(slug[i + 2]);
                if (high < 0 || low < 0) return false;
                decoded += static_cast<char>(high * 16 + low);
                i += 2;
            } else if (validSlug(std::string(1, static_cast<char>(c))) || c == '~')
                decoded += static_cast<char>(c);
            else
                return false;
        }
        return decoded != "." && decoded != ".." && std::none_of(decoded.begin(), decoded.end(), [](unsigned char c) {
            return c < 32 || c == 127 || c == '/' || c == '\\' || c == '?' || c == '#';
        });
    };
    if (host == "chromewebstore.google.com" || host == "chrome.google.com") {
        if (host == "chrome.google.com") {
            if (parts.empty() || parts.front() != "webstore") return {};
            parts.erase(parts.begin());
        }
        // detail/ID or detail/NAME/ID, and the item's other pages after it
        // (detail/NAME/ID/reviews).
        auto isID = [](const std::string& part) {
            return part.size() == 32 && std::all_of(part.begin(), part.end(), [](char c) { return c >= 'a' && c <= 'p'; });
        };
        if (parts.size() < 2 || parts[0] != "detail") return {};
        const size_t at = isID(parts[1]) ? 1 : parts.size() >= 3 && validEncodedSlug(parts[1]) && isID(parts[2]) ? 2 : 0;
        if (!at || !std::all_of(parts.begin() + at + 1, parts.end(), validSlug)) return {};
        const auto& id = parts[at];
        return ExtensionStoreItem { ExtensionStoreItem::Store::Chrome, id,
            ChromePackageURL(id) };
    }
    if (host == "addons.mozilla.org") {
        // [LOCALE/]firefox/addon/SLUG, Firefox for Android's android/addon/SLUG
        // (the same add-on), and the add-on's other pages after it
        // (SLUG/reviews, SLUG/versions).
        auto application = [](const std::string& part) { return part == "firefox" || part == "android"; };
        if (parts.size() >= 4 && validSlug(parts[0]) && application(parts[1]) && parts[2] == "addon") parts.erase(parts.begin());
        if (parts.size() < 3 || !application(parts[0]) || parts[1] != "addon" || !validEncodedSlug(parts[2])
            || !std::all_of(parts.begin() + 3, parts.end(), validSlug)) return {};
        return ExtensionStoreItem { ExtensionStoreItem::Store::Firefox, parts[2],
            "https://addons.mozilla.org/api/v5/addons/addon/" + parts[2] + "/" };
    }
    return {};
}

std::string FirefoxTranslatedText(const nlohmann::json& field)
{
    // One string, or one per language: {"en-US": "Dark Reader"}, or for an
    // add-on without English {"en-GB": "Notefox", "en-US": null, "_default":
    // "en-GB"}, where "_default" names the language, not the text.
    if (field.is_string()) return field.get<std::string>();
    if (!field.is_object()) return {};
    auto text = [&](const std::string& language) {
        const auto found = field.find(language);
        return found != field.end() && found->is_string() && language != "_default" ? found->get<std::string>() : std::string();
    };
    if (auto english = text("en-US"); !english.empty()) return english;
    if (const auto fallback = field.find("_default"); fallback != field.end() && fallback->is_string())
        if (auto chosen = text(fallback->get<std::string>()); !chosen.empty()) return chosen;
    for (const auto& [language, value] : field.items())
        if (language != "_default" && value.is_string() && !value.get<std::string>().empty()) return value.get<std::string>();
    return {};
}
}

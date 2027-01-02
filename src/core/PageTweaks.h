#pragma once
// Page Tweaks (#637, docs/page-tweaks.md): a site's own look, kept per host
// in the profile (Profile::pageTweaks, synced): a dark version, another
// font, a text size, sticky headers let go, copying allowed and the user's
// own CSS. Every front end turns a host's tweaks into one user style sheet
// and one script for that host's pages (a URL pattern list), so sites
// without tweaks cost nothing.
#include <cstddef>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

struct PageTweak {
    // The page's colours turned dark (-apple-color-filter: apple-invert-lightness(),
    // pictures left alone), except where the page says it is dark already.
    bool dark = false;
    // A font family for the page's text ("" the page's own); code and icon
    // fonts keep theirs.
    std::string font;
    // Text-only zoom in percent (100: none).
    int textSize = 100;
    // Fixed and sticky boxes at the top of the page become part of it.
    bool hideSticky = false;
    // Copying, cutting, pasting, selecting and the context menu work even
    // where the page stops them.
    bool allowCopy = false;
    // The user's own CSS, sanitised (SanitizeTweakCSS).
    std::string css;
    // The source travels with the other tweaks. Execution is a local
    // decision, revoked on any incoming change to the source.
    std::string script;
    bool runScript = false, runInPrivate = false;
    // #1362. All of it is off, and kept: the page is as the site made it. The
    // functions below then give nothing.
    bool off = false;
    // A colour over the page ("#rrggbb", "" none) and how strong, in percent;
    // the page's contrast, brightness and saturation in percent (100: as it is).
    std::string tint;
    int tintStrength = 30, contrast = 100, brightness = 100, saturation = 100;
    // "upper", "lower", or "" as the page has it.
    std::string letterCase;
    // The text size that counts.
    int TextSize() const { return off ? 100 : textSize; }
    // What versions before #1362 know; they drop the rest.
    bool OldEmpty() const { return !dark && font.empty() && textSize == 100 && !hideSticky && !allowCopy && css.empty() && script.empty(); }
    bool NewEmpty() const { return !off && tint.empty() && contrast == 100 && brightness == 100 && saturation == 100 && letterCase.empty(); }
    bool Empty() const { return OldEmpty() && tint.empty() && contrast == 100 && brightness == 100 && saturation == 100 && letterCase.empty(); }
    bool operator==(const PageTweak&) const = default;
};

inline constexpr int kMinimumTweakTextSize = 50;
inline constexpr int kMinimumTweakTint = 5;
inline constexpr int kMaximumTweakTint = 80;
// Contrast and brightness; saturation begins at 0, which is gray.
inline constexpr int kMinimumTweakColor = 50;
inline constexpr int kMaximumTweakColor = 200;
inline constexpr int kMaximumTweakTextSize = 300;
inline constexpr size_t kMaximumTweakScript = 32 * 1024;
bool ValidTweakScript(std::string_view);
// Only evaluate in a dedicated, unprivileged world in the top frame.
// A string result is an error to show in the panel, empty for success.
std::string TweakProgram(const PageTweak&, const std::string& host, bool privateWindow, bool restricted);
inline constexpr size_t kMaximumTweakCSS = 32 * 1024;
inline constexpr size_t kMaximumPageTweaks = 2000;

// The host an address's tweaks are kept under: lower case, without port or
// user; http(s) pages with a name or IPv4 address only ("" otherwise,
// IPv6 included).
std::string PageTweakHost(std::string_view url);
// The URL match pattern of a host's pages ("*://host/*").
std::string PageTweakPatterns(const std::string& host);
// CSS safe to keep and sync: no backslashes (escapes), @import, url(),
// image(), image-set(), cross-fade(), element(), src() or expression();
// at most kMaximumTweakCSS bytes, cut at a line.
std::string SanitizeTweakCSS(std::string_view css);
// A font family name as typed: letters, digits, spaces, '-' and '_', at
// most 64 characters ("" when nothing usable is left).
std::string TweakFontFamily(std::string_view font);
// A text size kept within its range (100 for anything unusable).
int TweakTextSize(int percent);
// A tweak with each field made usable.
PageTweak SanitizedTweak(PageTweak tweak);

// The host's style sheet ("" when it needs none).
std::string PageTweakStyleSheet(const PageTweak&);
// The rules that turn a page dark, for the root elements the selector names;
// DarkPages.h uses them too.
std::string DarkPageRules(const std::string& root);
// The host's scripts, for document start in the top frame ("" for none):
// own for the browser's isolated world; page for the page's, since only a
// script there can change what the page's Event does. Neither leaves a name
// on window (#789).
struct PageTweakScriptParts {
    std::string own, page;
};
PageTweakScriptParts PageTweakScripts(const PageTweak&);
// Both in one.
std::string PageTweakScript(const PageTweak&);
// Edit Text: turns the page's designMode on or off; the result is "on" or
// "off".
extern const char* const kPageTweakEditTextScript;

nlohmann::json PageTweakJson(const PageTweak&);
// Unknown fields are ignored and unusable values dropped; nullopt for
// something that is not an object.
std::optional<PageTweak> PageTweakFromJson(const nlohmann::json&);

// What an older version drops, kept beside pageTweaks in the profile and sync
// (pageTweakLooks, by host): null when there is nothing. "base": pageTweaks has
// this host too; if that is gone, an older version removed the site's tweaks.
nlohmann::json PageTweakLookJson(const PageTweak&);
void ReadPageTweakLook(const nlohmann::json&, PageTweak&);

// Export… and Import…: one host's tweaks in a file ("HOST.summit-tweaks.json").
// A script in it is there to be read and never allowed to run: the front end
// shows it like one that Sync brought. nullopt: no such file.
struct PageTweakFile {
    std::string host;
    PageTweak tweak;
};
inline constexpr size_t kMaximumPageTweakFile = 256 * 1024;
std::string WritePageTweakFile(const std::string& host, const PageTweak&);
std::optional<PageTweakFile> ReadPageTweakFile(std::string_view text);

// Hidden elements: the element hiding rules of My filters (Block Element…,
// "host##selector") that apply to a host: its own and its parent domains'.
struct HiddenElementRule {
    size_t line = 0;          // from 1
    std::string rule, selector;
};
std::vector<HiddenElementRule> HiddenElementRules(std::string_view filters, const std::string& host);
// The filters without line (from 1).
std::string RemoveFilterLine(std::string_view filters, size_t line);
// A script for the isolated world answering a JSON array of each
// selector's count of matching elements in the top document (-1 for a
// selector that does not parse).
std::string HiddenElementCountScript(const std::vector<std::string>& selectors);

} // namespace summit

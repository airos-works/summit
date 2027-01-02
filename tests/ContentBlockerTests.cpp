#include "core/ContentBlocker.h"
#include <openssl/evp.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <utility>

using namespace summit::contentblocker;
using nlohmann::json;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

Options Standard() { return OptionsForLevel(Level::Standard); }
Options Aggressive() { return OptionsForLevel(Level::Aggressive); }
// The host table, which is off by default on air/OS until its engine has run it.
Options WithHostTable(Options options) { options.hostTable = true; return options; }
Options ByLookup(Options options, bool lookup = true) { options.aggressiveByLookup = lookup; return options; }

// A small set of scriptlets and stand-ins, as ParseResources() makes them.
const Resources& TestResources()
{
    static const Resources resources = ParseResources(R"({
        "prelude": "const scriptletGlobals = {};",
        "aliases": { "set-constant": "set-constant.js", "set": "set-constant.js", "set-constant.js": "set-constant.js",
                     "trusted-set": "trusted-set-constant.js", "proxy-apply-config.js": "proxy-apply-config.js" },
        "scriptlets": {
            "safe-self.fn": { "fn": "safeSelf", "source": "function safeSelf() {}", "deps": [], "world": "MAIN", "trusted": false },
            "set-constant.js": { "fn": "setConstant", "source": "function setConstant(a, b) {}", "deps": ["safe-self.fn"], "world": "MAIN", "trusted": false },
            "trusted-set-constant.js": { "fn": "trustedSetConstant", "source": "function trustedSetConstant() {}", "deps": [], "world": "MAIN", "trusted": true },
            "proxy-apply-config.js": { "fn": "proxyApplyConfig", "source": "function proxyApplyConfig() {}", "deps": [], "world": "MAIN", "trusted": false, "priority": 100 }
        } })",
        R"({ "aliases": { "noopjs": "noop.js", "noop.js": "noop.js", "googletagmanager_gtm.js": "googletagmanager_gtm.js", "empty": "empty",
                          "google-ima3-dai": "google-ima-dai.js" },
             "resources": { "noop.js": { "mime": "text/javascript", "base64": "KGZ1bmN0aW9uKCkge30pKCk7" },
                            "googletagmanager_gtm.js": { "mime": "text/javascript", "base64": "Ow==" },
                            "empty": { "mime": "", "base64": "" },
                            "google-ima-dai.js": { "mime": "text/javascript", "base64": "Ow==", "trusted": true } } })",
        "(function summitProcedural(filters) {})", "(function summitGeneric(lookup, site) {})");
    return resources;
}

// Standard's generic map of a converted list's library ("" when none).
std::string GenericMap(const Converted& converted)
{
    if (converted.hiding.json.size() <= 2) return { };
    const json hiding = json::parse(converted.hiding.json);
    const std::string library = hiding.at(0)["action"].value("notification", "");
    if (library.rfind("summit:library:", 0) != 0) return { };
    return json::parse(library.substr(15)).value("genericMap", "");
}

Options WithResources(Options options = OptionsForLevel(Level::Standard))
{
    options.resources = &TestResources();
    return options;
}

// The one rule a line becomes, as JSON (an empty object when none or several).
json One(const std::string& line, const Options& options = Standard())
{
    auto rules = ConvertRule(line, options);
    if (rules.size() != 1) {
        Expect(false, "one rule for " + line + ", not " + std::to_string(rules.size()));
        return json { { "trigger", json::object() }, { "action", json::object() } };
    }
    return json::parse(rules[0]);
}

void ExpectNone(const std::string& line, const Options& options = Standard())
{
    Expect(ConvertRule(line, options).empty(), "no rule for " + line);
}

// Whether a converted rule's URL filters match url, with ECMAScript regular
// expressions standing in for WebKit's (they agree on the subset used).
bool Matches(const json& rule, const std::string& url)
{
    if (!rule.contains("trigger") || !rule["trigger"].contains("url-filter")) return false;
    const auto& trigger = rule["trigger"];
    std::vector<std::string> filters { trigger["url-filter"].get<std::string>() };
    if (trigger.contains("url-filter-alternatives"))
        for (const auto& alternative : trigger["url-filter-alternatives"]) filters.push_back(alternative.get<std::string>());
    const bool caseSensitive = trigger.value("url-filter-is-case-sensitive", false);
    for (const auto& filter : filters) {
        std::regex re(filter, caseSensitive ? std::regex::ECMAScript : std::regex::ECMAScript | std::regex::icase);
        if (std::regex_search(url, re)) return true;
    }
    return false;
}

void ExpectMatch(const std::string& line, const std::string& url, bool expected)
{
    const json rule = One(line, Aggressive());
    Expect(rule["trigger"].contains("url-filter"), "a rule for " + line);
    Expect(Matches(rule, url) == expected, line + (expected ? " should match " : " should not match ") + url
        + " (filter " + rule["trigger"].dump() + ")");
}

std::string Read(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

// Every rule of a converted list is valid JSON with a regular expression
// that compiles; returns the rule count.
size_t CheckList(const RuleList& list, const std::string& name)
{
    if (list.json.empty()) return 0;
    json rules;
    try {
        rules = json::parse(list.json);
    } catch (const std::exception& error) {
        Expect(false, name + ": JSON: " + error.what());
        return 0;
    }
    Expect(rules.is_array() && rules.size() == list.rules, name + ": rule count");
    size_t bad = 0;
    for (const auto& rule : rules) {
        const auto& trigger = rule["trigger"];
        std::vector<std::string> filters { trigger["url-filter"].get<std::string>() };
        if (trigger.contains("url-filter-alternatives"))
            for (const auto& alternative : trigger["url-filter-alternatives"]) filters.push_back(alternative);
        if (trigger.contains("if-top-url"))
            for (const auto& url : trigger["if-top-url"]) filters.push_back(url);
        for (const auto& filter : filters) {
            for (unsigned char c : filter) {
                if (c >= 0x80 && bad++ < 5) Expect(false, name + ": non-ASCII filter " + filter);
            }
            try {
                std::regex re(filter, std::regex::ECMAScript);
            } catch (const std::exception&) {
                if (bad++ < 5) Expect(false, name + ": bad regular expression " + filter);
            }
            // WebKit's parser: no alternation, no counted repetition.
            bool escaped = false, inClass = false;
            for (char c : filter) {
                if (escaped) { escaped = false; continue; }
                if (c == '\\') { escaped = true; continue; }
                if (inClass) { if (c == ']') inClass = false; continue; }
                if (c == '[') { inClass = true; continue; }
                if ((c == '|' || c == '{') && bad++ < 5) Expect(false, name + ": unsupported syntax in " + filter);
            }
        }
        for (const char* key : { "if-domain", "unless-domain" }) {
            if (!trigger.contains(key)) continue;
            Expect(!trigger[key].empty(), name + ": empty domain list");
            for (const auto& domain : trigger[key]) {
                const std::string text = domain;
                for (unsigned char c : text)
                    if ((std::isupper(c) || c >= 0x80) && bad++ < 5) Expect(false, name + ": domain " + text);
            }
        }
        Expect(!(trigger.contains("if-domain") && trigger.contains("unless-domain")), name + ": both domain conditions");
        const std::string type = rule["action"]["type"];
        Expect(type == "block" || type == "ignore-previous-rules" || type == "css-display-none" || type == "notify" || type == "redirect"
                || type == "modify-headers",
            name + ": action " + type);
        if (type == "notify") {
            const std::string notification = rule["action"]["notification"];
            Expect(notification.rfind("summit:", 0) == 0, name + ": notify without a summit payload");
        }
        if (type == "block") {
            Expect(trigger.contains("resource-type"), name + ": a block without resource types");
            for (const auto& resource : trigger["resource-type"])
                Expect(resource != "top-document" && resource != "document", name + ": a block of the page itself");
        }
    }
    // The host table's blocks count as rules.
    return rules.size() + list.hosts;
}
}

std::string Sha1Hex(const std::string& text)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    EVP_Digest(text.data(), text.size(), digest, &length, EVP_sha1(), nullptr);
    std::string out;
    static const char hex[] = "0123456789abcdef";
    for (unsigned int i = 0; i < length; ++i) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 15];
    }
    return out;
}

int main(int argc, char** argv)
{
    // Levels.
    Expect(ParseLevel("standard") == Level::Standard && ParseLevel("off") == Level::Off && ParseLevel("aggressive") == Level::Aggressive, "levels");
    Expect(!ParseLevel("strong"), "unknown level");
    Expect(std::string(LevelName(Level::Aggressive)) == "aggressive", "level name");

    {
        Options options = WithResources();
        options.systemWebKit = true;
        const auto converted = Convert({ "||ads.test^\n||first.test^$first-party\n@@||ads.test/allow\n"
            "example.org##.ad\n##.generic\nexample.org##+js(set, a, b)\nexample.org##.ad:style(color:red)" }, options);
        Expect(converted.network.size() == 1, "system WebKit network list");
        const auto network = json::parse(converted.network.front().json);
        Expect(network.size() == 2 && Matches(network[0], "https://ads.test/path")
            && network[0]["trigger"]["load-type"] == json::array({ "third-party" })
            && network[1]["action"]["type"] == "ignore-previous-rules", "ordinary third-party block and exception");
        Expect(converted.hiding.rules == 1 && converted.hiding.json.find("css-display-none") != std::string::npos
            && !converted.aggressive.rules, "system WebKit site selectors without Summit notifications");
        options.genericHiding = true;
        Expect(Convert({ "##.generic" }, options).hiding.json.find("css-display-none") != std::string::npos,
            "system WebKit cookie notice rules");
    }

    // ||host^: the host and its subdomains, any scheme and port.
    ExpectMatch("||doubleclick.net^", "https://doubleclick.net/x", true);
    ExpectMatch("||doubleclick.net^", "https://ad.doubleclick.net/x", true);
    ExpectMatch("||doubleclick.net^", "http://a.b.doubleclick.net:8080/x", true);
    ExpectMatch("||doubleclick.net^", "https://notdoubleclick.net/x", false);
    ExpectMatch("||doubleclick.net^", "https://doubleclick.network/x", false);
    ExpectMatch("||doubleclick.net^", "https://example.com/?u=https://doubleclick.net/", false);
    // ||host without ^ is a prefix of the host name.
    ExpectMatch("||ads.example", "https://ads.example.com/", true);
    // Plain patterns are substrings; * is any text; ^ a separator or the end.
    ExpectMatch("/banner/ad.", "https://cdn.site/img/banner/ad.png", true);
    ExpectMatch("/banner/*/img^", "https://x.com/banner/foo/img?x=1", true);
    ExpectMatch("/banner/*/img^", "https://x.com/banner/foo/img", true);
    ExpectMatch("/banner/*/img^", "https://x.com/banner/foo/imgs", false);
    ExpectMatch("&adbox=", "https://x.com/page?a=1&adbox=2", true);
    ExpectMatch("|https://ads.", "https://ads.example.com/", true);
    ExpectMatch("|https://ads.", "https://x.com/?https://ads.", false);
    ExpectMatch("swf|", "https://x.com/a.swf", true);
    ExpectMatch("swf|", "https://x.com/a.swf?x", false);
    ExpectMatch(".com/ads/$script", "https://x.COM/ADS/a.js", true);
    ExpectMatch("/Ads/$match-case", "https://x.com/ads/a.js", false);
    ExpectMatch("/Ads/$match-case", "https://x.com/Ads/a.js", true);
    // Regular expressions WebKit can take, and \d.
    ExpectNone("/^https?:\\/\\/[a-z]{8,15}\\.top\\//");
    ExpectNone("/(ads|track)\\.example\\//");
    ExpectNone("/(?:ads)\\.js/");
    ExpectNone("/\\bads\\b/");
    ExpectNone("/*ads/");
    ExpectMatch("/\\/ad[0-9]+x\\d+\\./", "https://x.com/ad300x250.png", true);

    // Standard and Aggressive convert the same: the engine spares a page's
    // own requests at Standard. $third-party and $first-party stay.
    {
        const json rule = One("||tracker.example^");
        Expect(!rule["trigger"].contains("load-type"), "no load type: " + rule.dump());
        Expect(rule["action"]["type"] == "block", "a block");
        Expect(rule == One("||tracker.example^", Aggressive()), "levels convert the same");
        Expect(One("||t.example^$3p")["trigger"]["load-type"] == json::array({ "third-party" }), "$3p");
        Expect(One("||example.com/ads/$~third-party")["trigger"]["load-type"] == json::array({ "first-party" }), "$~third-party");
        Expect(One("||example.com/ads/$1p")["trigger"]["load-type"] == json::array({ "first-party" }), "$1p");
        Expect(WhyNotApplied("||example.com/ads/$1p", Standard()).find("Aggressive") != std::string::npos, "why: first party");
    }
    // Types: without options every request but the page and pop-ups.
    {
        const json rule = One("||tracker.example^");
        const auto types = rule["trigger"]["resource-type"];
        Expect(types == json::array({ "raw", "script", "image", "style-sheet", "font", "media", "child-document", "svg-document" }), "default types " + types.dump());
        Expect(One("||t.example^$script,image")["trigger"]["resource-type"] == json::array({ "script", "image" }), "script,image");
        Expect(One("||t.example^$xmlhttprequest,subdocument,websocket,ping,beacon")["trigger"]["resource-type"]
            == json::array({ "fetch", "child-document", "websocket", "ping" }), "xhr types");
        Expect(One("||t.example^$~script")["trigger"]["resource-type"] == json::array({ "raw", "image", "style-sheet", "font", "media", "child-document", "svg-document" }), "~script");
        Expect(One("||t.example^$popup")["trigger"]["resource-type"] == json::array({ "popup" }), "popup");
        ExpectNone("||t.example^$document");
        ExpectNone("||t.example^$webrtc");
    }
    // $domain= and its exclusions.
    {
        const json rule = One("/ads.js$domain=example.com|news.example.org");
        Expect(rule["trigger"]["if-domain"] == json::array({ "*example.com", "*news.example.org" }), "if-domain " + rule.dump());
        const json except = One("/ads.js$domain=~example.com");
        Expect(except["trigger"]["unless-domain"] == json::array({ "*example.com" }), "unless-domain " + except.dump());
        const json both = One("/ads.js$domain=example.com|~sub.example.com");
        Expect(both["trigger"]["if-domain"] == json::array({ "*example.com" }) && !both["trigger"].contains("unless-domain"), "include wins");
        ExpectNone("/ads.js$domain=google.*");
        Expect(One("/ads.js$domain=google.*|example.com")["trigger"]["if-domain"] == json::array({ "*example.com" }), "entity dropped");
        ExpectNone("/ads.js$domain=bücher.de");
    }
    // Exceptions, $important, $redirect and what is left for later.
    {
        const json exception = One("@@||example.com/ads.js$script");
        Expect(exception["action"]["type"] == "ignore-previous-rules", "exception");
        Expect(!exception["trigger"].contains("load-type"), "exceptions keep both parties");
        // Without the resources, what needs them is left out.
        ExpectNone("||example.com/gtm.js$script,redirect=googletagmanager_gtm.js");
        ExpectNone("||example.com^$redirect-rule=noopjs");
        ExpectNone("||example.com^$removeparam=utm_source");

        ExpectNone("example.com##+js(set-constant, x, true)");
        ExpectNone("example.com##.ad:has-text(Sponsored)");
        ExpectNone("example.com#?#.ad:-abp-has(.x)");
        ExpectNone("example.com##^script:has-text(ads)");
        Expect(WhyNotApplied("example.com##^script:has-text(ads)", Standard()).find("HTML") != std::string::npos, "why: HTML filter");
        ExpectNone("*$third-party");
        ExpectNone("! a comment");
        ExpectNone("[Adblock Plus 2.0]");
        ExpectNone("# a hosts file comment");
    }
    // Hosts files.
    {
        const json rule = One("0.0.0.0 tracker.example # comment");
        Expect(Matches(rule, "https://a.tracker.example/"), "hosts line");
        ExpectNone("127.0.0.1 localhost");
    }
    // Page exceptions.
    {
        // Click to load (#469): the blocks, an allowed site, and one frame
        // a placeholder's Load let through on its site.
        const std::string embeds = EmbedRules({ "allowed.example" },
            { { "news.example", "https://www.youtube-nocookie.com/embed/abc?start=5" }, { "news.example", "https://x.example/a|b" } });
        Expect(embeds.find("@@|https://www.youtube-nocookie.com/embed/abc?start=5|$subdocument,domain=news.example\n") != std::string::npos,
            "embed frame exception: " + embeds);
        Expect(embeds.find("x.example") == std::string::npos, "no exception for an address with filter syntax");
        Expect(!EmbedAddressUsable("javascript:alert(1)") && !EmbedAddressUsable("https://a.example/#x") && EmbedAddressUsable("https://a.example/p?q=1"),
            "embed addresses");
        auto embedOptions = Standard();
        // Match the URLs below directly, before host and token routing.
        embedOptions.hostTable = embedOptions.tokenTable = false;
        Converted embedRules = Convert({ embeds }, embedOptions);
        Expect(embedRules.network.size() == 1, "embed rules convert");
        const std::string& embedJson = embedRules.network.at(0).json;
        unsigned readerExceptions = 0;
        for (const auto& rule : json::parse(embedJson)) {
            const auto& trigger = rule.at("trigger");
            if (!trigger.contains("unless-top-url")) continue;
            ++readerExceptions;
            Expect(trigger["unless-top-url"] == json::array({ "^summit:feeds$", "^summit-page:///feeds\\.html$" })
                && Matches(rule, "https://www.youtube-nocookie.com/embed/abcdefghijk")
                && !Matches(rule, "https://www.youtube.com/embed/abcdefghijk"), "only Feeds handles its own Play button");
        }
        Expect(readerExceptions == 1, "one Feeds player rule");
        Expect(!One("||youtube-nocookie.com/embed/$subdocument,third-party", Standard())["trigger"].contains("unless-top-url"),
            "explicit custom rules still apply to Feeds");
        Expect(embedJson.find("if-domain\":[\"*news.example\"]") != std::string::npos && embedJson.find("*allowed.example") != std::string::npos,
            "embed exceptions: " + embedJson);
        const auto frameRule = One("@@|https://www.youtube-nocookie.com/embed/abc?start=5|$subdocument,domain=news.example", Standard());
        Expect(Matches(frameRule, "https://www.youtube-nocookie.com/embed/abc?start=5") && !Matches(frameRule, "https://www.youtube-nocookie.com/embed/abcd?start=5"),
            "embed frame exception matches that address only: " + frameRule.dump());
        const auto rules = ConvertRule("@@||example.com^$document", Standard());
        Expect(rules.size() == 2, "a page exception goes to both lists");
        const json page = json::parse(rules[0]);
        Expect(page["trigger"]["if-domain"] == json::array({ "*example.com" }) && page["action"]["type"] == "ignore-previous-rules", "page exception " + rules[0]);
        Expect(ConvertRule("@@||example.com^$generichide", Standard()).size() == 1, "hiding exception goes to the hiding list");
        Expect(ConvertRule("@@||example.com^$document", WithResources()).size() == 2, "and not to the csp list without headers");
        // $genericblock and $generichide come between the generic rules and
        // those for sites, so they cancel only the generic ones.
        const std::string list = "/generic.png\n/specific.png$domain=example.com\n@@||example.com^$genericblock\n"
            "##.generic\nexample.com##.specific\n@@||example.com^$generichide\n";
        Converted converted = Convert({ list }, ByLookup(WithResources(Aggressive())));
        Expect(converted.network.size() == 1, "one part");
        const std::string& network = converted.network.at(0).json;
        const size_t generic = network.find("/generic"), exception = network.find("ignore-previous-rules"), specific = network.find("/specific");
        Expect(generic < exception && exception < specific && specific != std::string::npos, "genericblock order: " + network);
        const std::string& hiding = converted.hiding.json;
        Expect(hiding.find("\"summit:generic\"") < hiding.find("ignore-previous-rules") && hiding.find("ignore-previous-rules") < hiding.find(".specific"),
            "generichide order: " + hiding);
        Expect(GenericMap(converted) == ".generic\x1f.generic\x1f", "generic map " + GenericMap(converted));
        // Aggressive hides the class and id selectors by the same lookup, not by rule.
        Expect(converted.aggressive.json.find(".generic") == std::string::npos, "no keyed rules in the aggressive list: " + converted.aggressive.json);
        // Without the lookup at Aggressive (air/OS for now), by rule.
        const Converted byRule = Convert({ list }, ByLookup(WithResources(Aggressive()), false));
        const std::string& aggressive = byRule.aggressive.json;
        Expect(aggressive.find(".generic") < aggressive.find("ignore-previous-rules") && aggressive.find(".specific") == std::string::npos,
            "generichide in the aggressive list: " + aggressive);
        Expect(GenericMap(byRule) == GenericMap(converted), "the same lookup either way");
    }
    {
        // EasyList deliberately exempts some local pages even at Aggressive
        // (#527). The exception is a literal substring of the top URL.
        const json rule = One("@@://192.168.$generichide", Aggressive());
        const json filters = rule.at("trigger").value("if-top-url", json::array());
        Expect(rule["action"]["type"] == "ignore-previous-rules" && filters.size() == 1,
            "local generic hiding exception " + rule.dump());
        if (filters.size() == 1) {
            const std::regex pattern(filters.front().get<std::string>());
            Expect(std::regex_search("http://192.168.1.200:8765/hide.html", pattern), "EasyList local test address");
            Expect(!std::regex_search("http://10.0.2.2:8765/hide.html", pattern), "other IP addresses remain eligible");
            Expect(!std::regex_search("http://192x168.example/hide.html", pattern), "literal dots in a local exception");
            Expect(!std::regex_search("http://bench.example/192.168.1.200", pattern), "address in the path");
        }
    }
    // Element hiding.
    {
        const json specific = One("example.com,news.example.org##.ad-banner");
        Expect(specific["action"]["type"] == "css-display-none" && specific["action"]["selector"] == ".ad-banner", "hiding " + specific.dump());
        Expect(specific["trigger"]["if-domain"] == json::array({ "*example.com", "*news.example.org" }), "hiding domains");
        // Generic selectors that start with a class or an id are looked up
        // by the page's classes and ids, at both levels (Aggressive hides the
        // matches whoever's content they are).
        const auto generic = ConvertRule("##.ad-banner > iframe", ByLookup(Standard()));
        Expect(generic.size() == 1 && generic == ConvertRule("##.ad-banner > iframe", ByLookup(Aggressive())), "generic hiding: one rule");
        const auto byRule = ConvertRule("##.ad-banner > iframe", ByLookup(Aggressive(), false));
        Expect(byRule.size() == 2 && byRule[0] == generic[0] && json::parse(byRule[1])["trigger"] == json({ { "url-filter", ".*" } })
                && json::parse(byRule[1])["action"]["type"] == "css-display-none",
            "without the lookup at Aggressive, a rule too");
        if (generic.size() == 1) {
            const json lookup = json::parse(generic[0]);
            Expect(lookup["action"]["type"] == "notify" && lookup["action"]["notification"] == "summit:generic"
                    && lookup["trigger"]["resource-type"] == json::array({ "document" }),
                "lookup marker " + lookup.dump());
            const Converted withLibrary = Convert({ "##.ad-banner > iframe\n" }, WithResources());
            Expect(GenericMap(withLibrary) == ".ad-banner\x1f.ad-banner > iframe\x1f", "lookup map " + GenericMap(withLibrary));
            const json library = json::parse(withLibrary.hiding.json).at(0);
            Expect(library["trigger"] == json({ { "url-filter", "^summit-library:" } }) && !Matches(library, "https://example.com/"),
                "the library matches nothing " + library["trigger"].dump());
            Expect(json::parse(library["action"]["notification"].get<std::string>().substr(15))["generic"] == "(function summitGeneric(lookup, site) {})",
                "generic.js in the library");
        }
        // Other generic selectors are hidden at both levels.
        const json attribute = One("##a[href^=\"https://ads.\"]");
        Expect(attribute["trigger"] == json({ { "url-filter", ".*" } }) && attribute["action"]["type"] == "css-display-none", "attribute selector");
        Expect(One("##.\\31 23")["action"]["type"] == "css-display-none", "escaped class: by rule");
        // Exceptions travel with the lookup.
        {
            Converted converted = Convert({ "##.promo\nexample.com#@#.promo\n~example.org##.side\n" }, WithResources());
            const std::string text = GenericMap(converted);
            Expect(text.find("\x1f" "example.com") != std::string::npos && text.find(".side\x1f.side\x1f" "example.org") != std::string::npos,
                "lookup exclusions: " + text);
            Expect(converted.stats.genericKeyed == 2, "two keyed selectors");
        }
        ExpectNone("example.com##div{color:red}");
        const json entity = One("google.*##.ad-box");
        Expect(entity["action"]["type"] == "css-display-none" && Matches(entity, "https://www.google.de/search")
                && !Matches(entity, "https://notgoogle.de/"), "entity hiding " + entity.dump());
        Expect(One("example.com##div[id='{{eh-id}}']")["action"]["selector"] == "div[id='{{eh-id}}']", "braces in quotes");
        const json quote = One("example.com##a[href^=\"https://ads.\"]");
        Expect(quote["action"]["selector"] == "a[href^=\"https://ads.\"]", "selector quoting");
    }
    // Whole lists: #@# exceptions, $badfilter, !#if, duplicates.
    {
        const std::string list =
            "! Title: Test list\n! Expires: 2 days\n! Licence: https://example/licence\n"
            "##.ad\n##.promo\nexample.com#@#.ad\nexample.org,example.net##.side\nexample.org#@#.side\n#@#.promo\n"
            "||ads.example^\n||ads.example^\n||bad.example^\n||bad.example^$badfilter\n"
            "!#if env_firefox\n||firefox-only.example^\n!#endif\n!#if !env_mobile\n||desktop.example^\n!#else\n||mobile.example^\n!#endif\n";
        const ListInfo info = ParseListInfo(list);
        Expect(info.title == "Test list" && info.expires == 2 * 86400 && info.license == "https://example/licence", "list info");
        // The rules themselves, not a host table.
        Options plain = WithResources(Aggressive());
        plain.hostTable = false;
        Converted converted = Convert({ list }, plain);
        Expect(converted.network.size() == 1, "one network part");
        std::string text = converted.network.at(0).json;
        const json network = json::parse(text);
        Expect(text.find("ads\\\\.example") != std::string::npos, "the block is there");
        Expect(text.find("bad\\\\.example") == std::string::npos, "badfilter removes a rule");
        Expect(text.find("firefox") == std::string::npos, "!#if env_firefox is false");
        Expect(text.find("desktop") != std::string::npos && text.find("mobile") == std::string::npos, "!#if !env_mobile and !#else");
        Expect(converted.stats.duplicates >= 1 && converted.stats.badfiltered == 2, "duplicates and badfilters counted");
        const json hiding = json::parse(converted.hiding.json);
        std::string hidingText = hiding.dump();
        Expect(GenericMap(converted) == ".ad\x1f.ad\x1f" "example.com", "and an exclusion of the lookup: " + GenericMap(converted));
        Expect(hidingText.find(".promo") == std::string::npos, "#@# without sites removes a selector");
        Expect(hidingText.find("\"if-domain\":[\"*example.net\"]") != std::string::npos, "site exception removes the site: " + hidingText);
        Expect(Convert({ list }, OptionsForLevel(Level::Off)).network.empty(), "off converts nothing");
        // Parts: each has its share of the blocks and every exception; $important blocks are in the last.
        std::string many = "@@||ok.example^\n||important.example^$important\n";
        for (int i = 0; i < 10; ++i) many += "||ads" + std::to_string(i) + ".example^\n";
        Options small = Aggressive();
        small.partBlocks = 4;
        small.hostTable = false;
        const Converted parts = Convert({ many }, small);
        Expect(parts.network.size() == 3, "three parts of at most four blocks: " + std::to_string(parts.network.size()));
        size_t blocks = 0;
        for (size_t i = 0; i < parts.network.size(); ++i) {
            const json part = json::parse(parts.network[i].json);
            const std::string dump = part.dump();
            Expect(dump.find("ok\\\\.example") != std::string::npos, "every part has the exceptions: " + dump);
            Expect((dump.find("important") != std::string::npos) == (i + 1 == parts.network.size()), "important blocks in the last part");
            for (const auto& rule : part) blocks += rule["action"]["type"] == "block";
        }
        Expect(blocks == 11 && parts.NetworkRules() == 11 + 3, "every block once: " + std::to_string(blocks));
        // Handed out as each is written, the lists are the same (#979).
        many += "##.promo\nexample.com##.ad\n||framed.example^$csp=script-src 'self'\n";
        const Converted whole = Convert({ many }, small);
        std::vector<std::pair<std::string, std::string>> written, expected;
        const Converted freed = Convert({ many }, small, { }, [&](const std::string& name, RuleList& list) {
            written.emplace_back(name, std::exchange(list.json, std::string()));
        });
        for (size_t i = 0; i < whole.network.size(); ++i)
            expected.emplace_back("network-" + std::to_string(i + 1), whole.network[i].json);
        for (const auto& [name, list] : { std::pair { "hiding", &whole.hiding }, std::pair { "aggressive", &whole.aggressive }, std::pair { "csp", &whole.csp } })
            if (list->rules) expected.emplace_back(name, list->json);
        Expect(expected.size() >= 5 && written == expected, "the lists handed out one by one: " + std::to_string(written.size()));
        Expect(freed.NetworkRules() == whole.NetworkRules() && freed.hiding.rules == whole.hiding.rules && freed.network.at(0).json.empty(), "their counts stay");
        // Cosmetic lines FindCosmetic refuses (uBlock's "example.com>>") are no network rules.
        {
            const Converted cosmetic = Convert({ "voe.sx>>,~cloudflare.com##+js(nowoif)\nnekopoi.*>>##.ad\n||ads.example^\n" }, WithHostTable(Aggressive()));
            Expect(cosmetic.network.size() == 1 && cosmetic.network[0].hosts == 1 && cosmetic.network[0].json.find(">>") == std::string::npos
                    && cosmetic.stats.unsupportedKinds.count("cosmetic-domains") && cosmetic.stats.unsupportedKinds.at("cosmetic-domains") == 2,
                "cosmetic lines with '>>' are skipped");
        }
        // The host table: plain host blocks (alone or $third-party) as hashes in the first rule of the first
        // part, and two block rules with their triggers that only the engine's sentinel addresses match,
        // before every exception. Other rules stay rules.
        {
            const std::string hosts = "@@||ok.ads.example^\n||ads.example^\n||Ads.example^\n||third.example^$third-party\n"
                                      "||path.example/x^\n||typed.example^$script\n||vip.example^$important\n||prefix.example\n"
                                      "||first.example^$~third-party\n||site.example^$domain=a.example\n";
            const Converted table = Convert({ hosts }, WithHostTable(Aggressive()));
            Expect(table.network.size() == 1 && table.network[0].hosts == 2, "host table: two hosts, " + std::to_string(table.network.at(0).hosts));
            const json rules = json::parse(table.network.at(0).json);
            CheckList(table.network[0], "host table");
            auto hex = [](std::string_view host) { return HostTableHex(HostTableHash(host)); };
            std::vector<std::string> routed;
            for (const char* host : { "ok.ads.example", "path.example", "typed.example", "vip.example", "first.example", "site.example" })
                routed.push_back(hex(host));
            std::sort(routed.begin(), routed.end());
            std::string routedText;
            for (const auto& text : routed) routedText += text;
            // ||prefix.example, which has no end, is routed by its word "prefix" (Options::tokenTable).
            Expect(rules.at(0)["action"]["notification"] == "summit:hosts:" + hex("ads.example") + "|" + hex("third.example") + "|" + routedText + "|" + hex("prefix"),
                "host table: the hashes " + rules.at(0).dump());
            Expect(!Matches(rules[0], "https://ads.example/") && !Matches(rules[0], "summit-hosts:a"), "host table: its rule matches nothing");
            Expect(HostTableHash("Ads.Example") == HostTableHash("ads.example"), "host table: hashes ignore case");
            const json any = rules.at(1), third = rules.at(2);
            Expect(any["action"]["type"] == "block" && Matches(any, "summit-hosts:a") && !Matches(any, "summit-hosts:3")
                    && !Matches(any, "https://summit-hosts:a.example/") && !any["trigger"].contains("load-type"),
                "host table: the block for any request " + any.dump());
            Expect(third["action"]["type"] == "block" && Matches(third, "summit-hosts:3") && third["trigger"]["load-type"] == json::array({ "third-party" }),
                "host table: the third-party block " + third.dump());
            Expect(any["trigger"]["resource-type"] == json::parse(ConvertRule("||ads.example^", Aggressive()).at(0))["trigger"]["resource-type"],
                "host table: the types of a plain block");
            // Routed rules: the scheme and host become "summit-h:" and the host's hash; the rest of the rule is the same.
            auto routedRule = [&](std::string_view host) -> json {
                for (const auto& rule : rules)
                    if (rule["trigger"]["url-filter"].get<std::string>().rfind("^summit-h:" + hex(host), 0) == 0) return rule;
                return json::object();
            };
            const std::string h = "summit-h:";
            const json path = routedRule("path.example"), typed = routedRule("typed.example"), ok = routedRule("ok.ads.example");
            Expect(Matches(path, h + hex("path.example") + "/x/1") && !Matches(path, h + hex("path.example") + "/y")
                    && !Matches(path, h + hex("typed.example") + "/x/1"),
                "host table: a routed path rule " + path.dump());
            Expect(Matches(typed, h + hex("typed.example") + "/a.js") && Matches(typed, h + hex("typed.example") + ":8080/")
                    && typed["trigger"]["resource-type"] == json::array({ "script" }),
                "host table: a routed typed rule " + typed.dump());
            Expect(ok["action"]["type"] == "ignore-previous-rules", "host table: a routed exception " + ok.dump());
            Expect(routedRule("vip.example")["action"]["type"] == "block" && routedRule("site.example")["trigger"].contains("if-domain")
                    && routedRule("first.example")["trigger"]["load-type"] == json::array({ "first-party" }),
                "host table: routed rules keep their options");
            const std::string dump = rules.dump();
            Expect(dump.find("prefix\\\\.example") != std::string::npos, "host table: ||host without an end stays a rule");
            Expect(dump.find("third\\\\.example") == std::string::npos && dump.find("path\\\\.example") == std::string::npos,
                "host table: tabled and routed hosts are not in address filters");
            Expect(rules.size() == 3 + 7 && table.NetworkRules() == rules.size() + 2, "host table: rule count " + std::to_string(rules.size()));
            Expect(table.stats.blocks == 8 && table.stats.duplicates == 1, "host table: blocks and duplicates counted " + std::to_string(table.stats.blocks) + " " + std::to_string(table.stats.duplicates));
            // Later parts: the routed hosts alone.
            std::string twoParts = hosts;
            for (int i = 0; i < 6; ++i) twoParts += "||more" + std::to_string(i) + ".example/ad\n";
            Options split = Aggressive();
            split.partBlocks = 5;
            split.hostTable = true;
            const Converted parted = Convert({ twoParts }, split);
            Expect(parted.network.size() == 3 && json::parse(parted.network[1].json).at(0)["action"]["notification"].get<std::string>().rfind("summit:hosts:||", 0) == 0
                    && parted.network[1].hosts == 0,
                "host table: later parts carry the routed hosts");
            Expect(ConvertRule("||ads.example^", Aggressive()).size() == 1, "ConvertRule shows the rule, not a table");
        }
        // Rules that hold a word of the address whole, routed by their longest uncommon one: "~t:", its hash
        // and ':' before the address. The others stay as they were.
        {
            const std::string lines = "/ads/banner.gif\n||cdn-ads.*/vast^\n@@/ads/banner.gif$domain=ok.example\n/api/v\n/banner[0-9]+x/\n"
                                      "adstrack.\n||plain.example/x\n";
            const Converted words = Convert({ lines }, WithHostTable(Aggressive()));
            const json rules = json::parse(words.network.at(0).json);
            CheckList(words.network[0], "word table");
            auto hex = [](std::string_view word) { return HostTableHex(HostTableHash(word)); };
            auto filterOf = [&](size_t index) { return rules.at(index)["trigger"]["url-filter"].get<std::string>(); };
            auto ruleFor = [&](std::string_view head) -> json {
                for (const auto& rule : rules)
                    if (rule["trigger"]["url-filter"].get<std::string>().rfind(head, 0) == 0) return rule;
                return json::object();
            };
            std::vector<std::string> table { hex("banner"), hex("vast") };
            std::sort(table.begin(), table.end());
            const std::string notification = rules.at(0)["action"]["notification"];
            Expect(notification == "summit:hosts:||" + hex("plain.example") + "|" + table[0] + table[1], "word table: the words " + notification);
            const std::string banner = "~t:" + hex("banner") + ":", vast = "~t:" + hex("vast") + ":";
            const json block = ruleFor("^" + banner), video = ruleFor("^" + vast);
            Expect(block["action"]["type"] == "block" && Matches(block, banner + "https://a.example/ads/banner.gif")
                    && !Matches(block, banner + "https://a.example/ads/bannerx.gif") && !Matches(block, "https://a.example/ads/banner.gif"),
                "word table: an unanchored rule " + block.dump());
            Expect(Matches(video, vast + "https://cdn-ads.example.com/vast?x=1") && Matches(video, vast + "https://www.cdn-ads.example.com/vast")
                    && !Matches(video, vast + "https://cdn-ads.example.com/vastly") && !Matches(video, vast + "https://x.example/cdn-ads.a/vast"),
                "word table: a host-anchored rule and its alternative " + video.dump());
            bool exception = false;
            for (const auto& rule : rules)
                exception = exception || (rule["action"]["type"] == "ignore-previous-rules" && rule["trigger"]["url-filter"].get<std::string>().rfind("^" + banner, 0) == 0
                    && rule["trigger"].contains("if-domain"));
            Expect(exception, "word table: an exception is routed with its options");
            const std::string dump = rules.dump();
            Expect(dump.find("\"url-filter\":\"/api/v\"") != std::string::npos, "word table: a rule with common words alone stays " + dump);
            Expect(dump.find("\"url-filter\":\"/banner[0-9]+x/\"") != std::string::npos || dump.find("banner[0-9]+x") != std::string::npos,
                "word table: a regular expression stays");
            Expect(dump.find("\"url-filter\":\"adstrack\\\\.\"") != std::string::npos, "word table: a word without a bound on each side stays " + dump);
            Expect(ruleFor("^summit-h:" + hex("plain.example"))["action"]["type"] == "block", "word table: host routing comes first");
            (void)filterOf;
            Options off = WithHostTable(Aggressive());
            off.tokenTable = false;
            Expect(Convert({ lines }, off).network.at(0).json.find("~t:") == std::string::npos, "word table: off with tokenTable false");
        }
        Expect(Convert({ list }, Standard()).hiding.json.find("css-display-none\",\"selector\":\".ad\"") == std::string::npos,
            "the hiding list has no class rule by rule alone");
        // WebKit ends the browser for 65 535 rules of one list that match
        // every address (#970): the sites of the later ones are the filter.
        {
            std::string many = "@@||calm.example^$elemhide\n";
            for (int i = 0; i < 70000; ++i) many += "s" + std::to_string(i) + ".example,t.example##.x" + std::to_string(i) + "\n";
            const auto count = [](const Converted& converted) {
                size_t everywhere = 0, routed = 0;
                for (const auto& rule : json::parse(converted.hiding.json)) {
                    const std::string filter = rule["trigger"]["url-filter"];
                    if (rule["action"]["type"] == "css-display-none") ++(filter == ".*" ? everywhere : routed);
                }
                return std::make_pair(everywhere, routed);
            };
            const Converted large = Convert({ many }, WithHostTable(Standard()));
            const auto [everywhere, routed] = count(large);
            Expect(everywhere <= 65000 && routed > 5000 && everywhere + routed == 70000 && !large.stats.unsupportedKinds.count("too-many"),
                "70 000 hiding rules: " + std::to_string(everywhere) + " everywhere, " + std::to_string(routed) + " by site");
            const json rules = json::parse(large.hiding.json);
            Expect(rules.back()["action"]["type"] == "ignore-previous-rules", "the exceptions stay last");
            const json& last = rules.at(rules.size() - 2);
            Expect(last["action"]["selector"] == ".x69999" && std::string(last["trigger"]["url-filter"]).rfind("^summit-h:", 0) == 0
                    && last["trigger"]["url-filter-alternatives"].size() == 1 && !last["trigger"].contains("if-domain") && last["trigger"]["resource-type"] == json::array({ "document" }),
                "a later rule goes by its sites " + last.dump());
            // Without the table (or for generic rules) what is too many is left out, never an exception.
            Options noTable = Standard();
            noTable.hostTable = false;
            const Converted capped = Convert({ many }, noTable);
            Expect(count(capped).first <= 65000 && capped.stats.unsupportedKinds.at("too-many") > 4000
                    && json::parse(capped.hiding.json).back()["action"]["type"] == "ignore-previous-rules",
                "without the table some are left out");
            // One site with that many rules of its own.
            std::string oneSite;
            for (int i = 0; i < 150000; ++i) oneSite += "t.example##.x" + std::to_string(i) + "\n";
            const auto [siteEverywhere, siteRouted] = count(Convert({ oneSite }, WithHostTable(Standard())));
            Expect(siteEverywhere <= 65000 && siteRouted <= 65000 && siteRouted > 30000,
                "150 000 for one site: " + std::to_string(siteEverywhere) + " everywhere, " + std::to_string(siteRouted) + " by site");
        }
        // Lists whose point is generic hiding (cookie notices): class and
        // id selectors looked up and always hidden, at every level; the
        // others by rule.
        Options cookies = WithResources();
        cookies.genericHiding = true;
        const Converted notices = Convert({ "##.cookie-banner\n##div[id^=\"consent\"]\n##body:style(overflow: auto !important)\n" }, cookies);
        Expect(notices.hiding.json.find("css-display-none\",\"selector\":\".cookie-banner\"") == std::string::npos
                && notices.hiding.json.find("css-display-none\",\"selector\":\"div[id^=\\\"consent\\\"]\"") != std::string::npos
                && notices.hiding.json.find("\"summit:generic-always\"") != std::string::npos
                && notices.hiding.json.find("\"summit:generic\"") == std::string::npos && notices.aggressive.json.empty(),
            "cookie notices: " + notices.hiding.json);
        Expect(GenericMap(notices) == ".cookie-banner\x1f.cookie-banner\x1f", "cookie notice map " + GenericMap(notices));
        const auto main = Convert({ SummitRules(GroupPrefix(Group::Main)) }, Standard());
        bool pulseHidden = false;
        for (const auto& rule : json::parse(main.hiding.json)) {
            if (rule["action"].value("selector", "") == ".pulse-ad")
                pulseHidden = rule["action"]["type"] == "css-display-none" && rule["trigger"]["if-domain"] == json::array({ "*pulsetasmania.com.au" });
        }
        Expect(pulseHidden, "Pulse ad containers hidden only on the publisher's site");
        for (auto options : { Standard(), Aggressive() }) {
            const auto converted = Convert({ SummitRules(GroupPrefix(Group::Main)) }, WithHostTable(WithResources(options)));
            bool found = false;
            for (const auto& rule : json::parse(converted.hiding.json)) {
                if (rule["action"].value("notification", "") == std::string("summit:js:\x1eset-constant.js\x1f" "Object.prototype.hasAd\x1f" "false"))
                    found = rule["trigger"]["url-filter"] == "^summit-h:" + HostTableHex(HostTableHash("www.nytimes.com")) + "[/:]";
            }
            Expect(found, "New York Times hasAd trap routed to www.nytimes.com (#562)");
        }
        // Summit's own cookie notice rules: a hidden Fides notice leaves no scroll lock.
        Expect(SummitRules(GroupPrefix(Group::Annoyances)).empty(), "no own rules for annoyances");
        const Converted own = Convert({ "##.cookie-banner\n", SummitRules(GroupPrefix(Group::CookieNotices)) }, cookies);
        Expect(own.hiding.json.find("summit:css:") != std::string::npos
                && own.hiding.json.find("body.fides-no-scroll") != std::string::npos
                && own.hiding.json.find("overflow-y: auto !important") != std::string::npos
                && own.stats.styles == 1,
            "Fides scroll lock undone: " + own.hiding.json);
        // The main lists' page exceptions apply to the other groups too.
        const std::string exceptions = PageExceptions("||ads.example^\n@@||bench.example^$generichide\n@@||a.example/x.js$script\n"
            "@@||b.example^$document\n@@||c.example^$elemhide,domain=d.example\n@@||e.example^$ghide,badfilter\n"
            "example.com#@#.ad\n@@/doc$/\n  @@||f.example^$genericblock  \n");
        Expect(exceptions == "@@||bench.example^$generichide\n@@||b.example^$document\n@@||c.example^$elemhide,domain=d.example\n"
            "@@||e.example^$ghide,badfilter\n@@||f.example^$genericblock\n", "page exceptions: " + exceptions);
        const Converted excepted = Convert({ "##.cookie-banner\n##div[id^=\"consent\"]\n", PageExceptions("@@||bench.example^$generichide\n") }, cookies);
        const size_t always = excepted.hiding.json.find("\"summit:generic-always\"");
        const size_t cancel = excepted.hiding.json.find("\"if-domain\":[\"*bench.example\"]},\"action\":{\"type\":\"ignore-previous-rules\"");
        Expect(always != std::string::npos && cancel != std::string::npos && cancel > always,
            "the main lists' $generichide cancels the cookie notice lookup: " + excepted.hiding.json);
    }
    // Downloads that are not filter lists, and the cache key.
    {
        std::string list = "[Adblock Plus 2.0]\n! Title: Test\n";
        for (int i = 0; i < 300; ++i) list += "||ads" + std::to_string(i) + ".example^\n";
        Expect(LooksLikeFilterList(list), "a filter list");
        Expect(!LooksLikeFilterList("<html><body>Sign in to the Wi-Fi</body></html>" + std::string(2000, ' ')), "a portal page");
        Expect(!LooksLikeFilterList(list.substr(0, 600)), "a truncated list");
        const std::string a = ConversionKey({ list });
        Expect(a.size() == 64 && a == ConversionKey({ list }), "key is stable");
        Expect(a != ConversionKey({ list + "||x.example^\n" }) && a != ConversionKey({ "summit", list }), "key changes");
        Expect(LooksLikeFilterList("||ads.example^\n##.ad\n", true), "a small list of one's own");
        Expect(!LooksLikeFilterList("<!DOCTYPE html><html>", true), "not an HTML page");
    }
    // The catalogue.
    {
        const auto defaults = DefaultLists();
        Expect(defaults.size() >= 8 && defaults[0].name == "easylist", "default lists");
        for (const auto& list : defaults)
            Expect(list.bundled && !list.licence.empty() && !list.urls.empty(), "default list " + list.name + " is bundled with a licence");
        Expect(FindList("ublock-unbreak") && FindList("ublock-unbreak")->trusted && !FindList("easylist")->trusted, "trusted lists");
        Expect(FindList("easylist-cookies") && GroupOf(FindList("easylist-cookies")->category) == Group::CookieNotices, "cookie list group");
        Expect(GroupOf(Category::Chat) == Group::Annoyances && GroupOf(Category::Regional) == Group::Main, "groups");
        const auto german = RegionalListsFor("de-AT");
        Expect(german.size() == 1 && german[0]->name == "easylist-germany", "regional list for German");
        Expect(RegionalListsFor("en-US").empty() && RegionalListsFor("").empty(), "no regional list for English");
        Expect(ListsForSwitch("chat").size() == 1 && ListsForSwitch("notices").size() >= 2 && ListsForSwitch("x").empty(), "switch lists");
        Expect(CustomListName("https://example.com/list.txt") == CustomListName(" https://example.com/list.txt ")
                && CustomListName("https://example.com/list.txt") != CustomListName("https://example.com/other.txt")
                && CustomListName("https://example.com/list.txt").rfind("custom-", 0) == 0,
            "custom list names");
        std::set<std::string> names;
        for (const auto& list : Catalogue())
            Expect(names.insert(list.name).second, "unique list name " + list.name);
    }
    // Scriptlets, procedural filters, style changes, stand-ins, $csp (#321).
    {
        Expect(TestResources().scriptlets.size() == 4 && TestResources().scriptletAliases.size() == 5 && TestResources().redirects.size() == 4
                && TestResources().ScriptletName("set") == "set-constant.js" && TestResources().RedirectName("noopjs") == "noop.js",
            "resources parsed");
        const auto rules = ConvertRule("example.com,~sub.example.com,google.*##+js(set, ads.enabled, false)", WithResources());
        Expect(rules.size() == 1, "one scriptlet rule");
        if (rules.size() == 1) {
            const json rule = json::parse(rules[0]);
            Expect(rule["action"]["type"] == "notify", "scriptlet notify");
            Expect(rule["action"]["notification"] == std::string("summit:js:sub.example.com\x1eset-constant.js\x1f" "ads.enabled\x1f" "false"),
                "scriptlet payload " + rule.dump());
            Expect(Matches(rule, "https://www.example.com/watch") && Matches(rule, "https://google.de/") && !Matches(rule, "https://notexample.com/"),
                "scriptlet sites " + rule.dump());
            Expect(rule["trigger"]["resource-type"] == json::array({ "document" }), "on document loads");
        }
        // The library rides in the hiding list, first, with what the rules use.
        const Converted converted = Convert({ "example.com##+js(set-constant, a, 1)\n" }, WithResources());
        const json hiding = json::parse(converted.hiding.json);
        const std::string library = hiding.at(0)["action"]["notification"];
        Expect(library.rfind("summit:library:", 0) == 0, "library first");
        const json payload = json::parse(library.substr(15));
        Expect(payload["scriptlets"].contains("set-constant.js") && payload["scriptlets"].contains("safe-self.fn")
                && !payload["scriptlets"].contains("trusted-set-constant.js") && payload["prelude"] == "const scriptletGlobals = {};"
                && payload["procedural"] == "",
            "library " + payload.dump());
        // With the host table, the sites of injections and of rules for
        // site entities are routed through the hiding list's own table,
        // second after the library; an entity ("shop.*") as its name and
        // ".*".
        {
            const Converted routed = Convert({ "example.com,news.example.org,shop.*##+js(set-constant, a, 1)\n~sub.example.net,example.net##+js(set, b, 2)\nshop.*##.banner\n" },
                WithHostTable(WithResources()));
            const json rules = json::parse(routed.hiding.json);
            const auto hex = [](std::string_view host) { return HostTableHex(HostTableHash(host)); };
            Expect(rules.size() == 5 && rules.at(0)["action"]["notification"].get<std::string>().rfind("summit:library:", 0) == 0
                    && rules.at(1)["trigger"] == json({ { "url-filter", "^summit-hosts:table$" } }),
                "routed: library, then the table " + routed.hiding.json.substr(0, 200));
            if (rules.size() == 5) {
                std::vector<std::string> hashes = { hex("example.com"), hex("example.net"), hex("news.example.org"), hex("shop.*") };
                std::sort(hashes.begin(), hashes.end());
                Expect(rules.at(1)["action"]["notification"] == "summit:hosts:||" + hashes[0] + hashes[1] + hashes[2] + hashes[3], "routed table " + rules.at(1).dump());
                const json entity = rules.at(2), first = rules.at(3), second = rules.at(4);
                Expect(entity["trigger"]["url-filter"] == "^summit-h:" + hex("shop.*") + "[/:]" && entity["action"]["selector"] == ".banner",
                    "routed entity rule " + entity.dump());
                Expect(first["trigger"]["url-filter"] == "^summit-h:" + hex("example.com") + "[/:]"
                        && first["trigger"]["url-filter-alternatives"] == json::array({ "^summit-h:" + hex("news.example.org") + "[/:]",
                            "^summit-h:" + hex("shop.*") + "[/:]" })
                        && first["trigger"]["resource-type"] == json::array({ "document" }),
                    "routed sites " + first.dump());
                Expect(Matches(first, "summit-h:" + hex("example.com") + "/watch") && Matches(first, "summit-h:" + hex("example.com") + ":8080/")
                        && !Matches(first, "https://example.com/"),
                    "routed addresses " + first.dump());
                Expect(second["action"]["notification"] == std::string("summit:js:sub.example.net\x1eset-constant.js\x1f" "b\x1f" "2"),
                    "an exclusion stays in the payload " + second.dump());
            }
            const Converted plain = Convert({ "example.com##+js(set-constant, a, 1)\n" }, [] { Options o = WithResources(); o.hostTable = false; return o; }());
            Expect(plain.hiding.json.find("summit-h:") == std::string::npos && plain.hiding.json.find("summit:hosts:") == std::string::npos,
                "no routing without the host table");
        }
        // Arguments: quotes, escaped commas.
        const json quoted = One("example.com##+js(set, 'a, b', \"c\\\"d\", e\\,f)", WithResources());
        Expect(quoted["action"]["notification"] == std::string("summit:js:\x1eset-constant.js\x1f" "a, b\x1f" "c\"d\x1f" "e,f"), "arguments " + quoted.dump());
        // Trusted scriptlets only from trusted lists; generic ones never.
        ExpectNone("example.com##+js(trusted-set, a, 1)", WithResources());
        Expect(WhyNotApplied("example.com##+js(trusted-set, a, 1)", WithResources()).find("own lists") != std::string::npos, "why: trusted");
        Expect(ConvertRule("example.com##+js(trusted-set, a, 1)", WithResources(), true).size() == 1, "trusted list");
        ExpectNone("##+js(set, a, 1)", WithResources());
        ExpectNone("example.com##+js(nonexistent, a)", WithResources());
        // Exceptions: one call, every call on a site, every site.
        {
            const std::string list = "example.com,example.org##+js(set, a, 1)\nexample.org#@#+js(set, a, 1)\n"
                                     "example.com,example.net##+js(set, b, 2)\nexample.net#@#+js()\n"
                                     "example.com##+js(set, c, 3)\n#@#+js(set, c, 3)\n";
            const std::string text = Convert({ list }, WithResources()).hiding.json;
            Expect(text.find("summit:js:example.org\\u001eset-constant.js\\u001fa") != std::string::npos, "exception for one site: " + text);
            Expect(text.find("summit:js:example.net\\u001eset-constant.js\\u001fb") != std::string::npos, "#@#+js() for a site: " + text);
            Expect(text.find("\\u001fc\\u001f3") == std::string::npos, "#@#+js(...) everywhere: " + text);
        }
        // Procedural filters and :style().
        const json procedural = One("example.com##div.post:has-text(/promoted/i):upward(2)", WithResources());
        Expect(procedural["action"]["notification"] == std::string("summit:proc:\x1e" "div.post:has-text(/promoted/i):upward(2)"), "procedural " + procedural.dump());
        Expect(One("example.com#?#.ad:-abp-has(.x)", WithResources())["action"]["notification"] == std::string("summit:proc:\x1e.ad:-abp-has(.x)"), "#?#");
        // :has() in :has() and :scope in :has() are not CSS (uBlock Origin's
        // procedural-cosmetic-filters.html #a4, #a20); a plain :has() is.
        Expect(One("example.com#?#.x:has(~ a:has(b))", WithResources())["action"]["notification"] == std::string("summit:proc:\x1e.x:has(~ a:has(b))"), "nested :has");
        Expect(One("example.com#?#.x:has(:scope + a > b)", WithResources())["action"]["notification"] == std::string("summit:proc:\x1e.x:has(:scope + a > b)"), ":scope in :has");
        Expect(One("example.com#?#.x:has(+ a > b)", WithResources())["action"]["type"] == "css-display-none", "plain :has");
        const json style = One("example.com##body:style(overflow: auto !important)", WithResources());
        Expect(style["action"]["notification"] == std::string("summit:css:\x1e" "body\x1f" "overflow: auto !important"), "style " + style.dump());
        ExpectNone("example.com##body:style(background: url(https://x))", WithResources());
        Expect(Convert({ "example.com##.ad:has-text(x)\nexample.com#@#.ad:has-text(x)\n" }, WithResources()).hiding.json.find("summit:proc") == std::string::npos,
            "procedural exception");
        // A generic procedural filter only at Aggressive.
        const Converted genericProcedural = Convert({ "##.ad:has-text(Sponsored)\n" }, WithResources());
        Expect(genericProcedural.hiding.json.find("summit:proc") == std::string::npos && genericProcedural.aggressive.json.find("summit:proc") != std::string::npos
                && genericProcedural.aggressive.json.find("summit:library:") != std::string::npos,
            "generic procedural in the aggressive list");
        // Stand-ins.
        const json redirect = One("||example.com/gtm.js$script,redirect=googletagmanager_gtm.js", WithResources());
        Expect(redirect["action"]["type"] == "redirect" && redirect["action"]["redirect"]["url"] == "data:text/javascript;base64,Ow==", "redirect " + redirect.dump());
        const json noop = One("||example.com/ads.js$redirect-rule=noopjs:5", WithResources());
        Expect(noop["action"]["redirect"]["url"] == "data:text/javascript;base64,KGZ1bmN0aW9uKCkge30pKCk7#summit-redirect-rule", "redirect-rule " + noop.dump());
        Expect(noop["trigger"]["resource-type"] == json::array({ "script" }), "types of the stand-in");
        const auto empty = ConvertRule("||example.com/x$xhr,script,redirect=empty", WithResources());
        Expect(empty.size() == 2, "an empty stand-in per type");
        ExpectNone("||example.com/x$redirect=nonexistent", WithResources());
        ExpectNone("||example.com/ima.js$script,redirect=google-ima3-dai", WithResources());
        {
            const auto rules = ConvertRule("@@||example.com/gtm.js$script,redirect-rule,domain=x.example", WithResources());
            Expect(rules.size() == 2 && json::parse(rules[0])["action"]["type"] == "ignore-previous-rules" && json::parse(rules[1])["action"]["type"] == "block",
                "no stand-in: blocked plainly");
        }
        // $csp.
        const json csp = One("||example.com^$csp=script-src 'self'");
        Expect(csp["action"]["type"] == "modify-headers" && csp["trigger"]["resource-type"] == json::array({ "document" }), "csp " + csp.dump());
        Expect(csp["action"]["response-headers"][0]["value"] == "script-src 'self'", "csp value");
        ExpectNone("||example.com^$csp=report-uri https://x");
        Expect(One("@@||example.com^$csp")["action"]["type"] == "ignore-previous-rules", "csp exception");
    }
    // Which list blocked a host, and which rule blocked an address (#319).
    {
        HostIndex index;
        index.Build({ { "easylist", "||ads.example^\n||cdn.example/ads/\n||thirdparty.example^$third-party\n" },
            { "easyprivacy", "||tracker.example^\n||ads.example^\n0.0.0.0 hosts.example\n" } });
        Expect(index.ListFor("a.ads.example") == "easylist" && index.ListFor("tracker.example") == "easyprivacy", "host index");
        Expect(index.ListFor("thirdparty.example") == "easylist" && index.ListFor("hosts.example") == "easyprivacy", "options and hosts files");
        Expect(index.ListFor("cdn.example").empty() && index.ListFor("example").empty(), "paths are not hosts");
        Expect(index.ListFor("ads.example", [](const std::string& name) { return name == "easyprivacy"; }) == "easyprivacy", "host index by group");
        HostIndex bad;
        bad.Build({ { "unbreak", "||cdn.cookielaw.org^$badfilter\n" }, { "cookies", "||cookielaw.org^\n" } });
        Expect(bad.ListFor("cdn.cookielaw.org") == "cookies", "badfilter is not a block");
        Expect(MatchingRule("! c\n/banner/*/img^\n||ads.example^$script\n", "https://x.ads.example/a.js") == "||ads.example^$script", "matching rule");
        Expect(MatchingRule("/banner/*/img^\n", "https://x.com/banner/a/img?x") == "/banner/*/img^", "matching wildcard");
        Expect(MatchingRule("||ads.example^\n", "https://notads.example/").empty(), "no match");
        const auto blocked = BlockedHosts({ "||a.example^\n||b.example^$3p\n||c.example^$domain=x.com\n||d.example/path\n@@||b.example^\n0.0.0.0 e.example\n||A.example^\n||f.example^\n||f.example^$badfilter\n" });
        Expect(blocked == std::vector<std::string>({ "a.example", "e.example" }), "blocked hosts");
    }
    {
        // Preserve both bytes of the list number and all entries for
        // a host in conversion order, including the exception sentinel.
        std::vector<std::pair<std::string, std::string_view>> lists(258);
        lists[1] = { "first", "||one.example^$doc\n||ONE.example^$doc\n||two.example^$doc\n" };
        lists[256] = { "later", "||one.example^$doc\n||three.example^$doc\n||four.example^$doc\n" };
        lists[257] = { "exceptions", "@@||two.example^$doc\n@@||three.example^$doc\n" };
        HostIndex index;
        index.Build(lists);
        Expect(index.size() == 5 && index.ListFor("sub.one.example") == "first", "host digest and list order");
        Expect(index.ListFor("one.example", [](const auto& name) { return name != "first"; }) == "later",
            "later list number above 255");
        DocumentBlocks pages;
        pages.Build(lists);
        Expect(pages.Hosts() == 7 && pages.ListFor("https://one.example/") == "first"
            && pages.ListFor("https://sub.four.example/path") == "later", "page list order");
        Expect(pages.ListFor("https://sub.two.example/").empty() && pages.ListFor("https://three.example/").empty(),
            "page exceptions override both list numbers");

        std::string text = "||münchen.example^$all\n";
        for (char delimiter : std::string_view("/$*:|?"))
            text += std::string("||example.test") + delimiter + "other^\n";
        index.Build({ { "new", text } });
        Expect(index.size() == 1 && index.ListFor("münchen.example") == "new" && index.ListFor("one.example").empty(),
            "host separators, high bytes and rebuilding");
        Expect(BlockedHosts({ text }) == std::vector<std::string>({ "münchen.example" }), "whole-host separators");
        pages.Build({ { "price", "||shop.example/prices/$usd/*^$doc\n" } });
        Expect(pages.ListFor("https://shop.example/prices/$usd/day/") == "price"
            && pages.ListFor("https://shop.example/prices/usd/day/").empty(), "dollar in pattern before options");
    }
    // Web fonts (#639): Summit's own rules, content rules for fonts only.
    {
        Expect(FontRules("allow", { }).find('$') == std::string::npos, "fonts allowed: no rules");
        const json third = One("|http$font,third-party");
        Expect(third["trigger"]["resource-type"] == json::array({ "font" }) && third["trigger"]["load-type"] == json::array({ "third-party" })
                && third["action"]["type"] == "block", "third-party fonts " + third.dump());
        const std::string rules = FontRules("allow", { { "news.example", "third-party" }, { "ok.example", "allow" }, { "bad|x", "third-party" } });
        Expect(rules.find("|http$font,third-party,domain=news.example\n") != std::string::npos && rules.find("ok.example") == std::string::npos
                && rules.find("bad") == std::string::npos, "fonts per site: " + rules);
        const json site = One("|http$font,third-party,domain=news.example");
        Expect(site["trigger"]["if-domain"] == json::array({ "*news.example" }) && site["trigger"]["load-type"] == json::array({ "third-party" }),
            "a site's fonts " + site.dump());
        const std::string global = FontRules("third-party", { { "a.example", "allow" }, { "b.example", "third-party" } });
        Expect(global.find("|http$font,third-party\n") != std::string::npos && global.find("@@|http$font,domain=a.example\n") != std::string::npos
                && global.find("b.example") == std::string::npos, "fonts by default: " + global);
        Expect(One("@@|http$font,domain=a.example")["action"]["type"] == "ignore-previous-rules", "a site allowed");
    }
    // Pages the lists block whole (#636): $document, $doc and $all rules,
    // their exceptions, and rules with conditions left out.
    {
        DocumentBlocks pages;
        pages.Build({ { "badware", "! comment\n||bad.example^$doc\n||all.example^$all\n||script.example^$script\n"
                                   "||sites.example/*.shtml$doc\n/tds/ae?tds_campaign=$doc\n||cond.example^$doc,domain=x.com\n"
                                   ".com/c/*?s1=$doc,to=com\n||path.example/files/evil.exe^$all\n||pop.example^$doc,popup\n"
                                   "||Upper.Example^$document\n||excepted.example^$doc\nbad.example##.ad\n/regex[0-9]/$doc\n" },
            { "urlhaus", "||bad.example^$all\n||only.example^$all\n" },
            { "my-filters", "@@||excepted.example^$document\n@@||sites.example/ok.shtml$doc\n" } });
        Expect(pages.ListFor("https://bad.example/") == "badware" && pages.ListFor("http://www.bad.example/a?b") == "badware",
            "document host and subdomain");
        Expect(pages.ListFor("https://notbad.example/").empty() && pages.ListFor("https://example/").empty(), "other hosts");
        Expect(pages.ListFor("https://all.example/x") == "badware" && pages.ListFor("https://only.example/") == "urlhaus", "$all");
        Expect(pages.ListFor("https://script.example/").empty() && pages.ListFor("https://cond.example/").empty()
                && pages.ListFor("https://a.com/c/x?s1=1").empty(), "types and conditions are not pages");
        Expect(pages.ListFor("https://sites.example/a.shtml") == "badware" && pages.ListFor("https://sites.example/a.html").empty(),
            "anchored pattern");
        Expect(pages.ListFor("https://ads.test/tds/ae?tds_campaign=5") == "badware", "free pattern");
        Expect(pages.ListFor("https://path.example/files/evil.exe") == "badware" && pages.ListFor("https://path.example/").empty(),
            "a URL's own rule");
        Expect(pages.ListFor("https://pop.example/") == "badware" && pages.ListFor("https://upper.example/") == "badware", "options and case");
        Expect(pages.ListFor("https://excepted.example/").empty() && pages.ListFor("https://sites.example/ok.shtml").empty(),
            "exceptions win");
        Expect(pages.ListFor("https://regex1.example/").empty() && pages.ListFor("not a url").empty(), "no regular expressions");
        Expect(pages.Hosts() == 8 && pages.Patterns() == 4, "counts " + std::to_string(pages.Hosts()) + " " + std::to_string(pages.Patterns()));
        // Overlapping lists, a mixed-case path key, and exceptions in
        // both the host index and the unanchored patterns.
        DocumentBlocks mixed;
        mixed.Build({ { "first", "||CDN.example/Foo/one^$doc\n/loose-path^$doc\n" },
            { "second", "||cdn.example/foo/*$doc\n||cdn.example/bar/*$doc\n" },
            { "allowed", "@@||cdn.example/foo/safe^$doc\n@@/bar/free^$doc\n" } });
        Expect(mixed.Patterns() == 6 && !mixed.Hosts(), "all anchored and free patterns counted");
        Expect(mixed.ListFor("https://sub.cdn.example/FOO/one?x") == "first", "earliest overlapping path on a subdomain");
        Expect(mixed.ListFor("https://cdn.example/foo/two") == "second", "same path key, later match");
        Expect(mixed.ListFor("https://cdn.example/foo/safe").empty()
                && mixed.ListFor("https://cdn.example/bar/free").empty(), "both kinds of exception override a path");
        Expect(mixed.ListFor("https://other.test/loose-path") == "first"
                && mixed.ListFor("https://other.test/foo/one").empty(), "only unanchored patterns apply elsewhere");
        mixed.Build({ { "new", "||new.example^$doc\n" } });
        Expect(!mixed.Patterns() && mixed.Hosts() == 1 && mixed.ListFor("https://cdn.example/foo/one").empty()
                && mixed.ListFor("https://other.test/loose-path").empty(), "rebuild replaces both groups");
        // The longest literal can be near the end of a 16-bit pattern,
        // well beyond 64 KiB from the start of the index's text.
        DocumentBlocks offsets;
        const auto padding = std::string(65525, '*');
        offsets.Build({ { "first", "||prefix.example/path^$doc\n" + padding + "LongTail^$doc\n" },
            { "second", "||late.example/*LongTail^$doc\n@@/safe/*LongTail^$doc\n" } });
        Expect(offsets.ListFor("https://late.example/a/longtail") == "first", "late literal and list priority");
        Expect(offsets.ListFor("https://late.example/safe/longtail").empty(), "free exception wins over both rules");
        Expect(offsets.ListFor("https://late.example/a/longer").empty(), "late literal must match");
        // Lookup cost: a list the size of the malware URL list (some 230,000
        // addresses) and the badware list's hosts and patterns.
        std::string big, hosts;
        for (int i = 0; i < 230000; ++i) big += "||h" + std::to_string(i % 40000) + ".example/p" + std::to_string(i) + "^$all\n";
        for (int i = 0; i < 3300; ++i) hosts += "||bad" + std::to_string(i) + ".example^$doc\n";
        for (int i = 0; i < 150; ++i) hosts += "/c" + std::to_string(i) + "/*?id=*&z=$doc\n";
        DocumentBlocks large;
        const auto built = std::chrono::steady_clock::now();
        large.Build({ { "badware", hosts }, { "urlhaus", big } });
        const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - built).count();
        const auto started = std::chrono::steady_clock::now();
        size_t hits = 0;
        constexpr int kLookups = 20000;
        for (int i = 0; i < kLookups; ++i) {
            const std::string url = "https://www.site" + std::to_string(i) + ".example/articles/2026/12/a-long-article-name?utm=1&id=" + std::to_string(i);
            hits += !large.ListFor(url).empty();
        }
        hits += !large.ListFor("https://h5.example/p5").empty() + !large.ListFor("https://bad7.example/").empty();
        const double micros = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count() / kLookups;
        std::fprintf(stderr, "document blocks: %zu hosts, %zu patterns, built in %.0f ms, %.2f us a lookup\n", large.Hosts(), large.Patterns(),
            buildMs, micros);
        Expect(hits == 2, "large index hits");
#if defined(__SANITIZE_ADDRESS__)
        constexpr double kSlow = 1000; // the sanitizers, on a shared machine
#else
        constexpr double kSlow = 50;
#endif
        Expect(micros < kSlow, "lookup in microseconds");
    }
    // Differential updates.
    {
        const std::string text = "! Title: T\n! Diff-Path: ../patches/2026.12.1.644.patch#t\n||a.example^\n||b.example^\n||c.example^";
        const std::string expected = "! Title: T\n! Diff-Path: ../patches/2026.12.1.900.patch#t\n||a.example^\n||c.example^\n||d.example^";
        std::string patch = "diff name:other lines:1 checksum:0000000000\nd1 1\n"
                            "diff name:t lines:6 checksum:CHECKSUM\nd2 1\na2 1\n! Diff-Path: ../patches/2026.12.1.900.patch#t\nd4 1\na5 1\n||d.example^\n";
        Expect(!ApplyDiffPatch(text, patch, "t"), "a short checksum fails");
        std::string withChecksum = patch;
        withChecksum.replace(withChecksum.find("CHECKSUM"), 8, "4f0a3e3a1f");
        const auto wrong = ApplyDiffPatch(text, withChecksum, "t");
        Expect(!wrong, "a wrong checksum fails");
        Expect(!ApplyDiffPatch(text, patch, "missing"), "no part for the list");
        Expect(DiffPatchTime("../patches/2026.12.1.644.patch#t", 60) == 1796083200 + 644 * 60 + 60, "patch time "
            + std::to_string(DiffPatchTime("../patches/2026.12.1.644.patch#t", 60)));
        Expect(DiffPatchTime("x.patch", 0) == 0, "no time");
        Expect(ResolveURL("https://ublockorigin.github.io/uAssetsCDN/filters/filters.min.txt", "../patches/2026.12.1.644.patch#ublock-filters")
                == "https://ublockorigin.github.io/uAssetsCDN/patches/2026.12.1.644.patch",
            "resolve " + ResolveURL("https://ublockorigin.github.io/uAssetsCDN/filters/filters.min.txt", "../patches/2026.12.1.644.patch#x"));
        Expect(ResolveURL("https://x.example/a/b.txt", "/c.patch") == "https://x.example/c.patch", "absolute path");
        // The right checksum: the SHA-1 of the expected text (EVP below).
        withChecksum = patch;
        withChecksum.replace(withChecksum.find("CHECKSUM"), 8, Sha1Hex(expected).substr(0, 10));
        const auto patched = ApplyDiffPatch(text, withChecksum, "t");
        Expect(patched && *patched == expected, "patched: " + patched.value_or("(nothing)"));
    }
    // Sites the blocker is off for.
    Expect(HostInSite("a.example.com", "example.com") && HostInSite("example.com", "example.com"), "host in site");
    Expect(!HostInSite("badexample.com", "example.com") && !HostInSite("com", "example.com"), "host not in site");

    // The bundled lists (argument: resources/content-blocker), as Summit
    // converts them: every rule valid, a sane number of them.
    if (argc > 1) {
        // The main group of the default lists, as the service converts it.
        std::vector<std::string> texts;
        std::vector<bool> trusted;
        for (const auto& list : DefaultLists()) {
            if (GroupOf(list.category) != Group::Main) continue;
            const auto path = std::filesystem::path(argv[1]) / (list.name + ".txt");
            Expect(std::filesystem::exists(path), "bundled " + list.name);
            if (!std::filesystem::exists(path)) continue;
            texts.push_back(Read(path));
            trusted.push_back(list.trusted);
            Expect(LooksLikeFilterList(texts.back()), list.name + " looks like a list");
        }
        std::vector<std::string_view> views(texts.begin(), texts.end());
        const Resources resources = ParseResources(Read(std::filesystem::path(argv[1]) / "scriptlets.json"),
            Read(std::filesystem::path(argv[1]) / "redirects.json"), Read(std::filesystem::path(argv[1]) / "procedural.js"),
            Read(std::filesystem::path(argv[1]) / "generic.js"));
        std::cout << "resources: " << resources.scriptlets.size() << " scriptlets, " << resources.redirects.size() << " stand-ins, procedural "
                  << resources.procedural.size() << " bytes\n";
        Expect(resources.scriptlets.size() > 100 && resources.redirects.size() > 40, "bundled resources parse");
        // The other groups convert too.
        for (const char* name : { "brave-firstparty-cname", "easylist-cookies" }) {
            Options options = Standard();
            options.resources = &resources;
            options.genericHiding = std::string(name) == "easylist-cookies";
            const std::string text = Read(std::filesystem::path(argv[1]) / (std::string(name) + ".txt"));
            const auto start = std::chrono::steady_clock::now();
            const Converted converted = Convert({ text }, options);
            size_t rules = 0;
            for (const auto& part : converted.network) rules += CheckList(part, name);
            rules += CheckList(converted.hiding, name);
            std::cout << name << ": " << rules << " rules (" << converted.stats.hiding << " hiding), " << converted.stats.unsupported << " unsupported, "
                      << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() << " s\n";
            Expect(rules > 1000, std::string(name) + " converts");
        }
        for (Level level : { Level::Standard, Level::Aggressive }) {
            Options options = OptionsForLevel(level);
            options.resources = &resources;
            const auto start = std::chrono::steady_clock::now();
            const Converted converted = Convert(views, options, trusted);
            std::cout << "converted in " << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() << " s\n";
            size_t network = 0, networkBytes = 0;
            for (const auto& part : converted.network) {
                network += CheckList(part, std::string(LevelName(level)) + " network");
                networkBytes += part.json.size();
                Expect(part.rules < 70000, "a part's size");
            }
            const size_t hiding = CheckList(converted.hiding, std::string(LevelName(level)) + " hiding");
            CheckList(converted.aggressive, std::string(LevelName(level)) + " aggressive");
            CheckList(converted.csp, std::string(LevelName(level)) + " csp");
            std::cout << LevelName(level) << ": " << network << " network rules in " << converted.network.size() << " parts (" << networkBytes / 1024
                      << " KiB), " << hiding << " hiding rules (" << converted.hiding.json.size() / 1024 << " KiB); "
                      << converted.stats.blocks << " blocks, " << converted.stats.exceptions << " exceptions, "
                      << converted.stats.pageExceptions << " page exceptions, " << converted.stats.unsupported << " unsupported, "
                      << converted.stats.scriptlets << " scriptlets, " << converted.stats.procedural << " procedural, "
                      << converted.stats.redirects << " redirects, " << converted.stats.csp << " csp, " << converted.stats.invalid << " invalid\n";
            if (level == Level::Aggressive) {
                std::cout << "unsupported:";
                for (const auto& [kind, count] : converted.stats.unsupportedKinds) std::cout << ' ' << kind << '=' << count;
                std::cout << '\n';
            }
            if (!texts.empty()) Expect(network > 50000 && network < 300000, "network rule count");
        }
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "content blocker: all passed\n";
    return 0;
}

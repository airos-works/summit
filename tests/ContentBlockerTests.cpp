#include "core/ContentBlocker.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>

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
        Expect(type == "block" || type == "ignore-previous-rules" || type == "css-display-none", name + ": action " + type);
        if (type == "block") {
            Expect(trigger.contains("resource-type"), name + ": a block without resource types");
            for (const auto& resource : trigger["resource-type"])
                Expect(resource != "top-document" && resource != "document", name + ": a block of the page itself");
        }
    }
    return rules.size();
}
}

int main(int argc, char** argv)
{
    // Levels.
    Expect(ParseLevel("standard") == Level::Standard && ParseLevel("off") == Level::Off && ParseLevel("aggressive") == Level::Aggressive, "levels");
    Expect(!ParseLevel("strong"), "unknown level");
    Expect(std::string(LevelName(Level::Aggressive)) == "aggressive", "level name");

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

    // Standard: block rules spare first-party requests; Aggressive does not.
    {
        const json standard = One("||tracker.example^");
        Expect(standard["trigger"]["load-type"] == json::array({ "third-party" }), "standard is third-party: " + standard.dump());
        Expect(standard["action"]["type"] == "block", "a block");
        const json aggressive = One("||tracker.example^", Aggressive());
        Expect(!aggressive["trigger"].contains("load-type"), "aggressive has no load type: " + aggressive.dump());
        ExpectNone("||example.com/ads/$~third-party");
        ExpectNone("||example.com/ads/$1p");
        const json firstParty = One("||example.com/ads/$1p", Aggressive());
        Expect(firstParty["trigger"]["load-type"] == json::array({ "first-party" }), "first-party at aggressive");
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
        ExpectNone("||example.com/gtm.js$script,redirect=googletagmanager_gtm.js");
        ExpectNone("||example.com^$redirect-rule=noopjs");
        ExpectNone("||example.com^$removeparam=utm_source");
        ExpectNone("||example.com^$csp=script-src 'none'");
        ExpectNone("@@||example.com^$redirect=noopjs");
        ExpectNone("example.com##+js(set-constant, x, true)");
        ExpectNone("example.com##.ad:has-text(Sponsored)");
        ExpectNone("example.com#?#.ad:-abp-has(.x)");
        ExpectNone("example.com##^script:has-text(ads)");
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
        const auto rules = ConvertRule("@@||example.com^$document", Standard());
        Expect(rules.size() == 2, "a page exception goes to both lists");
        const json page = json::parse(rules[0]);
        Expect(page["trigger"]["if-domain"] == json::array({ "*example.com" }) && page["action"]["type"] == "ignore-previous-rules", "page exception " + rules[0]);
        Expect(ConvertRule("@@||example.com^$generichide", Standard()).size() == 1, "hiding exception goes to the hiding list");
        // $genericblock and $generichide come between the generic rules and
        // those for sites, so they cancel only the generic ones.
        const std::string list = "/generic.png\n/specific.png$domain=example.com\n@@||example.com^$genericblock\n"
            "##.generic\nexample.com##.specific\n@@||example.com^$generichide\n";
        Converted converted = Convert({ list }, Aggressive());
        Expect(converted.network.size() == 1, "one part");
        const std::string& network = converted.network.at(0).json;
        const size_t generic = network.find("/generic"), exception = network.find("ignore-previous-rules"), specific = network.find("/specific");
        Expect(generic < exception && exception < specific && specific != std::string::npos, "genericblock order: " + network);
        const std::string& hiding = converted.hiding.json;
        Expect(hiding.find(".generic") < hiding.find("ignore-previous-rules") && hiding.find("ignore-previous-rules") < hiding.find(".specific"),
            "generichide order: " + hiding);
    }
    // Element hiding.
    {
        const json specific = One("example.com,news.example.org##.ad-banner");
        Expect(specific["action"]["type"] == "css-display-none" && specific["action"]["selector"] == ".ad-banner", "hiding " + specific.dump());
        Expect(specific["trigger"]["if-domain"] == json::array({ "*example.com", "*news.example.org" }), "hiding domains");
        ExpectNone("##.ad-banner");
        const json generic = One("##.ad-banner", Aggressive());
        Expect(generic["trigger"] == json({ { "url-filter", ".*" } }), "generic hiding is universal " + generic.dump());
        ExpectNone("example.com##div{color:red}");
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
        Converted converted = Convert({ list }, Aggressive());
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
        Expect(hidingText.find("\"unless-domain\":[\"*example.com\"]") != std::string::npos, "generic exception becomes unless-domain: " + hidingText);
        Expect(hidingText.find(".promo") == std::string::npos, "#@# without sites removes a selector");
        Expect(hidingText.find("\"if-domain\":[\"*example.net\"]") != std::string::npos, "site exception removes the site: " + hidingText);
        Expect(Convert({ list }, OptionsForLevel(Level::Off)).network.empty(), "off converts nothing");
        // Parts: each has its share of the blocks and every exception; $important blocks are in the last.
        std::string many = "@@||ok.example^\n||important.example^$important\n";
        for (int i = 0; i < 10; ++i) many += "||ads" + std::to_string(i) + ".example^\n";
        Options small = Aggressive();
        small.partBlocks = 4;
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
        Expect(Convert({ list }, Standard()).hiding.json.find(".ad\"") == std::string::npos, "standard has no generic hiding");
    }
    // Downloads that are not filter lists, and the cache key.
    {
        std::string list = "[Adblock Plus 2.0]\n! Title: Test\n";
        for (int i = 0; i < 300; ++i) list += "||ads" + std::to_string(i) + ".example^\n";
        Expect(LooksLikeFilterList(list), "a filter list");
        Expect(!LooksLikeFilterList("<html><body>Sign in to the Wi-Fi</body></html>" + std::string(2000, ' ')), "a portal page");
        Expect(!LooksLikeFilterList(list.substr(0, 600)), "a truncated list");
        const std::string a = ConversionKey(Level::Standard, { list });
        Expect(a.size() == 64 && a == ConversionKey(Level::Standard, { list }), "key is stable");
        Expect(a != ConversionKey(Level::Aggressive, { list }) && a != ConversionKey(Level::Standard, { list + "||x.example^\n" }), "key changes");
        Expect(DefaultLists().size() == 3 && std::string(DefaultLists()[0].name) == "easylist", "list catalogue");
    }
    // Sites the blocker is off for.
    Expect(HostInSite("a.example.com", "example.com") && HostInSite("example.com", "example.com"), "host in site");
    Expect(!HostInSite("badexample.com", "example.com") && !HostInSite("com", "example.com"), "host not in site");

    // The bundled lists (argument: resources/content-blocker), as Summit
    // converts them: every rule valid, a sane number of them.
    if (argc > 1) {
        std::vector<std::string> texts;
        for (const char* name : { "easylist.txt", "easyprivacy.txt", "ublock-unbreak.txt" }) {
            const auto path = std::filesystem::path(argv[1]) / name;
            if (std::filesystem::exists(path)) texts.push_back(Read(path));
        }
        std::vector<std::string_view> views(texts.begin(), texts.end());
        for (Level level : { Level::Standard, Level::Aggressive }) {
            const Converted converted = Convert(views, OptionsForLevel(level));
            size_t network = 0, networkBytes = 0;
            for (const auto& part : converted.network) {
                network += CheckList(part, std::string(LevelName(level)) + " network");
                networkBytes += part.json.size();
                Expect(part.rules < 70000, "a part's size");
            }
            const size_t hiding = CheckList(converted.hiding, std::string(LevelName(level)) + " hiding");
            std::cout << LevelName(level) << ": " << network << " network rules in " << converted.network.size() << " parts (" << networkBytes / 1024
                      << " KiB), " << hiding << " hiding rules (" << converted.hiding.json.size() / 1024 << " KiB); "
                      << converted.stats.blocks << " blocks, " << converted.stats.exceptions << " exceptions, "
                      << converted.stats.pageExceptions << " page exceptions, " << converted.stats.unsupported << " unsupported, "
                      << converted.stats.otherLevel << " other level, " << converted.stats.invalid << " invalid\n";
            if (level == Level::Aggressive) {
                std::cout << "unsupported:";
                for (const auto& [kind, count] : converted.stats.unsupportedKinds) std::cout << ' ' << kind << '=' << count;
                std::cout << '\n';
            }
            if (!texts.empty()) Expect(network > 50000 && network < 150000, "network rule count");
        }
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "content blocker: all passed\n";
    return 0;
}

// Search engines of the user's own and searching a site from the address
// field (#721): checks, OpenSearch descriptions, the profile and Tab search.
#include "core/Address.h"
#include "core/Bangs.h"
#include "core/Profile.h"
#include "core/SiteSearch.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <sstream>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void Equal(const std::string& actual, const std::string& expected, const std::string& what)
{
    Expect(actual == expected, what + ": \"" + actual + "\", expected \"" + expected + "\"");
}

CustomEngine Engine(std::string name, std::string keyword, std::string address, std::string suggestions = {})
{
    return {{}, std::move(name), std::move(keyword), std::move(address), std::move(suggestions)};
}

std::string Wrong(CustomEngine engine) { return CheckCustomEngine(engine); }

std::string Describe(std::string_view urls, std::string_view name = "<ShortName>Orchard &amp; Co</ShortName>")
{
    return "<?xml version=\"1.0\"?>\n<!-- c --><OpenSearchDescription xmlns=\"http://a9.com/-/spec/opensearch/1.1/\" "
        "xmlns:moz=\"http://www.mozilla.org/2006/browser/search/\">" + std::string(name) + std::string(urls) + "</OpenSearchDescription>";
}
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::cerr << "usage: summit_site_search_tests resources/bangs [HOST…]\n";
        return 2;
    }
    const std::string folder = argv[1];
    bangs::SetListLoader([folder] {
        std::ifstream file(folder + "/bangs.tsv", std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    });
    if (argc > 2) {
        for (int i = 2; i < argc; ++i) {
            SiteSearchMode mode;
            std::cout << argv[i] << " -> " << (mode.Enter(argv[i], false) ? mode.Label() + " " + mode.URL("two words") : "(none)") << "\n";
        }
        return 0;
    }

    // Checks.
    auto engine = Engine("  My\n Wiki ", " W ", "wiki.example/search?q={searchTerms}&lang=en");
    Equal(CheckCustomEngine(engine), "", "usable");
    Equal(engine.name + "|" + engine.keyword + "|" + engine.address, "My Wiki|w|https://wiki.example/search?q=%s&lang=en", "tidied");
    Equal(Wrong(Engine("N", "", "HTTP://router.lan/?q=%s")), "", "http and no keyword");
    for (const auto& [address, why] : std::initializer_list<std::pair<const char*, const char*>> {
             {"https://example.com/", "no %s"}, {"https://example.com/%s?q=%s", "two %s"}, {"https://%s.example.com/", "%s in the host"},
             {"https://example.com%s", "%s next to the host"}, {"https:///x?q=%s", "no host"}, {"javascript://x/%s", "scheme"},
             {"file:///etc/%s", "file"}, {"https://user:pw@example.com/%s", "user name"}, {"https://example.com/a b?q=%s", "space"},
             {"https://example.com\\@evil.example/%s", "backslash"}, {"", "empty"} })
        Expect(!Wrong(Engine("N", "n", address)).empty(), std::string("refused: ") + why);
    Expect(!Wrong(Engine("N", "n", "https://example.com/?q=%s&" + std::string(2100, 'a'))).empty(), "refused: too long");
    Expect(!Wrong(Engine("", "n", "https://example.com/%s")).empty(), "refused: no name");
    for (const char* keyword : {"!w", "two words", "a/b", "a:b", "abcdefghijklmnopqrstuvwxyzabcdefghijklmnop"})
        Expect(!Wrong(Engine("N", keyword, "https://example.com/%s")).empty(), std::string("refused keyword ") + keyword);
    Expect(!Wrong(Engine("N", "n", "https://example.com/%s", "https://example.com/suggest")).empty(), "suggestions need %s");
    Expect(IsCustomEngineID("custom:0123456789abcdef") && !IsCustomEngineID("custom:0123456789ABCDEF") && !IsCustomEngineID("custom:1")
        && !IsCustomEngineID("extension:0123456789abcdef"), "ids");

    // The profile and the address field.
    Profile profile;
    profile.ApplySearchSettings();
    Equal(profile.SaveCustomEngine(Engine("Wiki", "w", "https://wiki.example/?q=%s", "https://wiki.example/s?q=%s")), "", "saved");
    Expect(profile.SaveCustomEngine(Engine("Other", "W", "https://other.example/?q=%s")).find("Wiki") != std::string::npos, "keyword taken");
    Equal(profile.SaveCustomEngine(Engine("Anvil", "", "http://www.anvil.example:8080/find/%s")), "", "second");
    Expect(profile.customEngines.size() == 2, "two engines");
    const auto wiki = std::find_if(profile.customEngines.begin(), profile.customEngines.end(), [](const auto& e) { return e.second.name == "Wiki"; })->first;
    Expect(IsCustomEngineID(wiki), "made an id");
    const auto listed = SearchEngines();
    Expect(listed.size() == 5 && listed[3].name == "Anvil" && listed[4].id == wiki
        && listed[4].suggestTemplate == "https://wiki.example/s?q={searchTerms}", "listed after Summit's, by name");
    Equal(ResolveAddress("w red oak&x").url, "https://wiki.example/?q=red%20oak%26x", "keyword search");
    Equal(ResolveAddress("W red").url, "https://wiki.example/?q=red", "keyword with a capital");
    Equal(ResolveAddress("w").url, SearchURL("w"), "a keyword alone is searched for");
    Expect(ResolveAddress("!w red").url.find("wikipedia") != std::string::npos, "!w stays the bang");
    auto changed = profile.customEngines.at(wiki);
    changed.name = "Wiki 2";
    Equal(profile.SaveCustomEngine(changed), "", "edited, its own keyword is free");
    Expect(profile.customEngines.size() == 2 && profile.customEngines.at(wiki).name == "Wiki 2", "edited in place");
    Expect(profile.ChooseSearchEngine("bing") && profile.ChooseSearchEngine(wiki), "chosen as default");
    Equal(ResolveAddress("red oak").url, "https://wiki.example/?q=red%20oak", "default engine");
    profile.privateSearchEngine = wiki;
    profile.ApplySearchSettings();
    Equal(CurrentSearchEngine(true).id, wiki, "in private windows");

    // Saved, read again, and by hand.
    std::string error;
    auto loaded = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    Expect(error.empty() && loaded.customEngines == profile.customEngines && loaded.searchEngine == wiki
        && loaded.privateSearchEngine == wiki && loaded.searchEngineFallback == "bing", "round trip");
    auto document = nlohmann::json::parse(profile.Serialize());
    document["customEngines"].erase(wiki);
    document["customEngines"]["custom:00000000000000zz"] = {{"name", "x"}, {"address", "https://x.example/%s"}};
    document["customEngines"]["custom:0000000000000001"] = {{"name", "x"}, {"address", "javascript:%s"}};
    document["customEngines"]["custom:0000000000000002"] = 5;
    loaded = Profile::FromJSON(document, error);
    Expect(error.empty() && loaded.customEngines.size() == 1 && loaded.searchEngine == "bing" && loaded.privateSearchEngine.empty(),
        "unusable engines are left out and a missing choice falls back");
    Expect(profile.RemoveCustomEngine(wiki) && !profile.RemoveCustomEngine(wiki) && profile.searchEngine == "bing"
        && profile.privateSearchEngine.empty() && CurrentSearchEngine().id == "bing" && SearchEngines().size() == 4, "removed");
    Equal(profile.SaveCustomEngine(Engine("Wiki", "w", "https://wiki.example/?q=%s")), "", "saved again");
    // Extensions' engines stay after a change of the user's, and the reverse.
    UpdateExtensionSearchEngine("orchard", SearchEngine{"extension:orchard", "Orchard", "https://orchard.example/?q={searchTerms}", "trees"});
    profile.ApplySearchSettings();
    Expect(SearchEngines().size() == 6 && SearchEngines().back().id == "extension:orchard", "extension's last");

    // Tab.
    SiteSearchMode mode;
    Equal(mode.Hint("w", false), "Search Wiki", "hint by keyword");
    Equal(mode.Hint("wiki.example/", false), "Search Wiki", "hint by host");
    Equal(mode.Hint("wiki.example/page", false), "", "a page is not a site");
    Equal(mode.Hint("w", false, [](std::string_view word) { return word == "w"; }), "", "a bookmark keyword comes first");
    Equal(mode.Hint("trees", false), "Search Orchard", "extension's keyword");
    Equal(mode.Hint("trees", true), "", "no extension's engine in a private window");
    Equal(mode.Hint("!yt", false) + mode.Hint("red oak", false) + mode.Hint("", false) + mode.Hint("nothing.invalid", false), "", "not a site");
    Expect(!mode.Active() && !mode.Backspace(true), "not in the mode");
    Expect(mode.Enter("https://www.google.com/", false) && mode.Active() && mode.Host() == "google.com", "engine's site with a scheme");
    Equal(mode.URL("red oak"), "https://www.google.com/search?q=red%20oak", "search a site");
    Equal(mode.URL(" "), "https://www.google.com/", "the site itself");
    Expect(!mode.Enter("w", false), "one at a time");
    Expect(!mode.Backspace(false) && mode.Active(), "Backspace in text stays");
    Expect(mode.Backspace(true) && !mode.Active() && mode.Typed() == "https://www.google.com/", "Backspace leaves, the text comes back");
    Expect(mode.Enter("Anvil.example:8080", false) == false && mode.Enter("anvil.example", false), "www. and case do not matter");
    Equal(mode.URL(""), "http://www.anvil.example:8080/", "its site");
    Equal(mode.URL("!gh a/b"), "http://www.anvil.example:8080/find/%21gh%20a%2Fb", "no bangs inside");
    mode.Leave();
    Expect(!mode.Active() && mode.Typed().empty() && mode.URL("x").empty() && mode.Label().empty(), "left");
    // Sites the bang list searches.
    const auto start = std::chrono::steady_clock::now();
    Expect(mode.Enter("youtube.com/", false), "youtube.com");
    const auto first = std::chrono::steady_clock::now() - start;
    Equal(mode.Label(), "Search YouTube", "its name");
    Equal(mode.URL("red oak"), "https://www.youtube.com/results?search_query=red+oak", "its search");
    Equal(mode.URL(""), "https://www.youtube.com/", "its front page");
    mode.Leave();
    for (const auto& [host, part] : std::initializer_list<std::pair<const char*, const char*>> {
             {"github.com", "github.com/search?"}, {"wikipedia.org", "wikipedia.org/w"}, {"en.wikipedia.org", "en.wikipedia.org/w"},
             {"reddit.com", "reddit.com/search"}, {"amazon.com", "amazon.com/"}, {"stackoverflow.com", "stackoverflow.com/search"} }) {
        Expect(mode.Enter(host, false), std::string("site search for ") + host);
        Expect(mode.URL("red oak").find(part) != std::string::npos, std::string(host) + ": " + mode.URL("red oak"));
        mode.Leave();
    }
    bangs::Configure(false, true);
    Equal(mode.Hint("youtube.com", false), "", "not with bangs off");
    bangs::Configure(true, true);
    size_t hints = 0;
    const auto again = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) hints += !mode.Hint("github.com", false).empty();
    const auto each = (std::chrono::steady_clock::now() - again) / 1000;
    std::cout << "first site " << std::chrono::duration_cast<std::chrono::microseconds>(first).count() << " us, then "
              << std::chrono::duration_cast<std::chrono::nanoseconds>(each).count() << " ns each\n";
    Expect(hints == 1000, "hints");
    UpdateExtensionSearchEngine("orchard", std::nullopt);

    // OpenSearch descriptions.
    auto found = ParseOpenSearch(Describe("<Url type=\"text/html\" template=\"https://orchard.example/s?q={searchTerms}&amp;ie={inputEncoding}"
        "&amp;p={startPage?}&amp;x={custom:thing?}\"/><Url type='application/x-suggestions+json' template='https://orchard.example/j?q={searchTerms}'/>"), error);
    Expect(found && error.empty(), "description: " + error);
    if (found) {
        Equal(found->name + "|" + found->address + "|" + found->suggestions, "Orchard & Co|https://orchard.example/s?q=%s&ie=UTF-8&p=&x=|"
            "https://orchard.example/j?q=%s", "description");
        Equal(profile.SaveCustomEngine(*found), "", "saved from a description");
    }
    found = ParseOpenSearch(Describe("<Url type=\"text/html\" method=\"GET\" template=\"https://orchard.example/s\"><Param name=\"q\" "
        "value=\"{searchTerms}\"/><Param name=\"l a\" value=\"a&#x26;b\"/></Url>", "<moz:ShortName><![CDATA[A <b>]]></moz:ShortName>"), error);
    Expect(found && found->address == "https://orchard.example/s?q=%s&l%20a=a%26b" && found->name == "A <b>",
        "parameters: " + (found ? found->address + found->name : error));
    found = ParseOpenSearch(Describe("<Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}\"/><Url type=\"application/x-suggestions+json\" "
        "template=\"https://{searchTerms}.o.example/\"/>", ""), error);
    Expect(found && found->suggestions.empty() && found->name == "o.example", "bad suggestions are left out; the host names it");
    found = ParseOpenSearch(Describe("<Url type=\"text/html\" method=\"post\" template=\"https://o.example/?q={searchTerms}\"/>"), error);
    Expect(!found && error.find("takes no address") != std::string::npos, "POST");
    for (const auto& [text, why] : std::initializer_list<std::pair<std::string, const char*>> {
             {"<!DOCTYPE OpenSearchDescription [<!ENTITY x SYSTEM \"file:///etc/passwd\">]>" + Describe("<Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}\"/>"), "document type"},
             {Describe("<!ENTITY x \"y\"><Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}\"/>"), "entity"},
             {Describe("<Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}&amp;k={needed}\"/>"), "unknown parameter"},
             {Describe("<Url type=\"text/html\" template=\"javascript:alert({searchTerms})\"/>"), "scheme"},
             {Describe("<Url type=\"text/html\" template=\"https://{searchTerms}.example/\"/>"), "terms in the host"},
             {Describe(""), "no address"}, {"<html><body></body></html>", "a page"}, {"", "nothing"}, {"<", "a bracket"},
             {"<OpenSearchDescription><Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}", "cut off"},
             {Describe("<Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}\"/>" + std::string(kMaxOpenSearchBytes, ' ')), "too large"} }) {
        found = ParseOpenSearch(text, error);
        Expect(!found && !error.empty(), std::string("refused: ") + why);
    }
    // Any cut of a good description ends without a surprise.
    const auto whole = Describe("<Url type=\"text/html\" template=\"https://o.example/?q={searchTerms}\"><Param name=\"a\" value=\"b\"/></Url>");
    for (size_t size = 0; size < whole.size(); ++size) ParseOpenSearch(std::string_view(whole).substr(0, size), error);

    const auto links = ParseOpenSearchLinks(R"([{"title":"Orchard\u202e ","url":"https://orchard.example/os.xml"},{"title":"","url":"https://www.b.example/x"},
        {"title":"again","url":"https://orchard.example/os.xml"},{"url":"http://c.example/"},{"url":"javascript:1"},{"url":5},7])", "https://orchard.example/");
    Expect(links.size() == 2 && links[0].title == "Orchard" && links[1].title == "b.example", "links");
    Expect(ParseOpenSearchLinks("{}", "").empty() && ParseOpenSearchLinks("nonsense", "").empty(), "no links");
    if (!failures) std::cout << "site search: all passed\n";
    return failures ? 1 : 0;
}

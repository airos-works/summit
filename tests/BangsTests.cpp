// !bangs (#624): the bundled list, ResolveAddress's bangs, their format
// flags, keyword precedence, suggestions and the private windows' engine.
#include "core/Address.h"
#include "core/Bangs.h"
#include "core/Tor.h"
#include <chrono>
#include <fstream>
#include <iostream>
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
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::cerr << "usage: summit_bangs_tests resources/bangs\n";
        return 2;
    }
    std::ifstream file(std::string(argv[1]) + "/bangs.tsv", std::ios::binary);
    std::stringstream bundled;
    bundled << file.rdbuf();
    const std::string list = bundled.str();
    Expect(list.size() > 500000 && list.size() < 1200000, "the bundled list is about 0.75 MB");
    int loads = 0;
    bangs::SetListLoader([&] { ++loads; return list; });

    // Nothing is read until a bang is looked up.
    Equal(ResolveAddress("summit wiki").url, "https://duckduckgo.com/?q=summit%20wiki", "plain search");
    Equal(ResolveAddress("example.com").url, "https://example.com", "an address");
    Expect(loads == 0, "the list is read lazily");

    const auto started = std::chrono::steady_clock::now();
    auto address = ResolveAddress("!w summit");
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    std::cout << "first lookup (read + index): " << took << " ms\n";
    Equal(address.url, "https://wikipedia.org/w/index.php?search=summit", "!w summit");
    Expect(!address.search && address.bang == "Wikipedia", "!w is a bang, not a search");
    Expect(loads == 1, "the list is read once");
    // Start, end, after a space; case; the query percent-encoded with "+" for spaces.
    Equal(ResolveAddress("!gh foo").url, "https://github.com/search?q=foo", "!gh foo");
    Equal(ResolveAddress("foo !yt").url, "https://www.youtube.com/results?search_query=foo", "foo !yt");
    Equal(ResolveAddress("  café & tea !YT  ").url, "https://www.youtube.com/results?search_query=caf%C3%A9+%26+tea", "encoding");
    Equal(ResolveAddress("foo !gh bar").url, "https://github.com/search?q=foo+bar", "a bang in the middle");
    Equal(ResolveAddress("!w").url, "https://wikipedia.org/", "!w alone: the site");
    Equal(ResolveAddress("!gh").url, "https://github.com/", "!gh alone: the site");
    Expect(loads == 1, "still read once");
    // Unknown bangs, and "!" that is not a bang, are searched for.
    address = ResolveAddress("!xyzzyunknown");
    Expect(address.search && address.bang.empty(), "an unknown bang is a search");
    Equal(address.url, "https://duckduckgo.com/?q=%21xyzzyunknown", "unknown bang");
    Expect(ResolveAddress("hello! world").search, "an exclamation mark is not a bang");
    Equal(ResolveAddress("https://example.com/#!/w").url, "https://example.com/#!/w", "a hashbang address");
    Expect(ResolveAddress("!").search, "a lone exclamation mark");
    // Kagi's site searches go to the user's engine.
    address = ResolveAddress("!4chan anime");
    Expect(address.search && address.bang == "4chan (Kagi Search)", "a site search is a search");
    Equal(address.terms, "anime site:4chan.org", "site search terms");
    Equal(address.url, "https://duckduckgo.com/?q=anime%20site%3A4chan.org", "site search address");
    Equal(ResolveAddress("!4chan").url, "https://4chan.org/", "a site search alone opens its snap domain");
    // No "Search with" choices for a bang.
    Expect(SearchChoices("!gh foo", false).empty() && SearchChoices("!4chan foo", false).empty(), "no one-off engines for bangs");

    // Format flags, with a list of our own.
    bangs::SetListLoader([] {
        return std::string("raw\tRaw\texample.com/path/{s}\t-\n"
            "plain\tPlain\texample.org/search?q={s}\te\n"
            "snap\tSnap\texample.net/find?q={s}\tbeps\tsnap.example.net\n"
            "full\tFull\thttp://old.example/x/y?q={s}\tp\n"
            "ai chat\tAssistant\tchat.example/?q={s}\tabep\n"
            "dup\tFirst\tfirst.example/?q={s}\n"
            "dup\tSecond\tsecond.example/?q={s}\n");
    });
    Equal(ResolveAddress("!raw a/b c").url, "https://example.com/path/a/b%20c", "no encoding but spaces");
    Equal(ResolveAddress("!plain a b&c").url, "https://example.org/search?q=a%20b%26c", "encoded, %20 for spaces");
    Equal(ResolveAddress("!raw").url, "https://example.com/path/", "no base path flag: the template");
    Equal(ResolveAddress("!snap").url, "https://snap.example.net/", "snap domain");
    Equal(ResolveAddress("!snap q").url, "https://example.net/find?q=q", "snap with a query");
    Equal(ResolveAddress("!full a b").url, "http://old.example/x/y?q=a+b", "http template, no encoding, plus");
    Equal(ResolveAddress("!dup x").url, "https://first.example/?q=x", "the first bang keeps a trigger");
    Equal(ResolveAddress("!chat hi").url, "https://chat.example/?q=hi", "AI bang");
    bangs::Configure(true, false);
    Expect(ResolveAddress("!chat hi").search, "AI bangs left out");
    Expect(bangs::Suggest("!ch", 8).empty(), "AI bangs not suggested when left out");
    bangs::Configure(false, true);
    Expect(ResolveAddress("!plain x").search, "bangs off");
    bangs::Configure(true, true);
    // Keywords come first: a search engine's and a bookmark's.
    std::vector<SearchEngine> extensions {{"extension:x", "X", "https://x.example/?q={searchTerms}", "!plain"}};
    SetExtensionSearchEngines(extensions);
    Equal(ResolveAddress("!plain foo").url, "https://x.example/?q=foo", "an engine keyword wins at the start");
    Expect(ResolveAddress("foo !plain").search, "and owns the word elsewhere too");
    SetExtensionSearchEngines({});
    Expect(ResolveAddress("foo !raw", [](std::string_view word) { return word == "!raw"; }).search, "a bookmark keyword owns its word");
    Equal(ResolveAddress("foo !raw", [](std::string_view word) { return word == "!other"; }).url, "https://example.com/path/foo", "other keywords do not");

    // Suggestions: the shortest triggers first, with the site.
    bangs::SetListLoader([&] { return list; });
    auto matches = bangs::Suggest("!g", 8);
    Expect(matches.size() == 8, "eight suggestions");
    if (!matches.empty()) {
        Equal(matches[0].trigger, "g", "shortest first");
        Equal(matches[0].name, "Google", "with the site's name");
        Equal(matches[0].host, "google.com", "and host");
        Equal(matches[0].fill, "!g", "fill");
    }
    for (size_t i = 1; i < matches.size(); ++i)
        Expect(matches[i - 1].trigger.size() <= matches[i].trigger.size(), "ordered by length");
    matches = bangs::Suggest("summit !wi", 8);
    Expect(!matches.empty() && matches[0].fill.starts_with("summit !wi"), "a trailing bang being typed");
    Expect(bangs::Suggest("!g ", 8).empty() && bangs::Suggest("!", 8).empty() && bangs::Suggest("g", 8).empty(), "only while a bang is typed");

    // Private windows' engine.
    SetPrivateSearchEngine("bing");
    Equal(SearchURL("a b", true), "https://www.bing.com/search?q=a%20b", "private engine");
    Equal(SearchURL("a b", false), "https://duckduckgo.com/?q=a%20b", "normal engine");
    Equal(SuggestionSearchEngine(false, true).id, "bing", "suggestion row in a private window");
    Equal(SuggestionSearchEngine(true, true).id, "onion", "Tor windows keep their onion search");
    // Linux's page menu and Search button (#720) search with these.
    Equal(SuggestionSearchEngine(true, true).URL("a & b"), std::string(tor::kTorSearchPrefix) + "a%20%26%20b", "selected text in a Tor window");
    Equal(SuggestionSearchEngine(false, true).URL("a & b"), "https://www.bing.com/search?q=a%20%26%20b", "selected text in a private window");
    bool bingOffered = false;
    for (const auto& engine : SearchChoices("a b", true)) bingOffered |= engine.id == "bing";
    Expect(!bingOffered, "private choices leave out the private engine");
    SetPrivateSearchEngine("");
    Equal(SearchURL("a", true), "https://duckduckgo.com/?q=a", "no private engine: the normal one");
    SetPrivateSearchEngine("extension:x");
    Equal(SearchURL("a", true), "https://duckduckgo.com/?q=a", "never an extension's engine");

    if (failures) return 1;
    std::cout << "bangs: ok\n";
    return 0;
}

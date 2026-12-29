// Suggestions from the search engine (#825): what is never sent, when it asks,
// and what an answer may show.
#include "core/Address.h"
#include "core/Profile.h"
#include "core/SearchSuggest.h"
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

const SearchEngine engine { "e", "Engine", "https://e.example/?q={searchTerms}", {}, false, "https://e.example/s?q={searchTerms}" };

void Text()
{
    const auto keyword = [](std::string_view word) { return word == "wiki" || word.starts_with("fileserv"); };
    for (const char* text : { "weather", "weather in paris", "c++ vector", "how tall is k2", "O'Reilly books", "covid19 rules", "iphone 15", "2026", "90210",
             "what is 2 + 2", "C++20 modules", "iOS18 features", "mp3", "covid19", "müller straße", "node.js tutorial", "e.g. this", "Summer Olympics 2032 dates 100m" })
        Expect(SuggestText(text, keyword) == text, std::string("asks for: ") + text);
    Expect(SuggestText("  weather ", keyword) == "weather", "without the spaces around it");
    for (const char* text : { "", "   ", "example.com", "example.com/a b", "https://example.com/?token=1", "http", "http:", "https://", "mailto:a@b.example",
             "me@example.com", "write to me@example.com", "192.168.1.1", "[::1]", "localhost", "localhost:8080", "host:80", "nas/", "/etc/passwd", "~/notes", "./a", "\\\\server\\share",
             "file:///etc", "about:blank", "summit", "!w cats", "!", "g!", "wiki cats", "fileserv", "a.b", "key=value", "see https://example.com/reset?code=1",
             // A password, a key, a number.
             "Tr0ub4dor&3", "hunter2!Q", "P4ssWord99", "my password is Xk9$mm2Lq", "JBSW2DPE3HPK4PXP", "Tr0u", "Tr0ub4d", "x7Kq", "hunter2!", "3f2a9c1b7e", "correcthorsebatterystaplecorrecthorse",
             "4111 1111 1111 1111", "4111-1111-1111-1111", "12345678", "+44 20 7946 0018", "call 020 7946 0018 now" })
        Expect(SuggestText(text, keyword).empty(), std::string("keeps to itself: ") + text);
    Expect(SuggestText(std::string(150, 'a') + " " + std::string(100, 'b')).empty(), "a long text");
    std::vector<PageRecord> pages(4);
    pages[0].url = "http://fileserver/share"; pages[1].url = "https://printer.fritz.box/"; pages[2].url = "https://weather.example/"; pages[3].url = "http://10.0.0.2/";
    Expect(StartsLocalName(pages, "files") && StartsLocalName(pages, "FILESERVER") && StartsLocalName(pages, "print"), "names of the home network");
    Expect(!StartsLocalName(pages, "weather") && !StartsLocalName(pages, "") && !StartsLocalName(pages, "share"), "others");
}

void Asking()
{
    Expect(SuggestURL(engine, "a & b") == "https://e.example/s?q=a%20%26%20b", "the address: " + SuggestURL(engine, "a & b"));
    auto other = engine;
    other.suggestTemplate = "http://e.example/s?q={searchTerms}";
    Expect(SuggestURL(other, "a").empty(), "https only");
    other.suggestTemplate = "https://e.example/s";
    Expect(SuggestURL(other, "a").empty(), "without the terms");
    other.suggestTemplate.clear();
    Expect(SuggestURL(other, "a").empty() && SearchSuggestionsNote(other).find("Engine has no") == 0, "none");
    Expect(SearchSuggestionsNote(engine).find("sent to Engine") != std::string::npos, "the switch names the engine");
    for (const auto& each : SearchEngines()) Expect(!SuggestURL(each, "a").empty(), each.id + " has suggestions");

    SearchSuggestions flow;
    std::vector<std::string> found;
    auto step = flow.Typed("wea", engine, 0);
    Expect(step.request && step.wait == kSuggestPause && step.searches.empty(), "after a pause");
    const auto first = step.request;
    step = flow.Typed("weat", engine, 100);
    Expect(flow.Due(first, 200).empty() && !flow.Wanted(first), "newer text: the older one is given up");
    Expect(flow.Due(step.request, 300) == "https://e.example/s?q=weat", "asks");
    Expect(!flow.Answered(first, 200, R"(["wea",["x"]])", 0, 310, found), "an answer nobody waits for");
    Expect(flow.Answered(step.request, 200, R"(["weat",["weather","Weat","weather","weather tomorrow","https://x.example/","x.example",5,"a","b","c"]])", 0, 320, found)
        && found == std::vector<std::string>({ "weather", "weather tomorrow", "a", "b" }), "searches only, each once, not many");
    step = flow.Typed("weath", engine, 330);
    Expect(step.wait == 470, "not faster than one in half a second");
    step = flow.Typed("weat", engine, 340);
    Expect(!step.request && step.searches.size() == 4, "known already");
    step = flow.Typed("example.com", engine, 350);
    Expect(!step.request && step.searches.empty(), "an address is not asked for");
    flow.Clear();
    Expect(flow.Typed("weat", engine, 400).request, "forgotten with the history");
    flow.Stop();

    // Trouble: longer each time.
    auto fail = [&](int status, int64_t retry, int64_t now) {
        const auto step = flow.Typed("t" + std::to_string(now / 1000) + " x", engine, now);
        if (!step.request || flow.Due(step.request, now).empty()) return false;
        flow.Answered(step.request, status, "", retry, now, found);
        return true;
    };
    int64_t now = 100000;
    Expect(fail(429, 0, now), "asked");
    Expect(!fail(200, 0, now + 29000) && fail(429, 0, now + 30001), "30 seconds after a refusal");
    now += 30001;
    Expect(!fail(200, 0, now + 59000) && fail(429, 600, now + 60001), "then a minute");
    now += 60001;
    Expect(!fail(200, 0, now + 599000) && fail(204, 0, now + 600001), "as long as the engine says");
    now += 700000;
    Expect(fail(0, 0, now), "an error");
    Expect(fail(500, 0, now + 1000), "a second one");
    Expect(fail(0, 0, now + 2000), "a third");
    Expect(!fail(0, 0, now + 11000), "errors that repeat: 10 seconds");
    Expect(fail(0, 0, now + 12001), "then again");
    Expect(!fail(0, 0, now + 31000) && fail(0, 0, now + 32002), "then 20");
    auto second = engine;
    second.id = "f";
    Expect(flow.Typed("weather", second, now + 12100).request, "another engine starts anew");

    Expect(!ReadSuggestions("a", "<html>", 4, found) && !ReadSuggestions("a", "{}", 4, found) && !ReadSuggestions("a", "[\"a\"]", 4, found)
        && !ReadSuggestions("a", std::string(kMaxSuggestAnswer + 1, ' '), 4, found), "not an answer");
    Expect(ReadSuggestions("a", "[\"a\",[\"one\\u202etwo\\nthree\"]]", 4, found) && found.size() == 1 && found[0].find('\n') == std::string::npos
        && found[0].find("\xe2\x80\xae") == std::string::npos, "no line ends or marks that turn the text");
}

void Rows()
{
    AddressMatches matches;
    matches.fill = { "weather.example/", "https://weather.example/" };
    matches.pages = { { "https://weather.example/", "Weather" }, { engine.URL("weather now"), "Engine: weather now" } };
    AddSearchSuggestions(matches, { "weather now", "weather radar" }, engine);
    Expect(matches.pages.size() == 3 && matches.pages[2].title == "weather radar" && matches.pages[2].kind == Suggestion::Kind::Search
        && matches.pages[2].url == engine.URL("weather radar") && matches.pages[2].label == "Search Engine", "after the person's own, each once");
    Expect(matches.fill.url == "https://weather.example/", "Return does the same as before");

    std::string error;
    Profile profile;
    Expect(!profile.searchSuggestions && !Profile::FromJSON({}, error).searchSuggestions, "off by default");
    profile.searchSuggestions = true;
    Expect(Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error).searchSuggestions, "kept");
}
}

int main()
{
    Text();
    Asking();
    Rows();
    if (!failures) std::cout << "search suggestions: all passed\n";
    return failures ? 1 : 0;
}

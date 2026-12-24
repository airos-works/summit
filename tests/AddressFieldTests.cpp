// What the address field remembers and offers besides pages (#722).
#include "core/Address.h"
#include "core/AddressField.h"
#include "core/Profile.h"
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

void Equal(const std::string& actual, const std::string& expected, const std::string& what)
{
    Expect(actual == expected, what + ": \"" + actual + "\", expected \"" + expected + "\"");
}

Suggestion Row(std::string name, Suggestion::Kind kind = Suggestion::Kind::History)
{
    return {"https://" + name + ".example/", name, kind};
}

std::string Names(const std::vector<Suggestion>& rows)
{
    std::string names;
    for (const auto& row : rows) names += (names.empty() ? "" : " ") + row.title;
    return names;
}

void LiteralAddresses()
{
    Equal(ResolveAddress(" ::1 ").url, "http://[::1]", "loopback literal");
    Equal(ResolveAddress("2001:db8::1").url, "http://[2001:db8::1]", "IPv6 without brackets");
    Equal(ResolveAddress("::ffff:192.0.2.1").url, "http://[::ffff:192.0.2.1]", "IPv4-mapped address");
    Equal(ResolveAddress("2001:db8::1:8080").url, "http://[2001:db8::1:8080]", "last group is not a port");
    Equal(ResolveAddress("[::1]:8080/test").url, "http://[::1]:8080/test", "bracketed port");
    Equal(ResolveAddress("LOCALHOST:8080/").url, "http://LOCALHOST:8080/", "case-insensitive localhost");
    Expect(!ResolveAddress("1::2::3").error.empty(), "two compressions remain invalid");
    Expect(!ResolveAddress("2001:db8::12345").error.empty(), "oversized group remains invalid");
    Equal(ResolveAddress("mailto:a@example.org").url, "mailto:a@example.org", "external scheme");
    Expect(ResolveAddress("IPv6 loopback").search, "ordinary search");
}

void Watch()
{
    TypedRedirectWatch watch;
    Expect(!watch.Committed(1, "https://mail.fruit.example/", "", 0), "nothing typed");
    watch.Typed(1, "https://fruit.example", 1000);
    Expect(!watch.Committed(1, "about:blank", "", 1001), "an empty page first");
    auto landed = watch.Committed(1, "https://mail.fruit.example/inbox?token=1", "", 3000);
    Expect(landed && landed->url == "https://fruit.example/" && landed->target == "https://mail.fruit.example/inbox?token=1", "landed elsewhere");
    Expect(!watch.Titled(1, "https://other.example/", "Other", 3500), "another page's title");
    auto titled = watch.Titled(1, "https://mail.fruit.example/inbox?token=1", "Inbox", 4000);
    Expect(titled && titled->title == "Inbox" && titled->url == "https://fruit.example/" && !titled->visits, "its title later");
    Expect(!watch.Titled(1, "https://mail.fruit.example/inbox?token=1", "Later", 14000), "too late a title");
    // The next page of the tab has nothing to do with it.
    watch.Typed(1, "https://fruit.example/", 1000);
    Expect(watch.Committed(1, "https://mail.fruit.example/", "", 2000).has_value(), "again");
    Expect(!watch.Committed(1, "https://elsewhere.example/", "", 2500) && !watch.Titled(1, "https://mail.fruit.example/", "x", 2600), "the next page ends it");
    watch.Typed(1, "https://fruit.example/", 1000);
    landed = watch.Committed(1, "https://www.fruit.example/start", "", 2000);
    Expect(landed && landed->target.empty(), "stays: www. is the same site");
    watch.Typed(1, "https://fruit.example/", 1000);
    Expect(!watch.Committed(1, "https://mail.fruit.example/", "", 21001), "after 20 seconds");
    watch.Typed(1, "https://fruit.example/", 1000);
    watch.Closed(1);
    Expect(!watch.Committed(1, "https://mail.fruit.example/", "", 2000), "closed");
    watch.Typed(1, "https://fruit.example/", 1000);
    watch.Clear();
    Expect(!watch.Committed(1, "https://mail.fruit.example/", "", 2000), "cleared");
    for (const auto& url : {SearchURL("red oak"), std::string("https://fruit.example/?q=x"), std::string("https://me@fruit.example/"),
             std::string("file:///tmp/x"), std::string("summit:home"), std::string("https://"), std::string()}) {
        watch.Typed(1, url, 1000);
        Expect(!watch.Committed(1, "https://mail.fruit.example/", "", 2000), "not watched: " + url);
    }
    watch.Typed(1, "https://fruit.example/", 1000);
    watch.Typed(2, "https://nut.example/", 1000);
    Expect(watch.Committed(2, "https://shop.nut.example/", "", 1500)->url == "https://nut.example/"
        && watch.Committed(1, "https://mail.fruit.example/", "", 1500)->url == "https://fruit.example/", "each tab its own");
}

void Memory()
{
    Profile profile;
    const auto remember = [&](std::string url, std::string target, std::string title, int visits, int64_t now) {
        return profile.RememberTypedRedirect({std::move(url), std::move(target), std::move(title), visits, 0}, now);
    };
    Expect(remember("https://fruit.example/", "https://mail.fruit.example/inbox?token=1#top", "", 1, 100), "remembered");
    const auto& first = profile.typedRedirects.front();
    Equal(first.target, "https://mail.fruit.example/inbox", "without its query");
    Equal(first.Opens(), "https://fruit.example/", "opens as typed when there was a query");
    Expect(remember("https://fruit.example/", "https://mail.fruit.example/inbox?token=2", "Inbox", 0, 101)
        && profile.typedRedirects.size() == 1 && profile.typedRedirects.front().visits == 1 && profile.typedRedirects.front().title == "Inbox", "its title");
    Expect(!remember("https://fruit.example/", "https://mail.fruit.example/inbox?token=2", "Inbox", 0, 102), "nothing new");
    Expect(!remember("https://pear.example/", "https://x.example/", "Late", 0, 102), "a title alone makes no memory");
    Expect(remember("https://nut.example/", "https://shop.nut.example/", "Shop", 1, 200), "second");
    Equal(profile.typedRedirects.front().Opens(), "https://shop.nut.example/", "newest first, opens where it led");
    Expect(remember("https://fruit.example/", "https://mail.fruit.example/", "", 1, 300) && profile.typedRedirects.front().visits == 2
        && profile.typedRedirects.front().Opens() == "https://mail.fruit.example/", "again, elsewhere");
    for (const auto& [url, target] : std::initializer_list<std::pair<const char*, const char*>> {
             {"https://a.example/", "https://www.a.example/"}, {"https://a.example/", "javascript:1"}, {"ftp://a.example/", "https://b.example/"}, {"", "https://b.example/"} })
        Expect(!remember(url, target, "", 1, 300), std::string("refused: ") + url + " " + target);

    // Read back, bad entries left out.
    std::string error;
    auto json = nlohmann::json::parse(profile.Serialize());
    auto copy = Profile::FromJSON(json, error);
    Expect(error.empty() && copy.typedRedirects == profile.typedRedirects && !copy.openTabFirst, "round trip");
    json["typedRedirects"].push_back({{"url", "https://a.example/"}, {"target", "https://a.example/x"}});
    json["typedRedirects"].push_back(7);
    json["openTabFirst"] = "yes";
    copy = Profile::FromJSON(json, error);
    Expect(error.empty() && copy.typedRedirects == profile.typedRedirects && !copy.openTabFirst, "bad entries");
    profile.openTabFirst = true;
    Expect(Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error).openTabFirst, "the setting is kept");

    // Suggestions.
    AddressMatches matches;
    AddTypedRedirects(matches, profile.typedRedirects, "Fru", 8, true);
    Expect(matches.pages.size() == 1 && matches.pages[0].url == "https://mail.fruit.example/", "suggested");
    Equal(matches.fill.text + " " + matches.fill.url, "Fruit.example/ https://fruit.example/", "completed as typed");
    matches = {};
    AddTypedRedirects(matches, profile.typedRedirects, "fru", 8, false);
    Expect(matches.fill.Empty() && matches.pages.size() == 1, "not completed after a deletion");
    matches = MatchAddress({{"https://fruitful.example/", "Fruitful", 100, false, 3}, {"https://mail.fruit.example/", "Mail", 100, false, 1}}, {}, "fru", 200, 8, true);
    AddTypedRedirects(matches, profile.typedRedirects, "fru", 8, true);
    Expect(matches.pages.size() == 2 && matches.pages[0].title == "Mail" && matches.fill.text == "fruitful.example/", "a known page moves up; a completion stays");
    for (const char* text : {"f", "", "fru oak", "mail.fruit", "example"}) {
        matches = {};
        AddTypedRedirects(matches, profile.typedRedirects, text, 8, true);
        Expect(matches.pages.empty() && matches.fill.Empty(), std::string("nothing for ") + text);
    }
    matches = {};
    AddTypedRedirects(matches, profile.typedRedirects, "https://www.fruit.example/", 8, true);
    Expect(matches.pages.size() == 1, "the whole address");

    // Forgotten.
    copy = profile;
    Expect(copy.RememberTypedRedirect({"https://fruit.example/", "", "", 0, 0}, 400) && copy.typedRedirects.size() == 1, "it stays on its site now");
    copy = profile;
    copy.ForgetVisitsSince(250);
    Expect(copy.typedRedirects.size() == 1 && copy.typedRedirects[0].url == "https://nut.example/", "forgotten with the last visits");
    copy = profile;
    std::vector<std::string> removed;
    Expect(copy.ForgetVisitsBetween(150000000, 250000000, removed) && copy.typedRedirects.size() == 1
        && copy.typedRedirects[0].url == "https://fruit.example/", "forgotten between two times");
    copy = profile;
    copy.ForgetSiteHistory("nut.example");
    Expect(copy.typedRedirects.size() == 1 && copy.typedRedirects[0].url == "https://fruit.example/", "forgotten with its site");
    copy = {};
    Expect(copy.RememberTypedRedirect({"https://short.example/", "https://nut.example/", "", 1, 0}, 1), "another");
    copy.ForgetSiteHistory("nut.example");
    Expect(copy.typedRedirects.empty(), "forgotten with where it leads");
    for (int i = 0; i < 600; ++i) copy.RememberTypedRedirect({"https://s" + std::to_string(i) + ".example/", "https://nut.example/", "", 1, 0}, i);
    Expect(copy.typedRedirects.size() == kMaxTypedRedirects && copy.typedRedirects.front().url == "https://s599.example/", "at most 500");
}

void Email()
{
    for (const auto& [typed, site] : std::initializer_list<std::pair<const char*, const char*>> {
             {"ann@orchard-works.com", "https://orchard-works.com/"}, {"  <Ann.Lee+x@Mail.Orchard.CO.UK> ", "https://mail.orchard.co.uk/"},
             {"ann@münchen.de", "https://münchen.de/"}, {"a@xn--mnchen-3ya.de", "https://xn--mnchen-3ya.de/"} })
        Equal(EmailSite(typed), site, typed);
    for (const char* typed : {"ann@gmail.com", "ann@GMail.com", "ann@orchard", "ann@router.local", "ann@10.0.0.1", "ann@orchard.example", "@orchard.com",
             "ann@", "ann@@orchard.com", "ann lee@orchard.com", ".ann@orchard.com", "ann@-orchard.com", "ann@orchard..com", "ann@orchard.com/x",
             "ann@orchard.com:80", "mailto:ann@orchard.com", "ann@orch\u202eard.com", "orchard.com", ""})
        Equal(EmailSite(typed), "", typed);
    AddressMatches matches;
    matches.pages = {Row("a"), Row("b")};
    AddEmailSite(matches, "ann@orchard-works.com", 2);
    Expect(matches.pages.size() == 2 && matches.pages[0].kind == Suggestion::Kind::Site && matches.pages[0].title == "orchard-works.com", "its row is first");
    Expect(ResolveAddress("ann@orchard-works.com").search, "Return still searches");
}

void Tabs()
{
    const std::vector<OpenTab> tabs = {{3, "https://github.com/a/b", "Repository", {}}, {4, "https://www.github.com/", "GitHub", {}}, {5, "https://news.example/today#x", "Today", {}}};
    AddressMatches matches;
    matches.pages = {Row("a")};
    Expect(PreferOpenTab(matches, tabs, "github.com", 8) && matches.pages.size() == 2 && matches.pages[0].tabID == 4 && matches.pages[0].preferred
        && matches.pages[0].kind == Suggestion::Kind::Tab, "the same page");
    matches = {};
    AddOpenTabs(matches, tabs, "github", 8);
    matches.fill = {"github.com/", "https://github.com/"};
    Expect(PreferOpenTab(matches, {tabs[0], tabs[2]}, "github", 8) && matches.pages[0].tabID == 3 && matches.pages[0].preferred, "a tab on the site");
    Expect(matches.pages.size() == 2 && !matches.pages[1].preferred, "its own row once");
    matches = {};
    Expect(PreferOpenTab(matches, tabs, "news.example/today", 8), "a page, whatever its fragment");
    Expect(!PreferOpenTab(matches, tabs, "github.com/a", 8) && !PreferOpenTab(matches, tabs, "github", 8) && !PreferOpenTab(matches, tabs, "", 8)
        && !PreferOpenTab(matches, tabs, "!gh a", 8) && !PreferOpenTab(matches, {}, "github.com", 8), "no tab");
}

void Hold()
{
    const auto a = Row("a"), b = Row("b"), c = Row("c"), d = Row("d"), e = Row("e");
    const std::vector<Suggestion> shown = {a, b, c};
    Equal(Names(HoldRows(shown, {d, a, b, c}, {}, 8)), "d a b c", "nothing held");
    Equal(Names(HoldRows(shown, {d, a, b, c}, {1}, 8)), "d b a c", "one held");
    Equal(Names(HoldRows(shown, {d, e, a}, {0, 2}, 8)), "a d c e", "two held, one of them gone from the new list");
    Equal(Names(HoldRows(shown, {}, {2}, 8)), "a b c", "older rows keep it in place");
    Equal(Names(HoldRows(shown, {e, d, c, b, a}, {1, 1, 9}, 3)), "e b d", "limit, and rows that are not there");
    auto renamed = b;
    renamed.title = "B";
    Equal(Names(HoldRows(shown, {renamed, d}, {1}, 8)), "d B", "its title may change");
    Equal(Names(HoldRows({}, {a}, {0}, 8)), "a", "nothing shown");
}
}

namespace {
void Undo()
{
    AddressUndo undo;
    const std::string page = "https://harbour.example/";
    undo.Reset(page);
    Expect(!undo.Undo() && !undo.Redo(), "nothing to undo");
    for (const char* text : { "s", "sh", "shi", "ship" }) undo.Changed(text);
    Expect(undo.Undo() == page && !undo.Undo(), "a run of typing goes at once");
    Expect(undo.Redo() == "ship" && !undo.Redo(), "and comes back");
    undo.Changed("shi");
    undo.Changed("sh");
    undo.Changed("sh pasted text");
    undo.Changed("sh pasted text!");
    Expect(undo.Undo() == "sh pasted text" && undo.Undo() == "sh" && undo.Undo() == "ship" && undo.Undo() == page, "deleting, pasting, typing");
    // Escape puts the page's address back; Undo returns what was typed.
    undo.Reset(page);
    undo.Changed("s");
    undo.Changed("sh");
    undo.Changed(page);
    Expect(undo.Undo() == "sh" && undo.Undo() == page, "after Escape");
    undo.Changed("\xC3\xA9");
    undo.Changed("\xC3\xA9\xC3\xA9");
    Expect(undo.Undo() == page && undo.Redo() == "\xC3\xA9\xC3\xA9", "letters of two bytes; a new change ends Redo");
    for (int i = 0; i < 300; ++i) undo.Changed("pasted text " + std::string(size_t(i % 7) * 3, 'x'));
    int steps = 0;
    while (undo.Undo()) ++steps;
    Expect(steps == 99, "bounded");
}
}

int main()
{
    LiteralAddresses();
    Undo();
    Watch();
    Memory();
    Email();
    Tabs();
    Hold();
    if (!failures) std::cout << "address field: all passed\n";
    return failures ? 1 : 0;
}

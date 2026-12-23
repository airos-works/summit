// Link routing (#715): strict addresses, matching, rewriting and the saved form.
#include "core/LinkRouting.h"
#include <iostream>

using namespace summit::routing;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
Rule Make(Match match, std::string text, bool pages = false, std::string source = {})
{
    Rule rule;
    rule.match = match;
    rule.text = std::move(text);
    rule.pages = pages;
    rule.source = std::move(source);
    return Cleaned(rule);
}
bool Hits(Match match, std::string text, std::string url) { return Matches(Make(match, std::move(text)), { std::move(url), {}, true }); }
}

int main()
{
    // Addresses two parsers could read differently match nothing.
    for (const char* bad : { "https://good.test@evil.test/", "https://good.test\\@evil.test/", "https://good.test/ x", "https://go%6fd.test/", "http://0x7f.1/",
             "http://2130706433/", "http://127.1/", "http://0177.0.0.1/", "https://a..test/", "https:///x", "ftp://a.test/", "javascript:alert(1)", "https://a.test:0/",
             "https://a.test:99999/", "https://a.test:/", "https://a\ttest/", "https://b\xC3\xBC.test/", "" })
        Expect(!ReadAddress(bad), std::string("refused: ") + bad);
    const auto address = ReadAddress("HTTPS://WWW.Example.COM.:443/A?b=1#c");
    Expect(address && address->host == "www.example.com" && address->port == 0 && address->path == "/A?b=1" && address->fragment == "c", "parts");
    Expect(ReadAddress("http://[::1]:8080/")->port == 8080 && ReadAddress("http://192.168.1.2/")->host == "192.168.1.2", "literals");
    Expect(ReadAddress("https://a.test?x")->path == "/?x", "a query without a path");

    Expect(Hits(Match::Site, "https://www.Example.com/x", "https://example.com/"), "site");
    Expect(Hits(Match::Site, "example.com", "https://a.b.example.com/"), "subdomain");
    Expect(!Hits(Match::Site, "example.com", "https://notexample.com/"), "not a suffix");
    Expect(!Hits(Match::Site, "example.com", "https://example.com.evil.test/"), "not a prefix");
    Expect(!Hits(Match::Site, "example.com", "https://evil.test/?example.com"), "not in a query");
    Expect(Hits(Match::Pattern, "example.com/docs/*", "https://example.com/docs/a"), "pattern");
    Expect(!Hits(Match::Pattern, "example.com/docs/*", "https://a.example.com/docs/a"), "pattern names one host");
    Expect(Hits(Match::Pattern, "*.example.com/*/edit", "https://a.example.com/x/y/edit"), "wildcards");
    Expect(!Hits(Match::Pattern, "*.example.com/*/edit", "https://a.example.com/x/editor"), "the end counts");
    Expect(Hits(Match::Pattern, "example.com", "https://example.com/any"), "a pattern without a path is every page");
    Expect(!Hits(Match::Pattern, "example.com/a*a", "https://example.com/a"), "pieces do not overlap");
    Expect(Hits(Match::Contains, "Example.com/Team", "https://www.example.com/team/1"), "contains");
    Expect(!Hits(Match::Site, "", "https://a.test/"), "an empty rule matches nothing");

    // Sources and pages.
    Rules rules;
    rules.rules = { Make(Match::Any, "", false, "org.Mail"), Make(Match::Site, "work.test", true), Make(Match::Site, "work.test") };
    rules.rules[0].target = Target::SmallWindow;
    rules.rules[1].container = "Work";
    rules.rules[2].target = Target::Window;
    Expect(Route(rules, { "https://a.test/", "ORG.mail", true }).target == Target::SmallWindow, "source");
    Expect(Route(rules, { "https://a.test/", "", true }).target == Target::Default, "another source");
    Expect(Route(rules, { "https://work.test/", "", true }).container == "Work", "first rule wins");
    Expect(Route(rules, { "https://work.test/", "org.mail", false }).rule == 1, "in a page the source does not count");
    rules.rules[1].enabled = false;
    Expect(Route(rules, { "https://work.test/", "", false }).rule == -2, "rules for applications do not touch pages");
    rules.fallback.target = Target::PrivateWindow;
    Expect(Route(rules, { "https://b.test/", "", true }).rule == -1 && Route(rules, { "https://b.test/", "", false }).rule == -2, "fallback");
    Expect(Route(rules, { "https://good.test@evil.test/", "org.mail", true }).target == Target::Default, "an unclear address is never routed");
    Expect(Explain(rules, { "https://work.test/", "", true }) == "Rule 3 (work.test): opens in a new window.", Explain(rules, { "https://work.test/", "", true }));

    // Rewriting.
    rules.rewrites = { { true, "www.a.test", "old.a.test" }, { true, "x.test", "y.test" }, { true, "y.test", "x.test" } };
    Expect(Rewrite(rules, "https://www.a.test:8443/p?q#f") == "https://old.a.test:8443/p?q#f", "rewrite keeps the rest");
    Expect(!Rewrite(rules, "https://a.test/") && !Rewrite(rules, "https://old.a.test/"), "one host only");
    Expect(!Rewrite(rules, "https://x.test/") && !Rewrite(rules, "https://y.test/"), "no circles");
    Expect(!Problem(HostRewrite { true, "a.test", "https://a.test/" }).empty() && !Problem(HostRewrite { true, "a.test", "b.test\"" }).empty(), "bad rewrites");

    for (const auto& bad : { Make(Match::Any, ""), Make(Match::Site, "exa mple.com"), Make(Match::Site, "word"), Make(Match::Contains, "/?"), Make(Match::Pattern, "*.*/x") })
        Expect(!Problem(bad).empty(), "problem with \"" + bad.text + "\"");
    Expect(Problem(Make(Match::Pattern, "*/x")).empty() && Problem(Make(Match::Site, "localhost")).empty(), "usable");

    Expect(FromJson(ToJson(rules)) == rules, "round trip");
    // A name another device lacks must not turn a private link into an ordinary one.
    auto priv = Make(Match::Site, "bank.test", true);
    priv.target = Target::PrivateWindow;
    priv.container = "Banking";
    priv.space = "Home";
    priv.profile = "Work";
    Rules kept;
    kept.rules = { priv };
    kept.fallback = priv;
    kept = FromJson(ToJson(kept));
    Expect(kept.rules.size() == 1 && kept.rules[0].container.empty() && kept.rules[0].space.empty() && kept.rules[0].profile == "Work"
        && kept.fallback.target == Target::PrivateWindow && kept.fallback.container.empty(), "a private window has no container or space");
    Expect(FromJson(nlohmann::json::parse(R"({"rules":[7,{"match":"site","text":"bad host"},{"match":"site","text":"a.test","to":"nowhere"}],"rewrites":"x"})")).rules.size() == 1, "unusable rules go");
    if (!failures) std::cout << "Link routing tests passed\n";
    return failures != 0;
}

#include "core/LinkPrivacy.h"
#include "core/Favicon.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace summit::linkprivacy;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void ExpectEqual(const std::optional<std::string>& got, const std::optional<std::string>& want, const std::string& what)
{
    if (got == want) return;
    std::cerr << "FAIL: " << what << ": got " << (got ? *got : "(none)") << ", want " << (want ? *want : "(none)") << "\n";
    ++failures;
}

std::string Read(const std::filesystem::path& path)
{
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}
}

int main(int argc, char** argv)
{
    // Match patterns.
    auto pattern = ParseMatchPattern("*://*.example.com/path/*");
    Expect(pattern && pattern->Matches("https://example.com/path/x") && pattern->Matches("http://a.b.example.com/path/?q=1"),
        "subdomain pattern matches the domain and its subdomains");
    Expect(pattern && !pattern->Matches("https://badexample.com/path/x") && !pattern->Matches("https://example.com/other"),
        "subdomain pattern rejects other hosts and paths");
    auto search = ParseMatchPattern("*://www.google.com/search?*");
    Expect(search && search->Matches("https://www.google.com/search?q=x") && !search->Matches("https://www.google.com/maps?q=x"),
        "path pattern covers the query");
    Expect(!ParseMatchPattern("ftp://x/*") && !ParseMatchPattern("*://a*b.com/*") && !ParseMatchPattern("nothing"), "bad patterns");

    // Parameter removal keeps the rest and the fragment.
    std::string url = "https://shop.example/item?id=2&fbclid=1&utm_source=x#top";
    Expect(RemoveParameters(url, { "fbclid", "utm_*" }) == 2 && url == "https://shop.example/item?id=2#top", "remove + fragment");
    url = "https://shop.example/?fbclid=1";
    Expect(RemoveParameters(url, { "fbclid" }) == 1 && url == "https://shop.example/", "last parameter drops the '?'");
    url = "https://x.example/?a%5B0%5D=1&b=2";
    Expect(RemoveParameters(url, { "a[0]" }) == 1 && url == "https://x.example/?b=2", "percent-encoded names");
    Expect(QueryValue("https://r.example/c?url=https%3A%2F%2Fshop.example%2F&x=1", "url") == std::optional<std::string>("https://shop.example/"),
        "query value is decoded");
    Expect(Base64Decode("aHR0cHM6Ly9zaG9wLmV4YW1wbGUv") == std::optional<std::string>("https://shop.example/"), "base64");
    ExpectEqual(Base64Decode("YQ"), "a", "unpadded byte");
    ExpectEqual(Base64Decode("Y\rW\nI="), "ab", "wrapped pair");
    ExpectEqual(Base64Decode("-_8="), std::string("\xfb\xff", 2), "URL alphabet");
    ExpectEqual(Base64Decode(std::string(4096, '=') + "YQ==\r\n"), "a", "ignored padding");
    Expect(!Base64Decode("YWJj ") && !Base64Decode(std::string("YWJj\0", 5)) && !Base64Decode("\xff"), "invalid input byte");
    Expect(summit::Base64(std::string("\0\xff\xfe\x80", 4)) == "AP/+gA==", "binary tail with two padding characters");
    Expect(summit::Base64(std::string("\0\xff\xfe\x80\xff", 5)) == "AP/+gP8=", "binary tail with one padding character");
    std::string bytes;
    for (int i = 0; i < 256; ++i) {
        bytes += char(i);
        ExpectEqual(Base64Decode(summit::Base64(bytes)), bytes, "all byte values and tail lengths");
    }

    Rules rules;
    Expect(rules.AddQueryFilter(R"([{"include":["*://*/*"],"exclude":[],"params":["fbclid","gclid"]},
        {"include":["*://*.youtube.com/*","*://youtu.be/*"],"exclude":[],"params":["si"]},
        {"include":["*://*/*"],"exclude":["*://*/*unsubscribe*"],"params":["mkt_tok"]}])"), "query filter parses");
    Expect(!rules.AddQueryFilter("{}") && !rules.AddQueryFilter("not json"), "bad query filter is refused");
    // A navigation with ?fbclid=1&id=2 reaches the server with ?id=2.
    ExpectEqual(rules.CleanNavigation("https://shop.example/item?fbclid=1&id=2", "https://social.example/feed"),
        std::string("https://shop.example/item?id=2"), "cross-site navigation is cleaned");
    ExpectEqual(rules.CleanNavigation("https://shop.example/item?fbclid=1&id=2", ""), std::string("https://shop.example/item?id=2"),
        "typed navigation is cleaned");
    ExpectEqual(rules.CleanNavigation("https://shop.example/item?fbclid=1", "https://www.shop.example/"), std::nullopt,
        "same-site navigation keeps its parameters");
    ExpectEqual(rules.CleanNavigation("https://shop.example/item?id=2", "https://social.example/"), std::nullopt, "nothing to clean");
    ExpectEqual(rules.CleanNavigation("https://www.youtube.com/watch?v=x&si=abc", "https://other.example/"),
        std::string("https://www.youtube.com/watch?v=x"), "site-scoped rule");
    ExpectEqual(rules.CleanNavigation("https://news.example/?si=abc", "https://other.example/"), std::nullopt, "site-scoped rule elsewhere");
    ExpectEqual(rules.CleanNavigation("https://mail.example/unsubscribe?mkt_tok=1", "https://other.example/"), std::nullopt,
        "mkt_tok is kept on unsubscribe links");
    // Sign-in and payment redirects keep what they carry (no listed names).
    ExpectEqual(rules.CleanNavigation("https://accounts.google.com/o/oauth2/auth?client_id=1&redirect_uri=https%3A%2F%2Fapp.example%2Fcb&state=s&scope=email",
        "https://app.example/"), std::nullopt, "Google OAuth untouched");
    ExpectEqual(rules.CleanNavigation("https://login.microsoftonline.com/common/oauth2/v2.0/authorize?client_id=1&response_type=code&nonce=n",
        "https://app.example/"), std::nullopt, "Microsoft sign-in untouched");
    ExpectEqual(rules.CleanNavigation("https://www.paypal.com/checkoutnow?token=EC-1&useraction=commit", "https://shop.example/"),
        std::nullopt, "PayPal untouched");
    ExpectEqual(rules.CleanNavigation("https://checkout.stripe.com/c/pay/cs_test_1#fid=abc", "https://shop.example/"), std::nullopt,
        "Stripe untouched");

    Expect(rules.AddCleanURLs(R"([{"include":["*://open.spotify.com/*"],"exclude":[],"params":["si"]}])"), "clean urls parse");
    Expect(rules.CleanForSharing("https://open.spotify.com/track/1?si=abc&context=x") == "https://open.spotify.com/track/1?context=x",
        "Copy Clean Link: Spotify si");
    Expect(rules.CleanForSharing("https://blog.example/post?utm_source=tw&utm_medium=social&page=2")
        == "https://blog.example/post?page=2", "Copy Clean Link: utm_*");
    const auto encoded = "https://blog.example/?%75tm_source=tw&id=a%26b&utm%5Fmedium=ad&%2575tm_id=1#utm_source";
    for (const Rules* lists : { static_cast<const Rules*>(&rules), static_cast<const Rules*>(nullptr) })
        Expect(ForSharing(lists, encoded) == "https://blog.example/?id=a%26b&%2575tm_id=1#utm_source",
            "Copy Clean Link matches encoded prefixes once and preserves values and fragments");
    Rules wildcard;
    Expect(wildcard.AddQueryFilter(R"([{"include":["*://*/*"],"params":["track_*"]}])"), "wildcard navigation rule");
    ExpectEqual(wildcard.CleanNavigation("https://shop.example/?track%5fid=x&sku=1&%74rack_id=y", "https://other.example/"),
        std::string("https://shop.example/?sku=1"), "encoded wildcard names on cross-site navigation");
    Expect(rules.CleanForSharing("https://www.youtube.com/watch?v=x&si=abc") == "https://www.youtube.com/watch?v=x",
        "Copy Clean Link: YouTube si (navigation list)");
    Expect(rules.CleanForSharing("about:blank") == "about:blank", "Copy Clean Link: other schemes untouched");
    // No name and password goes to anybody, with or without rules.
    for (const Rules* some : { static_cast<const Rules*>(&rules), static_cast<const Rules*>(nullptr) }) {
        Expect(ForSharing(some, "https://me:secret@intra.example:8443/a?utm_source=x&b=1#c@d") == "https://intra.example:8443/a?b=1#c@d",
            "shared: no name and password");
        Expect(ForSharing(some, "http://me@intra.example") == "http://intra.example", "shared: no name");
        for (const char* same : { "https://a.example", "https://a.example/@me/1?to=x@y.example&&c=%20&d#e@f", "https://a.example/?", "https://a.example/?q=a+b#",
                 "https://a.example?to=x@y.example", "mailto:x@y.example", "file://host/a@b", "about:blank", "" })
            Expect(ForSharing(some, same) == same, same);
    }

    // Copied addresses (#822): the setting or a private window decides.
    const std::string tracked = "https://blog.example/post?utm_source=tw&page=2#top", plain = "https://blog.example/post?page=2#top";
    Expect(CopiedAddress(&rules, tracked, true, false) == plain && CopiedAddress(&rules, tracked, false, true) == plain,
        "copied: clean with the setting on, and in private windows");
    Expect(CopiedAddress(nullptr, tracked, true, false) == plain, "copied: clean before the lists are there");
    Expect(CopiedAddress(&rules, tracked, false, false) == tracked && CopiedAddress(nullptr, tracked, false, false) == tracked,
        "copied: as it is with the setting off");
    for (const bool setting : { true, false })
        Expect(CopiedAddress(&rules, "https://me:secret@blog.example/a?b=1", setting, false) == "https://blog.example/a?b=1", "copied: no name and password");
    for (const auto* same : { "https://blog.example/post", "https://blog.example/post?", "https://blog.example/post?#", "https://blog.example/?a=&b&&c==d&",
             "https://blog.example/?a=1&a=1&a=2", "https://blog.example/?q=%7e%7E+x%20y&%75=%E4", "https://blog.example/?q=m\xc3\xbcnchen&x=a;b",
             "https://blog.example/a#?utm_source=x", "https://blog.example/#utm_source=x&b", "HTTPS://Blog.Example:443/%2e/?B=1",
             "https://blog.example/?my_utm_source=1", "file:///tmp/a?utm_source=x",
             "mailto:a@b.example?subject=utm_source", "summit:history", "", "not an address" })
        Expect(CopiedAddress(&rules, same, true, true) == same && CopiedAddress(&rules, same, false, false) == same, std::string("copied: unchanged: ") + same);

    Expect(rules.AddDebounce(R"([{"include":["*://go.redirectingat.com/*"],"exclude":[],"action":"redirect","param":"url"},
        {"include":["*://pvn.mediamarkt.de/trck/eclick/*"],"exclude":[],"action":"base64,redirect","param":"url64fb"},
        {"include":["*://*.cdn.ampproject.org/c/s/*"],"pref":"brave.de_amp.enabled","exclude":[],"prepend_scheme":"https","action":"regex-path","param":"^/c/s/(.*)$"},
        {"include":["*://y2u.be/*"],"exclude":[],"action":"regex-path-template","param":"^/([^/]+)$","redirect_url_template":"https://www.youtube.com/watch?v=$1"},
        {"include":["*://loop.example/*"],"exclude":[],"action":"redirect","param":"u"}])"), "debounce parses");
    std::string redirector;
    ExpectEqual(rules.Debounce("https://go.redirectingat.com/?id=1&url=https%3A%2F%2Fshop.example%2Fp%3Fx%3D1", true, &redirector),
        std::string("https://shop.example/p?x=1"), "redirect param");
    Expect(redirector == "go.redirectingat.com", "redirector host reported");
    ExpectEqual(rules.Debounce("https://pvn.mediamarkt.de/trck/eclick/1?url64fb=aHR0cHM6Ly9zaG9wLmV4YW1wbGUv", true),
        std::string("https://shop.example/"), "base64 redirect");
    ExpectEqual(rules.Debounce("https://news-example-com.cdn.ampproject.org/c/s/news.example.com/story.amp", true),
        std::string("https://news.example.com/story.amp"), "AMP cache");
    ExpectEqual(rules.Debounce("https://news-example-com.cdn.ampproject.org/c/s/news.example.com/story.amp", false), std::nullopt,
        "AMP rules off");
    ExpectEqual(rules.Debounce("https://y2u.be/abc", true), std::string("https://www.youtube.com/watch?v=abc"), "template");
    ExpectEqual(rules.Debounce("https://go.redirectingat.com/?url=javascript%3Aalert(1)", true), std::nullopt, "not http(s)");
    ExpectEqual(rules.Debounce("https://go.redirectingat.com/?url=https%3A%2F%2Fwww.redirectingat.com%2F", true), std::nullopt,
        "same site as the redirector");
    ExpectEqual(rules.Debounce("https://loop.example/?u=https%3A%2F%2Fgo.redirectingat.com%2F%3Furl%3Dhttps%253A%252F%252Fshop.example%252F", true),
        std::string("https://shop.example/"), "chains are followed");
    ExpectEqual(rules.Debounce("https://shop.example/?url=https%3A%2F%2Fother.example%2F", true), std::nullopt, "unlisted host");

    Expect(SameSite("https://a.bbc.co.uk/x", "http://www.bbc.co.uk") && !SameSite("https://a.example", "https://b.example"), "same site");

    // The lists Summit ships parse whole.
    if (argc > 1) {
        const std::filesystem::path directory(argv[1]);
        Rules shipped;
        std::string error;
        Expect(shipped.AddQueryFilter(Read(directory / "query-filter.json"), &error), "query-filter.json: " + error);
        Expect(shipped.AddQueryFilter(Read(directory / "summit-query-filter.json"), &error), "summit-query-filter.json: " + error);
        Expect(shipped.AddCleanURLs(Read(directory / "clean-urls.json"), &error), "clean-urls.json: " + error);
        Expect(shipped.AddDebounce(Read(directory / "debounce.json"), &error), "debounce.json: " + error);
        Expect(shipped.QueryRuleCount() >= 4 && shipped.CleanRuleCount() >= 40 && shipped.DebounceRuleCount() >= 40, "rule counts");
        ExpectEqual(shipped.CleanNavigation("https://shop.example/item?fbclid=1&id=2", "https://social.example/"),
            std::string("https://shop.example/item?id=2"), "shipped: fbclid");
        ExpectEqual(shipped.Debounce("https://www.google.com/amp/s/www.example.com/news/amp", true),
            std::string("https://www.example.com/news/amp"), "shipped: Google AMP viewer");
        Expect(shipped.CleanForSharing("https://www.amazon.com/dp/B000?ref_=nav&pd_rd_i=1&th=1") == "https://www.amazon.com/dp/B000",
            "shipped: Amazon");
        Expect(shipped.CleanForSharing("https://x.com/user/status/1?s=20&t=abc") == "https://x.com/user/status/1", "shipped: X");
        Expect(shipped.CleanForSharing("https://www.instagram.com/p/1/?igsh=abc") == "https://www.instagram.com/p/1/", "shipped: Instagram");
        Expect(shipped.CleanForSharing("https://youtu.be/abc?si=xyz") == "https://youtu.be/abc", "shipped: youtu.be si");
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "link privacy: all passed\n";
    return 0;
}

// Which http addresses go over https instead, in ordinary and Tor windows.
#include "core/Address.h"
#include "core/HttpsOnly.h"
#include "core/Profile.h"
#include <iostream>

using summit::HttpsOnly;
using Window = summit::HttpsOnly::Window;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    HttpsOnly rule;
    const auto to = [&](const std::string& url, Window window, bool chosen = false) {
        return rule.AddressInstead(url, window, chosen).value_or("as it is");
    };
    const std::string same = "as it is";

    // Ordinary windows: when it was chosen, and not for the local network.
    Expect(to("http://example.com/a?b#c", Window::Ordinary) == same, "not chosen");
    Expect(to("http://example.com/a?b#c", Window::Ordinary, true) == "https://example.com/a?b#c", "chosen");
    Expect(to("http://example.com", Window::Ordinary, true) == "https://example.com/", "an empty path is written out");
    Expect(to("http://example.com?q", Window::Ordinary, true) == "https://example.com/?q", "before a query too");
    Expect(to("HTTP://Example.com:8080/", Window::Ordinary, true) == "https://Example.com:8080/", "the port stays");
    for (const char* url : { "http://localhost/", "http://router/", "http://192.168.1.1/", "http://[::1]/", "http://nas.local/", "http://a.home.arpa/", "http://abc.onion/" })
        Expect(to(url, Window::Ordinary, true) == same, std::string("left alone: ") + url);

    // Tor windows: always, and only onion sites are left alone.
    for (const char* url : { "http://example.com/", "http://192.0.2.7/", "http://router/", "http://nas.local/", "http://notonion/", "http://example.com/a.onion", "http://x.onion.example.com/", "http://a.onion@example.com/" })
        Expect(to(url, Window::Tor) == "https://" + std::string(url).substr(7), std::string("over https in a Tor window: ") + url);
    for (const char* url : { "http://abc.onion/", "http://www.abc.onion:8080/x", "http://ABC.Onion/", "http://abc.onion./" })
        Expect(to(url, Window::Tor) == same, std::string("onion site: ") + url);
    for (const char* url : { "https://example.com/", "about:blank", "data:text/html,http://a.example/", "http://", "" })
        Expect(to(url, Window::Tor) == same, std::string("no http address: ") + url);

    // Continue counts for that host, in windows of the same kind only.
    rule.Allow("http://www.example.com/page", Window::Ordinary);
    Expect(to("http://WWW.example.com.:8080/other", Window::Ordinary, true) == same, "the host, however it is written");
    for (const char* url : { "http://example.com/", "http://img.example.com/", "http://a.www.example.com/", "http://example.org/" })
        Expect(to(url, Window::Ordinary, true) != same, std::string("no other host: ") + url);
    Expect(to("http://www.example.com/", Window::Tor) != same, "not in a Tor window");
    rule.Allow("http://example.net:8080/", Window::Tor);
    Expect(to("http://example.net/", Window::Tor) == same, "a Tor window's own");
    Expect(to("http://example.net/", Window::Ordinary, true) != same, "not in an ordinary window");
    rule.Forget("example.net");
    Expect(rule.Allowed("http://example.net/", Window::Tor), "forgetting a site is about ordinary windows");
    rule.WindowsClosed(Window::Tor);
    Expect(to("http://example.net/", Window::Tor) != same, "gone with the Tor windows");
    Expect(rule.Allowed("http://www.example.com/", Window::Ordinary), "and nothing else with it");
    // Private windows have their own, too.
    Expect(!rule.Allowed("http://www.example.com/", Window::Private), "an ordinary window's Continue is not a private one's");
    rule.Allow("http://example.info/", Window::Private);
    Expect(rule.Allowed("http://example.info/", Window::Private) && !rule.Allowed("http://example.info/", Window::Ordinary)
        && !rule.Allowed("http://example.info/", Window::Tor), "a private window's Continue counts there only");
    rule.WindowsClosed(Window::Tor);
    Expect(rule.Allowed("http://example.info/", Window::Private), "and stays when the Tor windows close");
    rule.WindowsClosed(Window::Private);
    Expect(!rule.Allowed("http://example.info/", Window::Private), "gone with the private windows");
    rule.WindowsClosed(Window::Ordinary);
    Expect(rule.Allowed("http://www.example.com/", Window::Ordinary), "an ordinary window's stays until Summit quits");
    rule.Allow("http://img.example.com/", Window::Ordinary);
    rule.Allow("http://example.org/", Window::Ordinary);
    rule.Forget("example.com");
    Expect(!rule.Allowed("http://www.example.com/", Window::Ordinary) && !rule.Allowed("http://img.example.com/", Window::Ordinary), "taken back for all hosts of the site");
    Expect(rule.Allowed("http://example.org/", Window::Ordinary), "and for no other site");
    rule.Allow("http://192.0.2.7/", Window::Tor);
    Expect(to("http://192.0.2.7/x", Window::Tor) == same && to("http://192.0.2.8/", Window::Tor) != same, "an address is a site of its own");
    for (const char* url : { "http://router/", "http://co.uk/", "http://localhost/" }) {
        rule.Allow(url, Window::Tor);
        Expect(to(url, Window::Tor) == same, std::string("Continue counts, no loop: ") + url);
    }
    rule.WindowsClosed(Window::Tor);
    Expect(to("http:///x", Window::Tor) != same, "an address that cannot be read is no exception");
    rule.Allow("not an address", Window::Tor);
    Expect(!rule.Allowed("", Window::Tor), "nothing for no site");

    // https that leads back to http ends, whichever way it goes round.
    summit::HttpsOnlyRounds rounds;
    Expect(rounds.Another("https://a.example/") && !rounds.Another("https://a.example/"), "straight back");
    Expect(!rounds.Another("https://a.example/"), "and again");
    rounds.Reset();
    Expect(rounds.Another("https://a.example/"), "a new start");
    Expect(rounds.Another("https://b.example/") && rounds.Another("https://a.example/") && rounds.Another("https://b.example/")
        && !rounds.Another("https://a.example/"), "by way of another site");
    rounds.Reset();
    int loads = 0;
    while (loads < 100 && rounds.Another("https://a.example/" + std::to_string(loads))) ++loads;
    Expect(loads == 20, "an address that changes each time");

    if (!failures) std::cout << "https only: all passed\n";
    // Files.
    using summit::SecureFile;
    using Next = SecureFile::Next;
    {
        HttpsOnly rule;
        SecureFile tor("http://example.com/f.zip", Window::Tor, false);
        Expect(tor.Start(rule) == "https://example.com/f.zip" && tor.Upgraded(), "a file in a Tor window: https first");
        Expect(tor.Failed(true) == Next::Nothing, "a file the server refused is not asked for over http");
        Expect(tor.Failed(false) == Next::Ask && tor.AskedHost() == "example.com", "no https: a question");
        Expect(tor.Start(rule) == "https://example.com/f.zip", "and https again without an answer to it");
        tor.Failed(false);
        tor.Allow();
        Expect(tor.Start(rule) == "http://example.com/f.zip" && !tor.Upgraded(), "http after a yes");
        Expect(tor.Failed(false) == Next::Nothing, "and then it has failed");
        Expect(tor.Redirect(rule, "http://example.com/g.zip"), "the host that was allowed");
        Expect(!tor.Redirect(rule, "http://files.example.net/g.zip") && tor.AskedHost() == "files.example.net", "another host is asked about");
        Expect(rule.AddressInstead("http://example.com/", Window::Tor, false).has_value(), "a yes is for the file, not for the site's pages");

        SecureFile sent("https://example.com/get", Window::Tor, false);
        Expect(sent.Start(rule) == "https://example.com/get" && !sent.Upgraded(), "https as it is");
        Expect(sent.Redirect(rule, "https://b.example/") && !sent.Redirect(rule, "http://b.example/"), "sent on to http: a question");
        sent.Allow();
        Expect(sent.Start(rule) == "https://example.com/get" && sent.Redirect(rule, "http://b.example/"), "a yes lets it go there");
        Expect(sent.Failed(false) == Next::Nothing, "an https address that fails is not tried over http");
        SecureFile onion("http://abc.onion/f", Window::Tor, false);
        Expect(onion.Start(rule) == "http://abc.onion/f" && onion.Redirect(rule, "http://def.onion/"), "onion sites");

        SecureFile only("http://example.com/f", Window::Ordinary, true);
        Expect(only.Start(rule) == "https://example.com/f" && only.Failed(false) == Next::Ask, "HTTPS-Only asks too");
        SecureFile plain("http://example.com/f", Window::Ordinary, false);
        Expect(plain.Start(rule) == "https://example.com/f" && plain.Failed(false) == Next::LoadHttp, "otherwise http without a question");
        Expect(plain.Start(rule) == "http://example.com/f" && plain.Failed(false) == Next::Nothing, "once");
        Expect(plain.Redirect(rule, "http://b.example/"), "and redirects as they are");
        SecureFile moved("http://example.com/f", Window::Ordinary, false);
        Expect(moved.Start(rule) == "https://example.com/f" && moved.Redirect(rule, "https://b.example/f") && !moved.Upgraded(), "sent on: its https has answered");
        Expect(moved.Failed(false) == Next::Nothing, "the next host failed: the first is not asked over http");
        Expect(moved.Start(rule) == "https://example.com/f" && moved.Failed(false) == Next::LoadHttp, "Try Again begins anew");
        SecureFile asked("http://example.com/f", Window::Tor, false);
        asked.Start(rule);
        Expect(asked.Redirect(rule, "https://b.example/f") && asked.Failed(false) == Next::Nothing, "nor is there a question about it");
        Expect(SecureFile("http://example.com:8080/f", Window::Ordinary, false).Start(rule) == "http://example.com:8080/f", "a port of its own");
        Expect(SecureFile("http://example.com/f:1", Window::Ordinary, false).Start(rule) == "https://example.com/f:1", "a colon in the path is no port");
        Expect(SecureFile("http://example.com:8080/f", Window::Ordinary, true).Start(rule) == "https://example.com:8080/f", "HTTPS-Only: with a port too");
        Expect(SecureFile("http://192.168.1.1/f", Window::Ordinary, true).Start(rule) == "http://192.168.1.1/f", "the local network");
        rule.Allow("http://example.com/", Window::Tor);
        Expect(SecureFile("http://example.com/f", Window::Tor, false).Start(rule) == "http://example.com/f", "a host with a Continue, as its pages");
        Expect(SecureFile("http://dl.example.com/f", Window::Tor, false).Start(rule) == "https://dl.example.com/f", "not another host of the site");
    }

    // An address without a scheme goes over https first, with a way back (#1016).
    {
        using namespace summit;
        const auto load = [](const char* typed, bool mayUseHttp = true) { return AddressToLoad(ResolveAddress(typed), mayUseHttp); };
        Expect(load("example.com") == "http://example.com", "typed without a scheme");
        Expect(load("example.com/a?b=c:d") == "http://example.com/a?b=c:d", "a colon in the path is no port");
        Expect(load("example.com", false) == "https://example.com", "https first is off, or the host has https");
        Expect(load("example.com:8443/a") == "https://example.com:8443/a", "a port of its own");
        Expect(load("https://example.com/") == "https://example.com/", "typed as https");
        Expect(load("http://example.com/") == "http://example.com/", "typed as http");
        Expect(load("192.168.1.1") == "http://192.168.1.1", "the local network");
        Expect(load("two words") == ResolveAddress("two words").url, "a search");
        Expect(ResolveAddress("example.com").url == "https://example.com", "kept as https elsewhere");

        Profile profile;
        profile.history.push_back({"https://www.example.com/a", "A", 1});
        profile.history.push_back({"http://plain.example/", "P", 1});
        Expect(profile.OpenedOverHttps("https://www.example.com"), "the host has had https");
        Expect(profile.OpenedOverHttps("https://WWW.example.com/b?c"), "whatever its page");
        Expect(!profile.OpenedOverHttps("https://example.com/"), "another host of the site");
        Expect(!profile.OpenedOverHttps("https://plain.example/"), "opened over http only");
        Expect(!profile.OpenedOverHttps(""), "no address");

        Expect(AddressToTryAgain("http://example.com/a?b", "https://example.com/a?b") == "http://example.com/a?b", "what was asked for");
        Expect(AddressToTryAgain("http://example.com", "https://example.com/") == "http://example.com", "an empty path");
        Expect(AddressToTryAgain("http://example.com:80/", "https://example.com/") == "http://example.com:80/", "the port of the scheme");
        Expect(AddressToTryAgain("http://example.com/#x", "https://example.com/") == "http://example.com/#x", "a place in the page");
        Expect(AddressToTryAgain("https://example.com/", "https://example.com/") == "https://example.com/", "asked for as https");
        Expect(AddressToTryAgain("http://example.com/", "https://example.com/login") == "https://example.com/login", "led to another page");
        Expect(AddressToTryAgain("http://example.com/", "https://www.example.com/") == "https://www.example.com/", "led to another host");
        Expect(AddressToTryAgain("http://example.com/", "https://example.com:8443/") == "https://example.com:8443/", "led to another port");
        Expect(AddressToTryAgain("http://example.com/", "http://example.com/") == "http://example.com/", "failed as http");
        Expect(AddressToTryAgain("", "https://example.com/") == "https://example.com/", "nothing known");
        Expect(AddressToTryAgain("http://", "https://") == "http://", "no host");
    }

    return failures ? 1 : 0;
}

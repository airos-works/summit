// Which http addresses go over https instead, in ordinary and Tor windows.
#include "core/HttpsOnly.h"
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

    // Continue counts for the site, in windows of the same kind only.
    rule.Allow("http://www.example.com/page", Window::Ordinary);
    Expect(to("http://img.example.com/", Window::Ordinary, true) == same, "the whole site");
    Expect(to("http://example.org/", Window::Ordinary, true) != same, "no other site");
    Expect(to("http://www.example.com/", Window::Tor) != same, "not in a Tor window");
    rule.Allow("http://example.net:8080/", Window::Tor);
    Expect(to("http://example.net/", Window::Tor) == same, "a Tor window's own");
    Expect(to("http://example.net/", Window::Ordinary, true) != same, "not in an ordinary window");
    rule.Forget("example.net");
    Expect(rule.Allowed("http://example.net/", Window::Tor), "forgetting a site is about ordinary windows");
    rule.TorWindowsClosed();
    Expect(to("http://example.net/", Window::Tor) != same, "gone with the Tor windows");
    Expect(rule.Allowed("http://example.com/", Window::Ordinary), "and nothing else with it");
    rule.Forget("example.com");
    Expect(!rule.Allowed("http://www.example.com/", Window::Ordinary), "taken back");
    rule.Allow("http://192.0.2.7/", Window::Tor);
    Expect(to("http://192.0.2.7/x", Window::Tor) == same && to("http://192.0.2.8/", Window::Tor) != same, "an address is a site of its own");
    for (const char* url : { "http://router/", "http://co.uk/", "http://localhost/" }) {
        rule.Allow(url, Window::Tor);
        Expect(to(url, Window::Tor) == same, std::string("Continue counts, no loop: ") + url);
    }
    rule.TorWindowsClosed();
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
    return failures ? 1 : 0;
}

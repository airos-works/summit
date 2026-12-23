// The question of servers that want a name and password (core/HttpSignIn.h).
#include "core/HttpSignIn.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::httpsignin;

int main()
{
    const Request plain { "router.example.com", 80, "Router", false, false, true, false };
    CHECK(Server(plain) == "router.example.com");
    CHECK(Heading(plain) == "router.example.com asks you to sign in");
    CHECK(Lines(plain).size() == 2 && Lines(plain)[0] == "It says: “Router”" && Lines(plain)[1].find("not encrypted") != std::string::npos);
    Request secure { "nas.example.com", 8443, "", false, true, true, true };
    CHECK(Server(secure) == "nas.example.com:8443");
    CHECK(Lines(secure).size() == 1 && Lines(secure)[0].find("not accepted") != std::string::npos);
    secure.port = 443;
    CHECK(Server(secure) == "nas.example.com");
    const Request proxy { "proxy.example.net", 3128, "", true, false, true, false };
    CHECK(Heading(proxy) == "The proxy proxy.example.net:3128 asks you to sign in");
    CHECK(Server({ "::1", 8080 }) == "[::1]:8080");
    // The server's words cannot make lines or turn the text around.
    Request words = plain;
    words.realm = "a\nb\xE2\x80\xAE" "c";
    CHECK(Lines(words)[0].find('\n') == std::string::npos && Lines(words)[0].find("\xE2\x80\xAE") == std::string::npos);

    // Its own page and those of its site, not a picture on another's.
    CHECK(Asks(plain, "http://router.example.com/admin"));
    CHECK(Asks(plain, "https://www.example.com/"));
    CHECK(!Asks(plain, "https://bank.test/"));
    CHECK(!Asks(plain, "about:blank"));
    CHECK(!Asks(plain, ""));
    CHECK(!Asks({}, "http://router.example.com/"));
    CHECK(Asks(proxy, "https://bank.test/"));
    CHECK(Asks({ "192.0.2.1", 80 }, "http://192.0.2.1/x"));
    CHECK(!Asks({ "192.0.2.1", 80 }, "http://192.0.3.1/x"));

    CHECK(SameSpace(plain, plain));
    CHECK(!SameSpace(plain, secure));
    words = plain;
    words.realm = "Other";
    CHECK(!SameSpace(plain, words));

    std::string url = "http://me%40x:p%3Aw@Router.example.com:80/a?b@c";
    auto taken = TakeFromAddress(url);
    CHECK(taken && url == "http://Router.example.com:80/a?b@c");
    CHECK(taken && taken->user == "me@x" && taken->password == "p:w" && taken->server == "router.example.com");
    CHECK(taken && Fills(*taken, plain));
    CHECK(taken && !Fills(*taken, secure));
    CHECK(taken && !Fills(*taken, proxy));
    Request again = plain;
    again.failed = true;
    CHECK(taken && !Fills(*taken, again));
    url = "https://name@site.example/";
    taken = TakeFromAddress(url);
    CHECK(taken && taken->user == "name" && taken->password.empty() && url == "https://site.example/");
    for (std::string none : { "https://site.example/a@b", "https://site.example?x=a@b", "mailto:a@b", "https://site.example\\a@b", "", "http://" }) {
        const auto before = none;
        CHECK(!TakeFromAddress(none) && none == before);
    }
    if (!failures) std::puts("HTTP sign-in: all passed");
    return failures ? 1 : 0;
}

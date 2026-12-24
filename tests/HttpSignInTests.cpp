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
    CHECK(CancelledText({ "proxy.example.com", 3128, "", true }) == "The proxy proxy.example.com:3128 lets pages through only after you sign in. This page was not loaded.");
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
    // A proxy's saved account (#882).
    using Step = ProxySignIns::Step;
    {
        ProxySignIns signIns;
        // One tries it, the others wait; when it is refused all ask, and it is not used again.
        CHECK(signIns.Next("p", "1", 0, true, 1000) == Step::Try);
        CHECK(signIns.Next("p", "1", 0, true, 1001) == Step::Wait);
        CHECK(signIns.Next("p", "2", 0, true, 1300) == Step::Wait);
        CHECK(signIns.Next("other", "1", 0, true, 1300) == Step::Try);
        CHECK(!signIns.Refused("p"));
        CHECK(signIns.Next("p", "1", 1, true, 1400) == Step::Ask);
        CHECK(signIns.Refused("p") && !signIns.Refused("other"));
        CHECK(signIns.Next("p", "1", 0, true, 1500) == Step::Ask);
        CHECK(signIns.Next("p", "2", 0, true, 90000) == Step::Ask);
        // Cancel: for this page and this proxy, until the tab loads anew.
        signIns.Cancel("p", "1");
        CHECK(signIns.Next("p", "1", 0, true, 1600) == Step::Leave && signIns.Cancelled("p", "1"));
        CHECK(signIns.Next("p", "1", 1, true, 1600) == Step::Leave);
        CHECK(signIns.Next("p", "2", 0, true, 1600) == Step::Ask);
        CHECK(signIns.Next("p", "11", 0, true, 1600) == Step::Ask);
        signIns.Cancel("p", "11");
        signIns.PageGone("1");
        CHECK(signIns.Next("p", "1", 0, true, 1700) == Step::Ask);
        CHECK(signIns.Cancelled("p", "11"));
        // Typed: the account saved then is tried by one request again.
        CHECK(!signIns.TypedAccount("p"));
        signIns.Typed("p", "11", ProxySignIns::Account { "ann", "one" });
        CHECK((signIns.TypedAccount("p") == ProxySignIns::Account { "ann", "one" }) && !signIns.TypedAccount("q"));
        CHECK(!signIns.Refused("p") && !signIns.Cancelled("p", "11"));
        CHECK(signIns.Next("p", "1", 0, true, 2000) == Step::Try);
        CHECK(signIns.Next("p", "1", 0, true, 2100) == Step::Wait);
        // No refusal for a while: nobody waits any longer, until the next one.
        CHECK(signIns.Next("p", "1", 0, true, 2000 + ProxySignIns::kTry) == Step::Try);
        CHECK(signIns.Next("p", "2", 0, true, 4001) == Step::Try);
        CHECK(signIns.Next("p", "2", 1, true, 4002) == Step::Ask);
        CHECK(!signIns.TypedAccount("p"));
        // Typed in a private window: not kept.
        signIns.Typed("private p", "3", std::nullopt);
        CHECK(!signIns.TypedAccount("private p"));
        // Nothing saved: always the question.
        ProxySignIns none;
        CHECK(none.Next("p", "1", 0, false, 0) == Step::Ask && none.Next("p", "1", 1, false, 1) == Step::Ask);
    }
    if (!failures) std::puts("HTTP sign-in: all passed");
    return failures ? 1 : 0;
}

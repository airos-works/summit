// Links for other programs (core/ExternalLinks.h).
#include "core/ExternalLinks.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::externallinks;

int main()
{
    for (const char* url : { "mailto:a@b.example", "tel:+12345", "zoommtg://zoom.example/join?confno=1", "msteams:/l/meetup", "web+test:x" }) CHECK(MayHandOn(url));
    for (const char* url : { "http://a.example/", "file:///etc/passwd", "javascript:alert(1)", "JavaScript:alert(1)", "data:text/html,x", "about:blank", "blob:x",
             "search-ms:query=x", "SEARCH-MS:query=x", "ms-msdt:/id", "ms-officecmd:x", "shell:startup", "vbscript:x", "summit:home", "summit-extension:x",
             "webkit-extension://x", "ws://x", "view-source:x", "ie.http:x", "no scheme", "", "mailto:a\nb" }) CHECK(!MayHandOn(url));
    CHECK(!MayHandOn("mailto:" + std::string(3000, 'x'), 2048));
    // Not a page's address either: it is refused, not loaded.
    CHECK(Is("search-ms:query=x") && !Is("https://a.example/"));

    summit::Profile profile;
    const std::string site = "https://a.example";
    Request click { "mailto", site, true };
    CHECK(Decide(click, profile) == Answer::Ask);
    CHECK(profile.AllowExternalApplication("mailto", site, true));
    CHECK(Decide(click, profile) == Answer::Open);
    auto request = click;
    request.scheme = "tel";
    CHECK(Decide(request, profile) == Answer::Ask);
    request = click;
    request.origin = "https://b.example";
    CHECK(Decide(request, profile) == Answer::Ask);
    request = click;
    request.privateWindow = true;
    CHECK(Decide(request, profile) == Answer::Ask && Option(request).empty());
    request = click;
    request.otherFrame = true;
    CHECK(Decide(request, profile) == Answer::Ask && Option(request).empty());
    // Without a click: one question, never at once.
    request = click;
    request.gesture = false;
    CHECK(Decide(request, profile) == Answer::Ask);
    request.asked = true;
    CHECK(Decide(request, profile) == Answer::Refuse);
    request.asked = false;
    request.otherFrame = true;
    CHECK(Decide(request, profile) == Answer::Refuse);
    request.otherFrame = false;
    request.shown = false;
    CHECK(Decide(request, profile) == Answer::Refuse);
    request = click;
    request.scheme = "search-ms";
    CHECK(Decide(request, profile) == Answer::Refuse);
    // Typed.
    request = { "mailto", "", true };
    CHECK(Decide(request, profile) == Answer::Ask && Option(request).empty());

    CHECK(ForProgram("mailto:a@b.example?subject=x%20y&body=z") == "mailto:a@b.example?subject=x%20y&body=z");
    CHECK(ForProgram("x:a\" --flag \"b") == "x:a%22%20--flag%20%22b");
    CHECK(ForProgram("x:a|b\\c^d`") == "x:a%7Cb%5Cc%5Ed%60");
    CHECK(ForProgram("x:\xC3\xA9") == "x:%C3%A9");

    CHECK(Text(site, "Mail", "mailto:a@b") == "https://a.example wants to open a link in Mail.\n\nmailto:a@b");
    CHECK(Text("", "Mail", "mailto:a@b").starts_with("Open this link in Mail?"));
    CHECK(Option(click) == "Always allow https://a.example to open mailto: links");
    if (!failures) std::puts("External links: all passed");
    return failures ? 1 : 0;
}

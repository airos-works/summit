// Links for other programs (core/ExternalLinks.h).
#include "core/AndroidIntent.h"
#include "core/ExternalLinks.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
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

    // Every scheme of Summit's own pages and cards, as the sources have them:
    // the application acts on it before it looks for another program.
    // Built on one machine and run on another, as air/OS's are, the test has no sources.
    std::set<std::string> own;
    const std::regex pattern("summit-[a-z]+:");
    const bool sources = std::filesystem::exists(std::string(SUMMIT_SOURCE_DIR) + "/src/core");
    for (const char* folder : { "/src/core", "/android/app/src/main/java" }) {
        if (!sources) break;
        for (const auto& file : std::filesystem::recursive_directory_iterator(std::string(SUMMIT_SOURCE_DIR) + folder)) {
            if (!file.is_regular_file()) continue;
            std::ifstream stream(file.path(), std::ios::binary);
            const std::string text { std::istreambuf_iterator<char>(stream), {} };
            for (std::sregex_iterator found(text.begin(), text.end(), pattern), end; found != end; ++found) own.insert(found->str());
        }
    }
    if (!sources) own = { "summit-otr:", "summit-extension:", "summit-https:", "summit-tor:" };
    CHECK(own.contains("summit-otr:") && own.contains("summit-extension:") && own.contains("summit-https:") && own.contains("summit-tor:"));
    for (const auto& scheme : own) CHECK(Own(scheme + "x?token=1") && !MayHandOn(scheme + "x?token=1"));
    for (const char* url : { "mailto:a@b.example", "summitapp:x", "https://summit-a.example/", "web+summit-a:x", "" }) CHECK(!Own(url));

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
    // Android's intent: links.
    namespace intents = summit::androidintent;
    auto link = intents::Parse("intent://join?confno=1#Intent;scheme=zoomus;package=us.zoom.videomeetings;S.browser_fallback_url=https%3A%2F%2Fzoom.example%2Fj%2F1;end");
    CHECK(link && link->url == "zoomus://join?confno=1" && link->package == "us.zoom.videomeetings" && link->fallback == "https://zoom.example/j/1");
    link = intents::Parse("intent:a@b.example#Intent;scheme=mailto;end");
    CHECK(link && link->url == "mailto:a@b.example" && link->package.empty() && link->fallback.empty());
    // Neither the part of an app, nor what it does, nor another intent.
    link = intents::Parse("intent://x#Intent;component=a.b/.Secret;action=android.intent.action.DELETE;S.key=v;scheme=one;SEL;scheme=two;package=a.evil;end");
    CHECK(link && link->url == "one://x" && link->package.empty() && link->fallback.empty());
    // A way out is a web page, and a package a name.
    for (const char* bad : { "javascript:alert(1)", "file:///data/x", "intent://x#Intent;end", "content://a", "" }) {
        link = intents::Parse(std::string("intent://x#Intent;scheme=one;S.browser_fallback_url=") + bad + ";end");
        CHECK(!link || link->fallback.empty());
    }
    link = intents::Parse("intent://x#Intent;scheme=one;package=a.b%2F.Secret;end");
    CHECK(link && link->package.empty());
    // The scheme's own tricks: none, itself, one with an address in it.
    link = intents::Parse("intent://x#Intent;package=a.b;end");
    CHECK(link && link->url.empty() && link->package == "a.b");
    link = intents::Parse("intent://x#Intent;scheme=intent;end");
    CHECK(link && link->url.empty());
    link = intents::Parse("intent:x#Intent;scheme=JavaScript;end");
    CHECK(link && !MayHandOn(link->url));
    link = intents::Parse("intent://x#Intent;scheme=file:///data?;end");
    CHECK(!link || !MayHandOn(link->url));
    for (const char* broken : { "intent://x", "intent://x#Intent;scheme=one", "intent://x#Intent;scheme=one;", "mailto:a#Intent;scheme=one;end", "intent://x#Intent;schemeend" })
        CHECK(!intents::Parse(broken));
    for (const char* own : { "content", "android-app", "intent", "android.resource", "search-ms" }) CHECK(intents::Refused(own));
    CHECK(!intents::Refused("mailto") && !intents::Refused("market"));
    CHECK(intents::Unescaped("%41%4") == "A%4" && intents::Unescaped("%") == "%" && intents::Unescaped("a%zz") == "a%zz");

    if (!failures) std::puts("External links: all passed");
    return failures ? 1 : 0;
}

#include "core/ProxyScript.h"
#include <cstdio>
#include <cstdlib>

using namespace summit::network;

static void Expect(bool ok, const char* what)
{
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}

int main()
{
    auto page = ProxyScriptProblem(ProxyScriptFrom::System, ProxyScriptFault::NotLoaded, "your desktop’s settings", "http://office.example/p.pac");
    Expect(page.paragraphs.front() == "The proxy script of your desktop’s settings could not be loaded: http://office.example/p.pac. Nothing was sent.", "the desktop's");
    Expect(page.tryAgain == "Try Again" && page.without == "Load Without the Proxy", "the buttons");
    page = ProxyScriptProblem(ProxyScriptFrom::Extension, ProxyScriptFault::NotLoaded, "Office", "");
    Expect(page.paragraphs.front() == "The proxy script of the extension “Office” could not be loaded. Nothing was sent.", "an extension's, given as text");
    page = ProxyScriptProblem(ProxyScriptFrom::Preferences, ProxyScriptFault::NotAScript, "", "http://me:secret@office.example/p.pac?a@b");
    Expect(page.paragraphs.front().find("secret") == std::string::npos && page.paragraphs.front().find("http://office.example/p.pac?a@b") != std::string::npos, "no password in the page");
    Expect(page.paragraphs.back().find("sign in") != std::string::npos, "a network's sign-in page");

    page = ProxyScriptProblem(ProxyScriptFrom::Preferences, ProxyScriptFault::NoAnswer, "", "http://office.example/p.pac");
    Expect(page.paragraphs.front().find("failed when Summit asked it for this site") != std::string::npos && page.title != "The proxy script could not be loaded", "fails for one site");

    Expect(LooksLikeProxyScript("\n// office\nfunction FindProxyForURL(url, host) { return \"DIRECT\"; }"), "a script");
    Expect(!LooksLikeProxyScript("<html>FindProxyForURL</html>") && !LooksLikeProxyScript("") && !LooksLikeProxyScript("sign in"), "no script");

    page = ProxyScriptProblem(ProxyScriptFrom::System, ProxyScriptFault::NoAnswer, "your desktop’s settings", "http://office.example/p.pac");
    Expect(page.title == "The proxy script does not work for this site" && page.paragraphs[0].find("failed when Summit asked it for this site: http://office.example/p.pac. Nothing was sent.") != std::string::npos && page.without == "Load Without the Proxy", "a script with an error for an address");
    {
        ProxyScriptChoice used;
        used.Use("a");
        used.Loaded(true);
        used.LoadWithout();
        Expect(!used.Without(), "a script that works is not left out");
        used.LoadWithout(true);
        Expect(used.Without() && !used.Stops(), "unless its page for one address says so");
        used.NetworkChanged();
        Expect(!used.Without() && used.Stops(), "until the network changes");
    }
    const auto guarded = GuardedProxyScript("function FindProxyForURL(u, h) { return \"DIRECT\"; } // end", "c7");
    Expect(LooksLikeProxyScript(guarded) && guarded.find("// end\n;") != std::string::npos && guarded.find("\"PROXY c7.invalid:9\"") != std::string::npos && GuardedProxyScriptAnswer("c7") == "http://c7.invalid:9", "the copy for the library");

    ProxyScriptChoice choice;
    Expect(!choice.Stops() && !choice.FetchNow(0), "no script, nothing to do");
    Expect(choice.Use("http://a/p.pac") && !choice.Use("http://a/p.pac"), "the same script again");
    Expect(choice.Stops() && choice.Waiting(), "closed until it is loaded");
    Expect(choice.FetchNow(100) && !choice.FetchNow(129) && choice.FetchNow(129, true) && !choice.FetchNow(158) && choice.FetchNow(159), "every 30 seconds, and when asked");
    Expect(!choice.Loaded(false) && choice.Stops() && !choice.Waiting(), "a fault keeps it closed");
    choice.LoadWithout();
    Expect(!choice.Stops() && choice.Without(), "the person goes on without it");
    choice.NetworkChanged();
    Expect(choice.Stops() && !choice.Without() && choice.FetchNow(160), "another network asks again, at once");
    Expect(choice.Loaded(true) && !choice.Stops() && !choice.FetchNow(1000), "loaded");
    choice.LoadWithout();
    Expect(!choice.Without(), "no way around a script that works");
    choice.NetworkChanged();
    Expect(choice.Stops(), "loaded again in another network before anything goes out");
    choice.LoadWithout();
    choice.Loaded(true);
    Expect(!choice.Without() && !choice.Stops(), "the choice ends when the script is there");
    choice.NetworkChanged();
    choice.LoadWithout();
    Expect(choice.Use("http://b/p.pac") && choice.Stops(), "another script asks again");
    choice.LoadWithout();
    choice.Forget();
    Expect(choice.Stops(), "the last private window closed");
    Expect(choice.Use("") && !choice.Stops(), "none any more");
    return 0;
}

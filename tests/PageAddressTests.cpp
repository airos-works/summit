// The address field follows the page that is shown (core/PageAddress.h).
#include "core/PageAddress.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

namespace {

const std::string A = "https://a.example/page", B = "https://b.example/", C = "https://c.example/";

// A tab as a shell keeps it.
struct Tab {
    summit::PageAddress state;
    std::string page;
    const std::string& Shown() const { return state.EnteredAddress().empty() ? page : state.EnteredAddress(); }
    void Report(const std::string& address, bool loading)
    {
        if (auto now = state.Reported(page, address, loading))
            page = *now;
    }
    void Load(const std::string& address) // the app's own
    {
        Report(address, true);
        state.AppLoads(address);
    }
    void Enter(const std::string& address)
    {
        Load(address);
        state.Entered(address);
    }
    void Start(const std::string& address, bool history = false)
    {
        state.Decided(address, false, history);
        state.Started();
    }
    void Redirect(const std::string& address)
    {
        state.Decided(address, true, false);
        Report(address, true);
    }
    void Commit(const std::string& address) { page = state.Committed(address); }
    void Finish()
    {
        state.Idle();
        Report(page, false);
        CHECK(state.Ended());
    }
    // Stopped or failed: the engine names the page again.
    void Stop(const std::string& address)
    {
        state.Idle();
        Report(address, false);
        CHECK(!state.Ended());
    }
};

Tab On(const std::string& address)
{
    Tab tab;
    tab.Enter(address);
    tab.Start(address);
    tab.Commit(address);
    tab.Finish();
    return tab;
}

} // namespace

int main()
{
    {
        // A new tab's first load is stopped (#821): the address stays, also
        // that of a redirect's start, and Reload loads it.
        Tab tab;
        tab.Enter(B);
        CHECK(tab.state.UnshownAddress() == B);
        tab.Start(B);
        tab.Stop("");
        CHECK(!tab.state.HasPage() && tab.state.UnshownAddress() == B);
        CHECK(summit::AddressToLoad("", !tab.state.HasPage(), tab.state.UnshownAddress()) == B);
        // Another address is tried, and comes.
        tab.Enter(A);
        tab.Start(A);
        tab.Commit(A);
        tab.Finish();
        CHECK(tab.state.HasPage() && tab.state.UnshownAddress().empty());
        // With a page, Stop goes back to it, and Reload is the engine's.
        tab.Enter(C);
        tab.Start(C);
        tab.Stop(A);
        CHECK(tab.Shown() == A && tab.state.UnshownAddress().empty());
        CHECK(summit::AddressToLoad("", !tab.state.HasPage(), tab.page).empty());
        // F5 while the person's own load goes on: that one again (#812).
        CHECK(summit::AddressToLoad(C, false, A) == C);
        CHECK(summit::AddressToLoad("", true, A) == A);
        // A blank page another page opened is a page.
        Tab opened;
        opened.Report("about:blank", false);
        CHECK(opened.state.HasPage() && opened.state.UnshownAddress().empty());
        // What a front end calls it until its own page is there.
        CHECK(summit::OpenedTabAddress(true, B) == "about:blank");
        CHECK(summit::OpenedTabAddress(true, "") == "about:blank");
        CHECK(summit::OpenedTabAddress(false, B) == B);
        CHECK(summit::OpenedTabAddress(false, "") == "about:blank");
        // Its page starts, is sent on, and is stopped, or sends nothing (204).
        opened.Report(summit::OpenedTabAddress(true, B), false);
        opened.Start(B);
        CHECK(opened.Shown() == "about:blank");
        opened.Redirect(C);
        CHECK(opened.Shown() == "about:blank");
        opened.Stop("about:blank");
        CHECK(opened.Shown() == "about:blank" && opened.state.UnshownAddress().empty());
        opened.Start(C);
        opened.Commit(C);
        CHECK(opened.Shown() == C);
    }
    {
        auto tab = On(A);
        CHECK(tab.page == A && tab.Shown() == A && tab.state.HasPage());
        // The page goes elsewhere, and a redirect while it waits.
        tab.Start(B);
        CHECK(tab.Shown() == A);
        tab.Redirect(C);
        CHECK(tab.Shown() == A && tab.page == A);
        tab.Stop(A);
        CHECK(tab.Shown() == A);
        tab.Start(B);
        tab.Redirect(C);
        tab.Commit(C);
        CHECK(tab.Shown() == C && tab.page == C);
    }
    {
        // Entered: shows at once; the page's address stays the page's.
        auto tab = On(A);
        tab.Enter(B);
        CHECK(tab.Shown() == B && tab.page == A);
        tab.Start(B);
        tab.Redirect(C);
        CHECK(tab.Shown() == B && tab.page == A);
        tab.Stop(A);
        CHECK(tab.Shown() == A && tab.page == A);
        // The page starts a newer load.
        tab.Enter(B);
        tab.Start(B);
        tab.state.Ended();
        tab.Start(C);
        CHECK(tab.Shown() == A && tab.page == A);
        // Entered while the page's own load waits: the cancelled one's end
        // does not take it away.
        tab.Enter(B);
        tab.state.Ended();
        CHECK(tab.Shown() == B);
        tab.Start(B);
        tab.Commit(B);
        CHECK(tab.Shown() == B && tab.page == B && tab.state.EnteredAddress().empty());
    }
    {
        // A load the app starts for the page is not the person's.
        auto tab = On(A);
        tab.Load(B);
        CHECK(tab.Shown() == A);
        tab.Start(B);
        CHECK(tab.Shown() == A);
        tab.Commit(B);
        CHECK(tab.Shown() == B);
    }
    {
        // Another page is committed while the app's load has not begun: the
        // engine names the app's.
        auto tab = On(A);
        tab.Start(B);
        tab.Redirect(C);
        tab.Load(A + "2");
        tab.Commit(A + "2");
        CHECK(tab.page == C);
        tab.Start(A + "2");
        CHECK(tab.page == C);
        tab.Commit(A + "2");
        CHECK(tab.page == A + "2");
    }
    {
        // The same with an entered address, which stays.
        auto tab = On(A);
        tab.Start(B);
        tab.Enter(C);
        tab.Commit(C);
        CHECK(tab.page == B && tab.Shown() == C);
        tab.Start(C);
        tab.Commit(C);
        CHECK(tab.page == C && tab.Shown() == C);
    }
    {
        // Back: a step in the list, whose decision may name another address.
        auto tab = On(A);
        tab.Report(B, true);
        tab.state.AppLoads();
        CHECK(tab.Shown() == A);
        tab.Start(B + "old", true);
        CHECK(tab.Shown() == A);
        tab.Commit(B);
        CHECK(tab.Shown() == B);
        // Back within the document: no load, the address once it is idle.
        tab.Report(B + "#1", true);
        tab.state.AppLoads();
        tab.Finish();
        tab.Report(B + "#1", false);
        CHECK(tab.page == B + "#1");
    }
    {
        // https failed: idle for a moment without an end, then http.
        const std::string http = "http://b.example/";
        auto tab = On(A);
        tab.Enter(http);
        tab.Start(http);
        tab.state.Idle();
        tab.Report(A, false);
        CHECK(tab.Shown() == http && tab.page == A);
        tab.Report(http, true);
        tab.Start(http);
        CHECK(tab.Shown() == http && tab.page == A);
        tab.Stop(A);
        CHECK(tab.Shown() == A && tab.page == A);
        // The same for a load the page started: the page's address throughout.
        tab.Start(http);
        tab.state.Idle();
        tab.Report(A, false);
        tab.Report(http, true);
        CHECK(tab.Shown() == A && tab.page == A);
        tab.Start(http);
        tab.Stop(A);
        CHECK(tab.Shown() == A && tab.page == A);
        // An entered address whose load never started goes with it.
        tab.Enter(B);
        tab.state.Idle();
        CHECK(tab.Shown() == A);
    }
    {
        // The document's own changes, still loading or not.
        auto tab = On(A);
        tab.Start(B);
        tab.Commit(B);
        tab.Report(B + "x?y#z", true);
        CHECK(tab.page == B + "x?y#z");
        tab.Report(C, true);
        CHECK(tab.page == B + "x?y#z");
        tab.Finish();
        tab.Report(B + "2", false);
        CHECK(tab.page == B + "2");
    }
    {
        // A window a page opened: blank until something shows in it.
        Tab tab;
        tab.Start(B);
        tab.Report(B, true);
        CHECK(tab.Shown().empty() && !tab.state.HasPage());
        tab.Commit(B);
        CHECK(tab.Shown() == B);
        Tab written;
        written.Report("about:blank", false);
        written.Report(A, false);
        CHECK(written.page == A);
        written.Start(B);
        written.Redirect(C);
        CHECK(written.page == A);
    }
    CHECK(summit::PageAddress::SameDocumentSite("https://a.example/1", "https://a.example/2"));
    CHECK(!summit::PageAddress::SameDocumentSite("https://a.example/", "https://a.example:444/"));
    CHECK(!summit::PageAddress::SameDocumentSite("http://a.example/", "https://a.example/"));
    CHECK(summit::PageAddress::SameDocumentSite("file:///a.html", "file:///a.html#b"));
    CHECK(!summit::PageAddress::SameDocumentSite("about:blank", "https://a.example/"));
    // What a narrow field keeps in sight.
    auto upToHost = [](std::string_view address) { return std::string(address.substr(0, summit::AddressHostEnd(address))); };
    CHECK(upToHost("https://a.example.many.labels.site.test/a.b/c?d#e") == "https://a.example.many.labels.site.test");
    CHECK(upToHost("https://site.test:8443/") == "https://site.test");
    CHECK(upToHost("https://site.test") == "https://site.test");
    CHECK(upToHost("https://site.test?https://b.example/") == "https://site.test");
    CHECK(upToHost("https://b.example:1@site.test:2/x@y") == "https://b.example:1@site.test");
    CHECK(upToHost("http://[2001:db8::1]:80/") == "http://[2001:db8::1]");
    CHECK(upToHost("file:///home/a.html").empty() && upToHost("about:blank").empty() && upToHost("").empty());
    CHECK(upToHost("two words").empty() && upToHost("data:text/html,https://b.example/").empty());
    CHECK(upToHost("https://xn--bcher-kva.example/") == "https://xn--bcher-kva.example");
    CHECK(upToHost("https://b\xC3\xBC" "cher.example:81/\xC3\xBC") == "https://b\xC3\xBC" "cher.example");
    CHECK(upToHost("https://\xD7\x90\xD7\x91.\xD7\xA7\xD7\x95\xD7\x9D/a") == "https://\xD7\x90\xD7\x91.\xD7\xA7\xD7\x95\xD7\x9D");
    // The page goes elsewhere while the field has the focus.
    using Step = summit::AddressFieldStep;
    CHECK(summit::NextAddressFieldStep(B, A, false, false) == Step::Show);
    CHECK(summit::NextAddressFieldStep(B, A, true, false) == Step::ShowSelected);
    CHECK(summit::NextAddressFieldStep(B, "my words", true, true) == Step::Keep);
    CHECK(summit::NextAddressFieldStep(B, B, true, false) == Step::Keep); // a selection made there stays
    CHECK(summit::NextAddressFieldStep("", A, true, false) == Step::ShowSelected);
    if (!failures)
        std::puts("page address: all checks passed");
    return failures ? 1 : 0;
}

#if SUMMIT_MODERN_WEBKIT
// Error pages (#89): a page that could not be loaded is replaced in its tab
// by a view that says why, with Try Again, as a crashed page is (#71). A page
// that failed for want of a network loads again by itself when it is back.
// Also the media document that takes a load over (#95).
#include "BrowserWindow.h"
#include "PageCover.h"
#include "AppNetwork.h"
#include "Messages.h"
#include "FeatureMessages.h"
#include "core/Protocol.h"
#include "SharedProfile.h"
#include "core/HttpsOnly.h"
#include "core/LoadError.h"
#include <Application.h>
#include <Button.h>
#include <CardLayout.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <NetworkAddress.h>
#include <NetworkInterface.h>
#include <NetworkRoster.h>
#include <StringView.h>
#include <Url.h>
#include <GroupView.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <set>
#include <vector>
#include <net/if.h>
#include <netinet/in.h>

namespace summit {
namespace {
// Whether the computer is on a network: an interface other than loopback
// that is up, has a link and an address that is not link-local.
bool NetworkIsUp()
{
    BNetworkRoster& roster = BNetworkRoster::Default();
    BNetworkInterface interface;
    uint32 cookie = 0;
    while (roster.GetNextInterface(&cookie, interface) == B_OK) {
        const uint32 flags = interface.Flags();
        if ((flags & IFF_LOOPBACK) || !(flags & IFF_UP) || !(flags & IFF_LINK)) continue;
        for (int32 i = 0; i < interface.CountAddresses(); ++i) {
            BNetworkInterfaceAddress address;
            if (interface.GetAddressAt(i, address) != B_OK) continue;
            const BNetworkAddress& where = address.Address();
            if (where.IsEmpty() || where.IsWildcard() || where.IsLinkLocal()) continue;
            if (where.Family() == AF_INET) {
                // 169.254/16: no DHCP server answered.
                const uint32 value = ntohl(reinterpret_cast<const sockaddr_in&>(where.SockAddr()).sin_addr.s_addr);
                if ((value >> 16) == 0xa9fe) continue;
            }
            return true;
        }
    }
    return false;
}

bool IsLocalHost(const std::string& host)
{
    return host == "localhost" || host.starts_with("127.") || host == "::1" || host.ends_with(".localhost");
}

// The explanation in lines of about this many characters: line views, not a
// text view, whose height for its width the layout gets wrong.
constexpr size_t kLineLength = 64;
std::vector<std::string> WrapText(const std::string& text)
{
    std::vector<std::string> lines;
    std::string line;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find(' ', start);
        if (end == std::string::npos) end = text.size();
        const std::string word = text.substr(start, end - start);
        if (!line.empty() && line.size() + 1 + word.size() > kLineLength) {
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        start = end + 1;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

BStringView* TextLine(const char* name, const std::string& text, uint32 truncation)
{
    auto* view = new BStringView(name, text.c_str());
    view->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
    view->SetTruncation(truncation);
    view->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    view->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
    return view;
}

// What the page area of a tab shows instead of a page that failed to load.
class LoadErrorView : public BView, public PageCover {
public:
    // torURL: an onion site's address, which the page offers to open in a Tor window (#331).
    // httpURL: HTTPS-Only's page (#343) offers to go on to it over http.
    // again: beside Try Again (#1016), as https may answer another time.
    // choice: a proxy script's page asks the application (kProxyScriptChoice),
    // to load it again or to go on without it.
    LoadErrorView(int64 tab, const LoadFailureText& text, const std::string& address, const std::string& torURL = {},
        const std::string& httpURL = {}, bool again = false, const BMessage* choice = nullptr)
        : BView("load-error", B_WILL_DRAW), fTitle(text.title), fExplanation(text.explanation), fAddress(address)
    {
        SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        auto* heading = TextLine("heading", text.title, B_TRUNCATE_END);
        BFont font(be_bold_font);
        font.SetSize(font.Size() * 1.6f);
        heading->SetFont(&font);
        auto* lines = new BGroupView(B_VERTICAL, 2);
        lines->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        for (size_t start = 0; start < text.explanation.size();) {
            const auto end = std::min(text.explanation.find('\n', start), text.explanation.size());
            if (start) lines->AddChild(TextLine("explanation", " ", B_TRUNCATE_END));
            for (const auto& line : WrapText(text.explanation.substr(start, end - start)))
                lines->AddChild(TextLine("explanation", line, B_TRUNCATE_END));
            start = end + 1;
        }
        auto* retry = new BMessage(kRetryFailedLoad);
        retry->AddInt64("tab", tab);
        // Not the window's default button: Return in the address field or a
        // page of another tab must not try this one again. Return does when
        // the button has the focus, which it gets with the page.
        fRetry = new BButton("retry", "Try again", retry);
        fRetry->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
        BView* action = fRetry;
        if (!torURL.empty()) {
            auto* open = new BMessage(kOpenLinkInNewTorWindow);
            open->AddString("url", torURL.c_str());
            fTorButton = new BButton("open-in-tor", "Open in a Tor window", open);
            fTorButton->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
            // No Try Again: the address never loads here.
            fRetry->Hide();
            auto* buttons = new BGroupView(B_HORIZONTAL, 8);
            buttons->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
            BLayoutBuilder::Group<>(buttons).AddGlue().Add(fTorButton).Add(fRetry).AddGlue();
            action = buttons;
        } else if (!httpURL.empty()) {
            auto* go = new BMessage(kContinueOverHttp);
            go->AddInt64("tab", tab);
            go->AddString("url", httpURL.c_str());
            if (again) go->AddBool("offered", true);
            fTorButton = new BButton("continue-over-http", "Continue to http Site", go);
            fTorButton->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
            // Go Back instead of Try Again (https will not answer either),
            // first: the safe choice has the focus.
            if (!again) {
                fRetry->SetLabel("Go back");
                fRetry->SetMessage(new BMessage(kBack));
            }
            fGoesBack = !again;
            auto* buttons = new BGroupView(B_HORIZONTAL, 8);
            buttons->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
            BLayoutBuilder::Group<>(buttons).AddGlue().Add(fRetry).Add(fTorButton).AddGlue();
            action = buttons;
            fSafeFirst = true;
        } else if (choice) {
            fRetry->SetMessage(new BMessage(*choice));
            auto* go = new BMessage(*choice);
            go->AddBool("without", true);
            fWithout = new BButton("without-proxy", "Load without the proxy", go);
            fWithout->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
            auto* buttons = new BGroupView(B_HORIZONTAL, 8);
            buttons->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
            BLayoutBuilder::Group<>(buttons).AddGlue().Add(fRetry).Add(fWithout).AddGlue();
            action = buttons;
        }
        BLayoutBuilder::Group<>(this, B_VERTICAL, 12)
            .AddGlue(1)
            .Add(heading)
            .Add(lines)
            .Add(TextLine("address", address, B_TRUNCATE_MIDDLE))
            .Add(action)
            .AddGlue(2)
            .SetInsets(16);
        SetExplicitMinSize(BSize(160, 100));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        if (fWithout) {
            fRetry->SetTarget(be_app);
            fWithout->SetTarget(be_app);
        } else fRetry->SetTarget(Window());
        if (fTorButton) fTorButton->SetTarget(Window());
        // A string view asks for the fractional width of its text, and the
        // layout rounds it down: each line lost its last letters to an
        // ellipsis. Whole pixels, with room to spare.
        std::function<void(BView*)> measure = [&](BView* parent) {
            for (int32 i = 0; i < parent->CountChildren(); ++i) {
                BView* child = parent->ChildAt(i);
                if (auto* line = dynamic_cast<BStringView*>(child)) {
                    const float width = std::ceil(line->StringWidth(line->Text())) + 2;
                    line->SetExplicitPreferredSize(BSize(width, B_SIZE_UNSET));
                    line->SetExplicitMaxSize(BSize(width, B_SIZE_UNSET));
                }
                measure(child);
            }
        };
        measure(this);
    }
    bool Shows(const LoadFailureText& text, const std::string& address) const
    {
        return text.title == fTitle && text.explanation == fExplanation && address == fAddress;
    }
    void SetLoading(bool loading)
    {
        const char* label = fGoesBack ? "Go back" : loading ? "Trying again…" : "Try again";
        if (std::strcmp(fRetry->Label(), label)) fRetry->SetLabel(label);
        fRetry->SetEnabled(!loading);
        if (fWithout) fWithout->SetEnabled(!loading);
    }
    void FocusButton() override { (fTorButton && !fSafeFirst ? fTorButton : fRetry)->MakeFocus(); }
    bool HasFocus(BView* focus) const
    {
        for (; focus; focus = focus->Parent()) if (focus == this) return true;
        return false;
    }
private:
    const std::string fTitle, fExplanation, fAddress;
    BButton* fRetry;
    BButton* fTorButton = nullptr;
    BButton* fWithout = nullptr;
    bool fSafeFirst = false, fGoesBack = false;
};

}

LoadFailure BrowserWindow::FailureOf(const Tab& tab) const
{
    if (tab.errorOffline) return LoadFailure::Offline;
    const auto failure = ClassifyLoadFailure(tab.loadErrorDomain, tab.loadErrorCode);
    // Tor is not a proxy that the person set.
    if (fTor) return failure == LoadFailure::ByProxy ? LoadFailure::Refused : failure;
    if (failure != LoadFailure::Refused && failure != LoadFailure::HostNotFound) return failure;
    return LoadFailureThrough(SessionProxyFor(TabContext(tab).get(), tab.errorURL), failure);
}

std::string BrowserWindow::TypedAddressToLoad(const Address& address, std::string& offer) const
{
    offer.clear();
    if (!address.guessed || address.search) return address.url;
    struct Kept { bool first, only, known; };
    // The history has names as the engine writes them.
    BUrl asciiURL(address.url.c_str(), true);
    asciiURL.IDNAToAscii();
    const auto kept = fShared->Read([&](const Profile& profile) {
        return Kept { profile.httpsFirst, profile.httpsOnly, profile.OpenedOverHttps(asciiURL.UrlString().String()) };
    });
    const std::string http = AddressToLoad(address, kept.first || fTor);
    if (http == address.url || fTor || !kept.known) return http;
    // With HTTPS-Only the page asks before http anyway, and who chose
    // Continue on it has answered.
    const auto shields = ShieldChoicesFor(CrossSiteCookieSite(address.url)).shields;
    if ((kept.only && !shields.httpsOnlyOff) || shields.httpsOnly || ContinuedOverHttp(LoadFailureHost(http))) return http;
    offer = http;
    return address.url;
}

bool BrowserWindow::NetworkAvailable()
{
    return NetworkIsUp();
}

void BrowserWindow::UpdateLoadErrorView(Tab& tab)
{
    const auto failure = tab.loadError.empty() || !tab.loadErrorProvisional ? LoadFailure::None
        : ClassifyLoadFailure(tab.loadErrorDomain, tab.loadErrorCode);
    // A certificate Summit can trust has its own question (AskAboutCertificate).
    const bool question = tab.certificate && tab.certificate->generation == tab.loadGeneration
        && !tab.certificate->host.empty() && !tab.certificate->sha256.empty();
    const bool crashed = tab.processExited || tab.crashView;
    if (failure != LoadFailure::None && !question && !crashed && !summit::IsExtensionPageURL(tab.loadErrorURL)) {
        if (tab.errorGeneration == tab.loadGeneration) {
            if (tab.errorView) static_cast<LoadErrorView*>(tab.errorView)->SetLoading(tab.loading);
            else {
                // Left with Back: the page shown has no error.
                tab.loadError.clear();
                tab.loadErrorDescription.clear();
            }
            return;
        }
        tab.errorGeneration = tab.loadGeneration;
        // Whether a page is behind the error page; none when the failed load
        // was the tab's first.
        if (!tab.errorView) tab.errorBack = tab.loadSuccessSequence > 0;
        tab.errorURL = tab.loadErrorURL.empty() ? tab.url : tab.loadErrorURL;
        tab.errorOffline = tab.loadErrorDomain == "CurlErrorDomain" && failure != LoadFailure::Secure
            && !IsLocalHost(LoadFailureHost(tab.errorURL)) && !NetworkIsUp();
        // A Reading List page that cannot be loaded: its offline copy (#156).
        if (failure != LoadFailure::Secure && !tab.errorView && ShowReadingListCopy(tab)) return;
        ShowLoadErrorView(tab);
        return;
    }
    if (!tab.errorView) return;
    if (tab.loadGeneration == tab.errorGeneration && !crashed) {
        static_cast<LoadErrorView*>(tab.errorView)->SetLoading(tab.loading);
        return;
    }
    // A newer load keeps the error page until it shows a page, as a stopped
    // one does. Its address is the tab's from its start; it has a page once
    // its progress passes the 0.1 a load starts at (data came), or it ended.
    const bool committed = tab.loadOutcome == "succeeded" || (tab.loading && tab.progress > 0.11f);
    if (crashed || question || committed) RemoveLoadErrorView(tab, false);
    else static_cast<LoadErrorView*>(tab.errorView)->SetLoading(tab.loading);
}

void BrowserWindow::ShowLoadErrorView(Tab& tab)
{
    auto* view = static_cast<LoadErrorView*>(tab.errorView);
    if (tab.errorGeneration == tab.loadGeneration && !tab.loading) {
        const auto failure = FailureOf(tab);
        // A captive portal's sign-in pages are http: its tab goes on to them.
        if (tab.captivePortal && failure == LoadFailure::HttpsOnly && !fTor && tab.errorURL.rfind("http://", 0) == 0) {
            ContinueOverHttp(tab, tab.errorURL);
            return;
        }
        // A page that could not be reached may be held by a captive portal
        // (#343): asked in normal windows, at most every 20 seconds.
        if (!fPrivate && !fTor && fWebApp.empty()
            && (failure == LoadFailure::Refused || failure == LoadFailure::Reset || failure == LoadFailure::TimedOut
                || failure == LoadFailure::Secure || failure == LoadFailure::HttpsOnly || failure == LoadFailure::HostNotFound
                || failure == LoadFailure::SecureDNS))
            CheckForCaptivePortal(BMessenger(this));
    }
    // What failed is in the tab's error fields only while that load is the
    // latest: a newer one (Try Again) clears them, and the page stays as it is.
    if (!view || tab.errorGeneration == tab.loadGeneration) {
        const auto failure = FailureOf(tab);
        auto text = DescribeLoadFailure(failure == LoadFailure::None ? LoadFailure::Other : failure,
            tab.errorURL, tab.loadErrorDescription);
        std::optional<BMessage> choice;
        if (failure == LoadFailure::ProxyScript) {
            if (const auto script = ProxyScriptOfSession(fWebKitContext.get())) {
                const auto fault = tab.loadErrorCode == 2 ? network::ProxyScriptFault::NotAScript
                    : tab.loadErrorCode == 3 ? network::ProxyScriptFault::NoAnswer : network::ProxyScriptFault::NotLoaded;
                const auto page = network::ProxyScriptProblem(script->from, fault, script->name, script->address);
                text.title = page.title;
                text.explanation.clear();
                for (const auto& paragraph : page.paragraphs) text.explanation += (text.explanation.empty() ? "" : "\n") + paragraph;
                choice.emplace(kProxyScriptChoice);
                choice->AddBool("private", fPrivate);
                choice->AddString("script", script->script.c_str());
            }
        }
        tab.errorTitle = text.title;
        // Typed without a scheme, and https because the host has had it (#1016).
        const bool offered = !fTor && !tab.httpOffer.empty() && tab.errorURL.starts_with("https://") && failure != LoadFailure::HttpsOnly && failure != LoadFailure::ProxyScript
            && failure != LoadFailure::Onion && AddressToTryAgain(tab.httpOffer, tab.errorURL) == tab.httpOffer;
        if (offered) text.explanation += "\n" + KnownSecureText(LoadFailureHost(tab.errorURL));
        const std::string address = DisplayURL(tab.errorURL);
        if (!view || !view->Shows(text, address)) {
            // Made afresh for another failure, where it was.
            // HTTPS-Only (#343): the http address, never in Tor windows.
            std::string httpURL;
            if (failure == LoadFailure::HttpsOnly && !fTor && tab.errorURL.rfind("http://", 0) == 0) httpURL = tab.errorURL;
            else if (offered) httpURL = tab.httpOffer;
            auto* made = new LoadErrorView(tab.id, text, address, failure == LoadFailure::Onion && !fTor ? tab.errorURL : std::string(),
                httpURL, offered, choice ? &*choice : nullptr);
            const bool hadFocus = view && view->HasFocus(CurrentFocus());
            const int32 index = view ? fCards->IndexOfView(view) : -1;
            if (view) {
                view->RemoveSelf();
                delete view;
            }
            if (index >= 0) fCards->AddView(index, made);
            else fCards->AddView(made);
            tab.errorView = view = made;
            if (hadFocus) view->FocusButton();
        }
    }
    view->SetLoading(tab.loading);
    // A tile beside the focused one shows it too (#336).
    if (tab.id != fSelected && TabOnScreen(tab.id)) ShowCard(tab.errorView);
    if (tab.id == fSelected) {
        ShowCard(tab.errorView);
        // The address stays in the field, to correct or enter again.
        ShowPageAddress(tab.ShownURL());
        // Return now means Try Again, where it meant the page.
        if (!CurrentFocus() || CurrentFocus() == tab.view) view->FocusButton();
    }
    if (tab.errorOffline && !fNetworkCheck) {
        fNetworkWasUp = false;
        BMessage check(kCheckNetwork);
        fNetworkCheck = std::make_unique<BMessageRunner>(BMessenger(this), &check, 2000000);
    }
}

void BrowserWindow::RemoveLoadErrorView(Tab& tab, bool focus)
{
    if (!tab.errorView) return;
    auto* view = static_cast<LoadErrorView*>(tab.errorView);
    if (tab.id != fSelected && TabOnScreen(tab.id)) ShowCard(tab.crashView ? tab.crashView : tab.view);
    if (tab.id == fSelected) {
        ShowCard(tab.crashView ? tab.crashView : tab.view);
        if (focus || view->HasFocus(CurrentFocus())) FocusShown(tab);
        ShowPageAddress(tab.url);
    }
    tab.errorView = nullptr;
    tab.errorOffline = false;
    view->RemoveSelf();
    delete view;
}

bool BrowserWindow::LeaveLoadErrorView(Tab& tab)
{
    if (!tab.errorView || !tab.errorBack || tab.loading) return false;
    // The page before is still there; what failed belongs to the error page.
    tab.loadError.clear();
    tab.loadErrorDescription.clear();
    RemoveLoadErrorView(tab);
    if (tab.id == fSelected) ShowTabStatus(tab);
    RefreshChrome();
    return true;
}

void BrowserWindow::RetryFailedLoad(Tab& tab)
{
    if (!tab.errorView || tab.loading || !PrepareTabNavigation(tab)) return;
    // A copy: a question takes the error page's place, and its address.
    const std::string url = tab.errorURL;
    if (AskBeforeContact(tab, url)) return;
    static_cast<LoadErrorView*>(tab.errorView)->SetLoading(true);
    tab.view->LoadURL(LoadableURL(url).c_str());
}

void BrowserWindow::RetryProxyScriptLoads()
{
    for (auto& tab : fTabs)
        if (tab.errorView && tab.loadErrorDomain == "SummitProxyScript") RetryFailedLoad(tab);
}

// Per context (normal windows share one; each private session has its own).
static std::mutex sContinuedOverHttpLock;
static std::set<std::pair<const void*, std::string>> sContinuedOverHttp;

void BrowserWindow::ContinueOverHttp(Tab& tab, const std::string& url)
{
    if (url.rfind("http://", 0) != 0 || !tab.view || !fWebKitContext || fTor || !PrepareTabNavigation(tab)) return;
    // For this session only: the site's 0 overrides the window's HTTPS-Only.
    const std::string host = LoadFailureHost(url);
    fWebKitContext->SetSitePermission("https-only", host.c_str(), 0);
    {
        std::lock_guard lock(sContinuedOverHttpLock);
        sContinuedOverHttp.emplace(fWebKitContext.get(), host);
    }
    LoadIn(tab, std::string(url));
}

// A captive portal answered (#343): its sign-in page in a tab of its own,
// over plain http (no HTTPS-First, HTTPS-Only goes on to it), selected.
void BrowserWindow::OpenCaptivePortalTab()
{
    if (fPrivate || fTor || !fWebApp.empty() || fClosingWindow) return;
    for (auto& tab : fTabs) {
        if (!tab.captivePortal || !tab.view) continue;
        SelectTab(tab.id);
        tab.view->LoadURL(kCaptivePortalProbeURL);
        return;
    }
    CreateTab("about:blank", true, nullptr, -1, 0, 0, 0, 0);
    Tab* tab = fTabs.empty() ? nullptr : FindTabByID(fNextID - 1);
    if (!tab || !tab->view) return;
    tab->captivePortal = true;
    BMessage plain;
    plain.AddBool("httpsFirst", false);
    tab->view->SetPageSettings(plain);
    tab->view->LoadURL(kCaptivePortalProbeURL);
}

bool BrowserWindow::ContinuedOverHttp(const std::string& host) const
{
    std::lock_guard lock(sContinuedOverHttpLock);
    return fWebKitContext && sContinuedOverHttp.count({ fWebKitContext.get(), host }) > 0;
}

void BrowserWindow::ForgetContinuedOverHttp(const std::string& host)
{
    {
        std::lock_guard lock(sContinuedOverHttpLock);
        if (!fWebKitContext || !sContinuedOverHttp.erase({ fWebKitContext.get(), host })) return;
    }
    fWebKitContext->SetSitePermission("https-only", host.c_str(), -1);
}

void BrowserWindow::CheckNetworkForErrorPages()
{
    const bool waiting = std::any_of(fTabs.begin(), fTabs.end(), [](const Tab& tab) { return tab.errorView && tab.errorOffline; });
    if (!waiting) {
        fNetworkCheck.reset();
        return;
    }
    const bool up = NetworkIsUp();
    // Up for two looks in a row: an interface gets its address a moment
    // before its name server answers.
    if (up && fNetworkWasUp) {
        fNetworkCheck.reset();
        for (auto& tab : fTabs) {
            if (!tab.errorView || !tab.errorOffline) continue;
            tab.errorOffline = false;
            RetryFailedLoad(tab);
        }
    }
    fNetworkWasUp = up;
}

bool BrowserWindow::MediaTookOverLoad(Tab& tab, const BMessage& message, uint64 generation)
{
    if (!IsMediaTakeover(message.GetString("loadErrorDomain", ""), message.GetInt32("loadErrorCode", 0))) return false;
    // A video or audio file opened in the tab: its media document plays it,
    // and the page counts as loaded (as in other ports), with its lock.
    tab.loadOutcome = "succeeded";
    if (tab.mediaGeneration == generation) return true;
    tab.mediaGeneration = generation;
    const std::string url = StoredURL(message.GetString("loadErrorURL", tab.url.c_str()));
    const char* title = message.GetString("title", "");
    if (!Unrecorded(tab)) {
        const PageRecord visit { url, *title ? title : url };
        RecordVisit(tab, visit);
    }
    return true;
}
}
#endif

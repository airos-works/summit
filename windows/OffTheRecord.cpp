// Off-the-record visits (#902, Request-OTR; docs/off-the-record.md). A site on
// the list in resources/request-otr, or whose https page says "Request-OTR: 1",
// is not shown until the person chose. The question is one of SiteWarnings.cpp.
#include "OffTheRecord.h"
#include "Downloads.h"
#include "MainThread.h"
#include "Menu.h"
#include "PageFocus.h"
#include "PendingPage.h"
#include "Script.h"
#include "SiteQuestions.h"
#include "SiteWarnings.h"
#include "core/LoadError.h"
#include "core/RequestOtr.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKURLResponse.h>
#include <fstream>

extern "C" __declspec(dllimport) bool WKSummitURLResponseAsksForOffTheRecord(WKURLResponseRef);

namespace summit::win {
OffTheRecordVisit::~OffTheRecordVisit()
{
    // Its last tab is being taken apart: later.
    onMain([] { if (Application::shared) Application::shared->privateSessionEnded(); });
}

bool OffTheRecordVisit::covers(const std::string& url) const { return requestotr::OnSite(url, site); }

void Application::loadOffTheRecordSites()
{
    offTheRecordHosts.clear();
    auto add = [this](const std::string& list) {
        for (auto& host : requestotr::ParseList(list)) offTheRecordHosts.insert(std::move(host));
    };
    add(builtIn(L"REQUESTOTR"));
    std::error_code error;
    const auto own = path.parent_path() / L"request-otr.json";
    if (const auto size = fs::file_size(own, error); error || size > 4 * 1024 * 1024) return;
    std::ifstream file(own, std::ios::binary);
    add(std::string(std::istreambuf_iterator<char>(file), {}));
}

// The host, or one it is below, is on the list and was not visited normally.
bool Application::asksForOffTheRecord(const std::string& url) const
{
    auto host = LoadFailureHost(url);
    if (offTheRecordNormally.contains(host)) return false;
    while (!host.empty()) {
        if (offTheRecordHosts.contains(host)) return true;
        const auto dot = host.find('.');
        if (dot == host.npos) break;
        host.erase(0, dot + 1);
    }
    return false;
}

std::vector<std::shared_ptr<OffTheRecordVisit>> Application::openVisits() const
{
    std::vector<std::shared_ptr<OffTheRecordVisit>> open;
    for (const auto& visit : visits) if (auto one = visit.lock()) open.push_back(std::move(one));
    return open;
}

bool Application::privateSessionOpen() const
{
    return !openVisits().empty() || std::ranges::any_of(windows, [](auto& window) { return window->privateMode && !window->tor; });
}

// The last private window closed, or a visit ended. Visits and private windows
// share what is answered in private: it goes with the last of both.
void Application::privateSessionEnded()
{
    std::erase_if(visits, [](auto& visit) { return visit.expired(); });
    if (!privateSessionOpen()) {
        answersEnd(BrowsingKind::Private);
        removeProtectedStores();
        privateCertificates.clear();
        forgetPrivateIcons();
        if (std::ranges::none_of(windows, [](auto& window) { return window->tor; })) ContentBlockerService::Shared().SetPrivateSessions(false);
    }
    if (downloads) downloads->windowClosed();
}

bool Tab::apart() const { return window.privateMode || offTheRecord; }

// The question of a listed site counts too: nothing may say that it was there.
bool Tab::unrecorded() const { return apart() || (warning && warning->offTheRecord); }

// Whether the record names a page that its site has not sent yet. The address
// of a pin is the person's own.
static bool waitsForSite(const Tab& tab)
{
    const auto& url = tab.record.url;
    return (url.starts_with("http:") || url.starts_with("https:")) && url != tab.answeredURL && url != tab.pinTarget;
}

bool Tab::unanswered() const { return !unrecorded() && answeredURL.empty() && waitsForSite(*this); }

TabRecord Tab::mayRecord() const
{
    return RecordOf(apart(), unrecorded(), !unanswered() && !containerMissing(), window.app.hasOwnHistory(container), record.url);
}

PageRecord Tab::answeredPage() const
{
    if (unrecorded() || unanswered()) return {};
    auto page = record;
    // On the way to another site, or that one did not answer.
    if (waitsForSite(*this)) {
        page.url = answeredURL;
        page.title.clear();
    }
    page.sessionState = SessionStateWithoutPendingPage(page.sessionState);
    return page;
}

bool Window::unrecorded() const { return privateMode || (tab() && tab()->unrecorded()); }

bool Tab::canGoOffTheRecord() const
{
    return !unrecorded() && window.webApp.empty() && !requestotr::VisitSite(record.url).empty();
}

// The page goes with its back list: the tab starts afresh in the other session.
void Tab::visitOffTheRecord(const std::string& url)
{
    const auto site = requestotr::VisitSite(url);
    if (window.privateMode || site.empty()) return;
    auto next = std::make_shared<OffTheRecordVisit>();
    next->site = site;
    next->store = adopt(WKWebsiteDataStoreCreateNonPersistentDataStore());
    window.app.visits.push_back(next);
    // The proxy and tracking prevention before anything is sent.
    window.app.applyProxy();
    window.app.applyTracking();
    ContentBlockerService::Shared().SetPrivateSessions(true);
    const PageFocus focus(*this);
    changeSession(std::move(next));
    navigate(url, true);
    window.layout();
    window.invalidate();
}

void Tab::changeSession(std::shared_ptr<OffTheRecordVisit> next)
{
    release();
    warning.reset();
    refusedCertificate.reset();
    failed = loading = false;
    error.clear();
    httpOffer.clear();
    cookieAnswers.clear();
    dropSiteQuestions(*this, {});
    siteAnswers.clear();
    shownTitle.clear();
    shownTitleURL.clear();
    awaitingTitle.clear();
    siteColor.reset();
    colorHost.clear();
    record.title.clear();
    record.sessionState.clear();
    sessionChanged = false;
    offTheRecord = std::move(next);
}

// Another site: its page belongs to the window's own session.
bool Tab::leavesVisit(WKNavigationActionRef action)
{
    if (!offTheRecord) return false;
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (!frame || !WKFrameInfoGetIsMainFrame(frame.get())) return false;
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    if ((!url.starts_with("http:") && !url.starts_with("https:")) || offTheRecord->covers(url)) return false;
    // Not from inside the engine's call.
    onMain([id = id, url] {
        if (auto* tab = tabWithID(id); tab && !tab->window.closing) tab->navigate(url, true);
    });
    return true;
}

// Its page says so itself, over https: asked before the page is shown. The
// engine keeps the cookies of such an answer only when it is used.
bool Tab::asksOffTheRecord(WKURLResponseRef response)
{
    const auto url = urlString(adopt(WKURLResponseCopyURL(response)).get());
    if (unrecorded() || !window.webApp.empty() || !url.starts_with("https:") || !WKSummitURLResponseAsksForOffTheRecord(response)
        || window.app.offTheRecordNormally.contains(LoadFailureHost(url))) return false;
    onMain([id = id, url] {
        SiteWarning question;
        question.url = url;
        question.offTheRecord = true;
        if (auto* tab = tabWithID(id); tab && !tab->window.closing) tab->warn(question);
    });
    return true;
}

// What a page opens is of its visit while it is of its site.
void Tab::joinVisit(const Tab& opener, const std::string& url, bool itsPage)
{
    if (opener.offTheRecord && (itsPage || opener.offTheRecord->covers(url))) offTheRecord = opener.offTheRecord;
}

void Tab::endVisit()
{
    if (offTheRecord) navigate("summit:home");
}

// The mask in the address field.
void Window::offTheRecordMenu(POINT point)
{
    const auto* current = tab();
    if (!current || !current->offTheRecord) return;
    PopupMenu menu;
    menu.add(L"Off the record: " + PopupMenu::plain(wide(DisplayText(current->offTheRecord->site, 80))), [] {}, false);
    menu.add(L"Its data is forgotten when the tab leaves the site or closes", [] {}, false);
    menu.separator();
    menu.add(L"&End Off-the-Record Visit", [id = current->id] { if (auto* tab = tabWithID(id)) tab->endVisit(); });
    menu.show(hwnd, point);
}
}

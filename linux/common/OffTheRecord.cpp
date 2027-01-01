// Off-the-record visits (#345, Request-OTR; docs/off-the-record.md), as
// air/OS's (src/ui/BrowserWindowOffTheRecord.cpp). A site that asks for it
// (the response header "Request-OTR: 1" on an https page, or Brave's list in
// resources/request-otr) is not shown until the user chose: off the record,
// the tab moves to an ephemeral session of its own for that site; normally,
// the site is not asked about again until Summit quits. Reload Off the Record
// does the same for any site. The visit ends when its last tab leaves the site
// or closes, or with End Off-the-Record Visit.
#include "Browser.h"
#include "Protections.h"

#include "core/ContainerHistory.h"
#include "core/LogText.h"
#include "core/RequestOtr.h"

#include <fstream>
#include <iterator>
#include <random>

namespace summit::desktop {

namespace {

std::string HostOf(const std::string& url)
{
    if (g_ascii_strncasecmp(url.c_str(), "http://", 7) && g_ascii_strncasecmp(url.c_str(), "https://", 8))
        return { };
    GUri* uri = g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr);
    std::string host;
    if (uri && g_uri_get_host(uri)) {
        g_autofree char* lower = g_ascii_strdown(g_uri_get_host(uri), -1);
        host = lower;
    }
    if (uri)
        g_uri_unref(uri);
    return host;
}

std::string Escape(const std::string& text)
{
    g_autofree char* escaped = g_markup_escape_text(text.c_str(), -1);
    return escaped;
}

// A token no page knows: a question's links act only in its tab, for that question.
std::string Token()
{
    std::random_device random;
    char token[33];
    snprintf(token, sizeof(token), "%08x%08x%08x%08x", random(), random(), random(), random());
    return token;
}

// As air/OS's prompt: a question, not a warning (the system's colours).
std::string QuestionPage(const std::string& title, const std::string& body)
{
    return "<!DOCTYPE html><html data-summit-page><head><meta charset=utf-8><meta name=viewport content='width=device-width'>"
        "<meta http-equiv=Content-Security-Policy content=\"default-src 'none'; style-src 'unsafe-inline'\">"
        "<title>" + Escape(title) + "</title><style>"
        ":root{color-scheme:light dark}body{font:15px system-ui,sans-serif;margin:0;display:flex;"
        "min-height:100vh;align-items:center;justify-content:center}main{max-width:36em;padding:2em}"
        "h1{font-size:1.5em;font-weight:600;margin:0 0 .6em}p{line-height:1.5;opacity:.85}.note{font-size:.9em;opacity:.7}"
        "nav{margin:1.4em 0}a{display:inline-block;font:inherit;padding:.45em 1.2em;margin:.3em .4em .3em 0;border-radius:6px;"
        "border:1px solid #8886;background:#8881;color:inherit;text-decoration:none}a.visit{font-weight:600}"
        "</style></head><body><main>" + body + "</main></body></html>";
}

} // namespace

OffTheRecordVisit::~OffTheRecordVisit()
{
    // Its cookies, storage and cache go with the session (the last page
    // holding it has gone).
    if (session) {
        if (log::Names())
            g_message("Summit: an off-the-record visit ended");
        g_object_unref(session);
    }
}

void Browser::loadOffTheRecordSites()
{
    auto hosts = summit::requestotr::ParseList(BuiltInResource("request-otr/request-otr.json"));
    if (std::ifstream file(fConfigDir / "request-otr.json"); file) {
        std::string own((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (own.size() < 4 * 1024 * 1024) {
            for (auto& host : summit::requestotr::ParseList(own))
                hosts.push_back(std::move(host));
        }
    }
    fOtrHosts = std::set<std::string>(hosts.begin(), hosts.end());
    g_message("Summit: %zu sites offer an off-the-record visit", fOtrHosts.size());
}

bool Browser::offTheRecordListed(const std::string& url) const
{
    // The host, or a domain it is under (as the engine's site policies match).
    std::string host = HostOf(url);
    while (!host.empty()) {
        if (fOtrHosts.count(host))
            return !fOtrVisitedNormally.count(HostOf(url));
        const auto dot = host.find('.');
        if (dot == std::string::npos)
            break;
        host.erase(0, dot + 1);
    }
    return false;
}

std::vector<WebKitNetworkSession*> Browser::offTheRecordSessions() const
{
    std::vector<WebKitNetworkSession*> sessions;
    for (const auto& weak : fOtrVisits) {
        if (auto visit = weak.lock(); visit && visit->session)
            sessions.push_back(visit->session);
    }
    return sessions;
}

bool Browser::canGoOffTheRecord(const Tab& tab) const
{
    return !tab.unrecorded() && tab.window().webApp().empty() && !summit::requestotr::VisitSite(tab.fUrl).empty();
}

void Browser::askOffTheRecord(Tab& tab, const std::string& url, const char* reason)
{
    if (!tab.fView)
        return;
    if (log::Names())
        g_message("Summit: asking to visit a site off the record (%s)", log::Plain(reason));
    tab.fSafetyURL = url;
    const std::string token = tab.fSafetyToken = Token();
    tab.fOtrPrompt = url;
    const std::string host = HostOf(url);
    const std::string link = std::string(kSafetyScheme) + ":";
    const std::string why = !strcmp(reason, "header") ? host + " asks" : host + " is on a list of sites that ask";
    const std::string html = QuestionPage("Visit Off the Record?", "<h1>Visit Off the Record?</h1><p>"
        + Escape(why + " to be visited off the record: people may need to keep a visit to it from someone with access to this computer.")
        + "</p><p>" + Escape("Off the record, this tab keeps no history, icons or suggestions of the site, and its cookies and site "
            "data are forgotten when the tab leaves the site or closes. The rest of Summit is not affected.")
        + "</p><nav><a href=\"" + link + "otr-normally?token=" + token + "\">Visit Normally</a><a class=visit href=\"" + link
        + "otr-visit?token=" + token + "\">Visit Off the Record</a></nav><p class=note>"
        + Escape("Off the record is not invisible: your network, employer or internet provider can still see which sites you visit.")
        + "</p>");
    // Under about:blank, so that nothing records the site's address (#345).
    loadSafetyPage(tab, html, "about:blank#off-the-record");
}

bool Tab::containerMissing() const
{
    return fContainer && !fPrivate && (fUrl.starts_with("https://") || fUrl.starts_with("http://")) && !Browser::shared().findContainer(fContainer);
}

// Under the page's address and with its title, so that the tab stays as it was.
void Browser::askAboutContainer(Tab& tab)
{
    if (!tab.fView)
        return;
    tab.fSafetyURL = tab.fUrl;
    tab.fSafetyToken = Token();
    const auto pin = fProfile.pins.find(tab.fPinID);
    const std::string title = tab.fTitle.empty() ? tab.fUrl : tab.fTitle;
    const std::string link = std::string(kSafetyScheme) + ":", token = "?token=" + tab.fSafetyToken;
    loadSafetyPage(tab, QuestionPage(title, "<h1>" + Escape(title) + "</h1><p>" + Escape(summit::MissingContainerText(pin == fProfile.pins.end() ? std::string() : pin->second.container))
        + "</p><nav><a class=visit href=\"" + link + "container-close" + token + "\">" + summit::kCloseContainerTab
        + "</a><a href=\"" + link + "container-open" + token + "\">" + summit::kOpenWithoutContainer + "</a></nav>"), tab.fUrl.c_str());
}

// The person's answer: with its back list, as a restored tab.
void Browser::openWithoutContainer(Tab& tab)
{
    if (!tab.fPinID.empty() && tab.window().mayPin(tab))
        summit::OpenPinWithoutContainer(fProfile, tab.fPinID);
    leaveQuestion(tab, 0);
}

// The pin's container is there again, or the question was answered for the pin
// in another window.
bool Browser::findContainerAgain(Tab& tab)
{
    const auto pin = fProfile.pins.find(tab.fPinID);
    if (!tab.containerMissing() || !tab.window().pinsOn() || pin == fProfile.pins.end())
        return false;
    const auto container = summit::ContainerOfPinTab(tab.fContainer, true, pin->second, containerOfPin(pin->first));
    if (container && !findContainer(container))
        return false;
    leaveQuestion(tab, container);
    return true;
}

void Browser::leaveQuestion(Tab& tab, uint32_t container)
{
    auto* state = std::exchange(tab.fState, nullptr);
    destroyPage(tab, false);
    tab.fState = state;
    tab.fContainer = container;
    tab.fSafetyToken.clear();
    tab.fSafetyURL.clear();
    createPage(tab);
    changed(tab, AddressChanged | TitleChanged | IconChanged | HistoryChanged);
    saveSoon();
}

void Browser::startOffTheRecord(Tab& tab, const std::string& url)
{
    const std::string site = summit::requestotr::VisitSite(url);
    if (tab.fPrivate || site.empty())
        return;
    auto visit = std::make_shared<OffTheRecordVisit>();
    visit->site = site;
    visit->session = makeSession(SessionKind::OffTheRecord);
    // What private sessions get: tracking prevention, cookies, hardened mode,
    // the protections, the downloads (as private ones).
    setUpSession(visit->session);
    std::erase_if(fOtrVisits, [](const auto& weak) { return weak.expired(); });
    fOtrVisits.push_back(visit);
    if (log::Names())
        g_message("Summit: a tab went off the record");
    moveTabToVisit(tab, std::move(visit), url);
}

void Browser::moveTabToVisit(Tab& tab, std::shared_ptr<OffTheRecordVisit> visit, const std::string& url)
{
    // The page goes with its back/forward list: the tab starts afresh in the
    // other session.
    tab.fSafetyToken.clear();
    tab.fSafetyURL.clear();
    tab.fOtrPrompt.clear();
    const bool hadPage = tab.fView != nullptr;
    destroyPage(tab, false);
    tab.fOtr = std::move(visit);
    tab.fUrl = url;
    tab.fAwaitsAnswer = true;
    tab.fTitle.clear();
    tab.fIcon = { };
    tab.fCanGoBack = tab.fCanGoForward = false;
    tab.fBrowserNavigation = url;
    if (hadPage || &tab == tab.window().selected())
        createPage(tab);
    changed(tab, AddressChanged | TitleChanged | IconChanged | HistoryChanged | OffTheRecordChanged);
    tabsChanged();
    saveSoon();
}

void Browser::reloadOffTheRecord(Tab& tab)
{
    if (canGoOffTheRecord(tab))
        startOffTheRecord(tab, tab.fUrl);
}

void Browser::endOffTheRecord(Tab& tab, const std::string& url)
{
    if (!tab.fOtr)
        return;
    if (log::Names())
        g_message("Summit: an off-the-record tab %s", url.empty() ? "ended its visit" : "left its site");
    moveTabToVisit(tab, nullptr, url.empty() ? homeUrl() : url);
}

} // namespace summit::desktop

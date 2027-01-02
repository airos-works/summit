// Forget This Site (#328): the site's pages end before its data is removed,
// and load again afterwards. The application leads (main.cpp, BeginSiteStep());
// every normal window does its part here.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"
#include <Application.h>
#include <MessageRunner.h>
#include <algorithm>
#include <nlohmann/json.hpp>

namespace summit {
namespace {
constexpr uint64 kSiteFramesQuery = (uint64(1) << 61) + 41, kSitePageQuery = (uint64(1) << 61) + 42;
// Longer than this nothing is waited for: a page that has not gone by then
// loses its process.
constexpr bigtime_t kStopTime = 1000000;

// Frames of the site in another site's page: its own ones and those in frames
// it can read. What lies deeper, in another site's frame, is out of reach.
// replace() leaves the page's history as it is.
constexpr const char* kStopFrames = R"JS((() => {
const site = SITE;
if (globalThis.summitStopped)
    return globalThis.summitStopped.every(entry => entry[2]);
const ofSite = address => {
    try { const host = new URL(address).hostname; return host === site || host.endsWith('.' + site); } catch { return false; }
};
const found = globalThis.summitStopped = [];
const look = page => {
    for (const frame of page.querySelectorAll('iframe, frame')) {
        if (ofSite(frame.src))
            found.push([frame, frame.src, !frame.contentWindow]);
        else {
            let inner = null;
            try { inner = frame.contentDocument; } catch { }
            if (inner)
                look(inner);
        }
    }
};
look(document);
for (const entry of found) {
    if (entry[2])
        continue;
    entry[0].addEventListener('load', () => entry[2] = true, { once: true });
    entry[0].contentWindow.location.replace('about:blank');
}
return !found.length;
})())JS";

constexpr const char* kLoadFrames = R"JS((() => {
for (const [frame, address] of globalThis.summitStopped ?? []) {
    // Set again it loads, without a step in the page's history.
    if (frame.src === address)
        frame.src = address;
}
delete globalThis.summitStopped;
})())JS";

// The page itself, where its process also shows another site's tab.
constexpr const char* kEmptyPage = "location.href === 'about:blank' || (location.replace('about:blank'), false)";

std::string With(std::string script, const std::string& site)
{
    return script.replace(script.find("SITE"), 4, nlohmann::json(site).dump());
}
}

bool BrowserWindow::ShowsSite(const Tab& tab, const std::string& site) const
{
    const std::string host = ShieldSite(tab), domain = RegistrableDomain(host);
    return !Unrecorded(tab) && !host.empty() && (domain.empty() ? host : domain) == site;
}

bool BrowserWindow::SiteStoppingMessage(BMessage& message)
{
    switch (message.what) {
    case kSiteStep: {
        const int32 step = message.GetInt32("step", 0);
        if (step == kSiteStop) StopSite(message);
        else if (step == kSiteStart) StartSite();
        else {
            BMessage done(kSiteStepDone);
            done.AddUInt64("token", message.GetUInt64("token", 0));
            done.AddMessenger("window", BMessenger(this));
            const std::string site = message.GetString("site", "");
            for (const auto& tab : fTabs)
                if (tab.processID > 0 && !tab.processExited && !ShowsSite(tab, site)) done.AddInt32("process", tab.processID);
            be_app->PostMessage(&done);
        }
        return true;
    }
    case kSiteStoppingCheck:
        CheckSiteStopping();
        return true;
    case B_WEBKIT_JAVASCRIPT_RESULT: {
        const uint64 query = message.GetUInt64("identifier", 0);
        if (query != kSiteFramesQuery && query != kSitePageQuery) return false;
        BMessenger view;
        const Tab* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
        if (!tab || !fSiteStopping) return true;
        const bool done = std::string(message.GetString("result", "")) == "true";
        if (query == kSitePageQuery) {
            if (done) fSiteStopping->emptying.erase(tab->id);
        } else if (done || message.HasString("error")) fSiteStopping->asked.erase(tab->id);
        return true;
    }
    }
    return false;
}

// Its tabs' processes end. One that also shows another site's tab (a pop-up
// and its opener) stays: there the tab gets an empty page instead.
void BrowserWindow::StopSite(const BMessage& message)
{
    StartSite();
    fSiteStopping = std::make_unique<SiteStopping>();
    auto& stopping = *fSiteStopping;
    stopping.token = message.GetUInt64("token", 0);
    stopping.site = message.GetString("site", "");
    stopping.until = system_time() + kStopTime;
    std::set<int32> others;
    int32 process = 0;
    for (int32 i = 0; message.FindInt32("process", i, &process) == B_OK; ++i) others.insert(process);
    std::vector<Tab*> ending;
    for (auto& tab : fTabs) {
        // Those that are still to load too.
        if (ShowsSite(tab, stopping.site)) tab.byForgetting.Begin();
        if (tab.processID <= 0 || tab.processExited || !tab.deferredURL.empty() || Unrecorded(tab)) continue;
        if (!ShowsSite(tab, stopping.site)) stopping.asked.insert(tab.id);
        else if (others.count(tab.processID)) {
            stopping.emptying.insert(tab.id);
            stopping.emptied[tab.id] = LoadableURL(tab.url);
            // Its question before leaving is not asked.
            tab.view->SetBeforeUnloadBehavior(B_WEBKIT_BEFORE_UNLOAD_PROCEED);
        } else ending.push_back(&tab);
    }
    stopping.framed = stopping.asked;
    // All are marked before the first goes: tabs of one process end together.
    for (auto* tab : ending) {
        tab->endedForSite = true;
        stopping.ended.insert(tab->id);
    }
    for (auto* tab : ending) tab->view->TerminateWebProcess();
    BMessage check(kSiteStoppingCheck);
    stopping.timer = std::make_unique<BMessageRunner>(BMessenger(this), &check, 50000);
    CheckSiteStopping();
}

void BrowserWindow::CheckSiteStopping()
{
    if (!fSiteStopping || !fSiteStopping->timer) return;
    auto& stopping = *fSiteStopping;
    const bool late = system_time() >= stopping.until;
    bool waiting = false;
    for (const int64 id : std::set<int64>(stopping.ended)) {
        const Tab* tab = FindTabByID(id);
        waiting |= tab && !tab->processExited;
    }
    for (const int64 id : std::set<int64>(stopping.asked)) {
        Tab* tab = FindTabByID(id);
        if (!tab || tab->processExited) stopping.asked.erase(id);
        else tab->view->EvaluateJavaScriptIsolated(With(kStopFrames, stopping.site).c_str(), BMessenger(this), kSiteFramesQuery, tab->loadGeneration, true);
    }
    for (const int64 id : std::set<int64>(stopping.emptying)) {
        Tab* tab = FindTabByID(id);
        if (!tab || tab->processExited) stopping.emptying.erase(id);
        else if (!late) tab->view->EvaluateJavaScriptIsolated(kEmptyPage, BMessenger(this), kSitePageQuery, tab->loadGeneration, true);
        else {
            tab->endedForSite = true;
            stopping.ended.insert(id);
            stopping.emptied.erase(id);
            tab->view->TerminateWebProcess();
        }
    }
    if (!late && (waiting || !stopping.asked.empty() || !stopping.emptying.empty())) return;
    stopping.timer.reset();
    BMessage done(kSiteStepDone);
    done.AddUInt64("token", stopping.token);
    done.AddMessenger("window", BMessenger(this));
    be_app->PostMessage(&done);
}

void BrowserWindow::StartSite()
{
    const auto stopping = std::move(fSiteStopping);
    if (!stopping) return;
    for (const int64 id : stopping->ended) {
        Tab* tab = FindTabByID(id);
        if (!tab) continue;
        const bool gone = tab->processExited;
        tab->endedForSite = false;
        // One the user has sent elsewhere since is not disturbed.
        if (!gone) continue;
        tab->byForgetting.Begin();
        BMessage reload(kReloadTab);
        reload.AddBool("automatic", true);
        reload.AddInt64("id", id);
        PostMessage(&reload);
    }
    for (const auto& [id, address] : stopping->emptied) {
        Tab* tab = FindTabByID(id);
        if (!tab) continue;
        tab->view->SetBeforeUnloadBehavior(B_WEBKIT_BEFORE_UNLOAD_PROMPT);
        const std::string script = "if (location.href === 'about:blank') location.replace(" + nlohmann::json(address).dump() + ")";
        tab->byForgetting.Begin();
        if (!tab->processExited) tab->view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(), 0, tab->loadGeneration, true);
    }
    for (const int64 id : stopping->framed)
        if (Tab* tab = FindTabByID(id); tab && !tab->processExited)
            tab->view->EvaluateJavaScriptIsolated(kLoadFrames, BMessenger(), 0, tab->loadGeneration, true);
}
} // namespace summit
#endif

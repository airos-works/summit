// The shield button and its panel (#319): what Summit's protections did on
// the page, kept per tab from the engine's protection events, and the site's
// choices, changed through the application (kSitePermissionChange) and
// applied by reloading the page.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "core/ContentBlockerService.h"
#include "DownloadList.h"
#include "LinkPrivacyService.h"
#include "LossAlert.h"
#include "Messages.h"
#include "PrivacyStatsService.h"
#include "ProtectionEvents.h"
#include "SharedProfile.h"
#include "ShieldPanel.h"
#include "core/ContentBlocker.h"
#include "core/Profile.h"
#include "core/LoadError.h"
#include <StringView.h>
#include <Alert.h>
#include <Application.h>
#include <Invoker.h>
#include <MessageRunner.h>
#include <cstring>
#include <nlohmann/json.hpp>

namespace summit {
namespace {
// The panel's state is sent again a moment after the page changes it, once
// for a burst of events.
constexpr uint32 kShieldPanelRefresh = 'sdpr';
constexpr bigtime_t kShieldPanelRefreshDelay = 200000;

// What the panel says about a reason.
std::string ReasonText(const PageProtections::Reason& reason)
{
    if (reason.kind == "cookies") return "Cross-site cookies withheld";
    if (reason.kind == "https") return "Upgraded to HTTPS";
    if (reason.kind == "cloaked")
        return reason.cname.empty() ? "Cloaked tracker" : "Cloaked tracker (alias of " + reason.cname + ")";
    if (reason.kind == "page") {
        // A page the lists block whole (#636).
        const auto block = ContentBlockerService::Shared().PageBlockOf(reason.list);
        return (block.dangerous ? "Dangerous page stopped (" : "Page stopped (") + block.title + ")";
    }
    const std::string title = ContentBlockerService::Shared().WhyBlocked(reason.sampleURL, reason.list).title;
    if (reason.kind == "redirected") return title.empty() ? "Stand-in served" : "Stand-in served (" + title + ")";
    return title.empty() ? "Blocked" : "Blocked by " + title;
}

const char* LevelLabel(const std::string& level)
{
    return level == "off" ? "Off" : level == "aggressive" ? "Aggressive" : "Standard";
}
}

bool BrowserWindow::ShieldMessage(BMessage& message)
{
    switch (message.what) {
#ifdef B_WEBKIT_HAS_SHIELDS
    case B_WEBKIT_PROTECTION_EVENT: {
        BMessenger sender;
        ProtectionEvent event;
        if (message.FindMessenger("view", &sender) != B_OK || !ProtectionEventFrom(message, event)) return true;
        Tab* tab = FindTab(sender);
        if (!tab) return true;
        // The privacy statistics (#342) count normal windows' pages only.
        if (!Unrecorded(*tab)) RecordForStatistics(event);
        // Late requests of the page the tab is leaving are not the new one's.
        if (!tab->protectionsLeft.empty() && event.pageURL == tab->protectionsLeft && event.kind != "https") return true;
        // The access ledger (#471): what a script read, not a request stopped.
        bool newAttempt = false;
        const bool added = event.kind == "read" ? tab->protections.AddRead(event.url, event.type, &newAttempt)
            : tab->protections.Add(event.kind, event.url, event.list, event.cname);
        // The Privacy Report's count (#471), normal windows only.
        if (newAttempt && !Unrecorded(*tab)) PrivacyStatsService::Shared().RecordFingerprinting();
        if (added && tab->id == fSelected) RefreshShield();
        return true;
    }
#endif
    case kLinkPrivacyEvent: {
        BMessenger sender;
        Tab* tab = message.FindMessenger("view", &sender) == B_OK ? FindTab(sender) : nullptr;
        if (!tab) return true;
        const std::string kind = message.GetString("kind", "");
        if (tab->linkPrivacyPendingAt && system_time() - tab->linkPrivacyPendingAt > 10000000) tab->linkPrivacyPending.clear();
        tab->linkPrivacyPendingAt = system_time();
        if (kind == "parameters")
            tab->linkPrivacyPending.emplace_back(kind, std::to_string(message.GetInt32("count", 1)));
        else if (kind == "redirect")
            tab->linkPrivacyPending.emplace_back(kind, message.GetString("site", ""));
        return true;
    }
    case B_WEBKIT_STATE_CHANGED: {
        // Seen before WebKitStateChanged takes it (the tab still has the
        // page it leaves); not consumed.
        BMessenger sender;
        Tab* tab = message.FindMessenger("view", &sender) == B_OK ? FindTab(sender) : nullptr;
        if (!tab) return false;
        uint64 generation = 0;
        const bool loading = message.GetBool("loading", false);
        // A script-initiated load can reuse the generation, or publish
        // it before loading starts. Count the transition into loading
        // too. Same-document changes (loading false) keep their count.
        if (loading && message.FindUInt64("loadGeneration", &generation) == B_OK
            && (generation > tab->loadGeneration || (generation == tab->loadGeneration && !tab->loading)))
            ProtectionsNewPage(*tab, tab->url, message.GetString("url", ""));
        else if (!loading && !tab->protectionsLeft.empty())
            tab->protectionsLeft.clear();
        return false;
    }
    case kProfileChanged: {
        // A site's choices changed, here or in another window (a private
        // session's only for private windows), or the blocker's level the
        // panel names; not consumed.
        const uint32 changes = message.GetUInt32("changes", 0);
        if ((changes & SharedProfile::kSettingsChanged)
            || ((changes & SharedProfile::kShieldsChanged) && (fPrivate || !message.GetBool("private", false))))
            RefreshShield();
        return false;
    }
    case kToggleShieldPanel:
        ToggleShieldPanel();
        return true;
    case kShieldPanelClosed: {
        BMessenger panel;
        if (message.FindMessenger("panel", &panel) != B_OK || panel != fShieldPanel) return true;
        fShieldPanel = {};
        if (message.GetBool("deactivated", false)) fShieldPanelClosedAt = system_time();
        return true;
    }
    case kShieldPanelRefresh: {
        fShieldPanelUpdatePending = false;
        const Tab* tab = FindTabByID(fShieldPanelTab);
        if (!fShieldPanel.IsValid() || !tab) return true;
        BMessage state = ShieldState(*tab);
        fShieldPanel.SendMessage(&state);
        return true;
    }
    case kShieldChange: {
        const Tab* tab = FindTabByID(fShieldPanelTab);
        const std::string site = tab ? ShieldSite(*tab) : std::string();
        if (site.empty()) return true;
        // A Tor window's protections are all on, with no exceptions (#462).
        if (fTor) {
            fStatus->SetText("Protections cannot be turned off in Tor windows.");
            if (fShieldPanel.IsValid()) {
                BMessage state = ShieldState(*tab);
                fShieldPanel.SendMessage(&state);
            }
            return true;
        }
        // Only HTTPS turned on again ends this session's Continue to http.
        if (!strcmp(message.GetString("permission", ""), "https-only") && message.GetInt32("state", -1) != 0)
            ForgetContinuedOverHttp(LoadFailureHost(tab->url));
        BMessage change(kSitePermissionChange);
        change.AddString("permission", message.GetString("permission", ""));
        change.AddString("origin", site.c_str());
        change.AddInt32("state", message.GetInt32("state", -1));
        // A private window's choices last for its session only, as do an
        // off-the-record visit's (#345; the private session's choices).
        if (Unrecorded(*tab)) change.AddBool("private", true);
        be_app->PostMessage(&change);
        // Comes back once the application has given the change to the
        // engine: the page is then loaded again with it.
        BMessage applied(kShieldsApplied);
        applied.AddMessenger("reply_to", BMessenger(this));
        applied.AddInt64("tab", tab->id);
        be_app->PostMessage(&applied);
        return true;
    }
    case kForgetSiteRequested: {
        const Tab* tab = FindTabByID(fShieldPanelTab);
        const std::string site = tab ? ShieldSite(*tab) : std::string();
        AskToForgetSite(site);
        return true;
    }
    case kForgetSiteConfirmed: {
        const std::string site = message.GetString("site", "");
        if (message.GetInt32("which", 0) != 1 || site.empty()) return true;
        BMessage forget(kForgetSite);
        forget.AddString("site", site.c_str());
        be_app->PostMessage(&forget);
        // Its pages load again without what they kept.
        for (const auto& tab : fTabs)
            if (ShieldSite(tab) == site) {
                BMessage reload(kReloadTab);
                reload.AddBool("automatic", true);
                reload.AddInt64("id", tab.id);
                PostMessage(&reload);
            }
        return true;
    }
    case kShieldsApplied: {
        BMessage reload(kReloadTab);
        reload.AddBool("automatic", true);
        reload.AddInt64("id", message.GetInt64("tab", 0));
        PostMessage(&reload);
        return true;
    }
    default:
        return false;
    }
}

void BrowserWindow::ProtectionsNewPage(Tab& tab, const std::string& left, const std::string& next)
{
    tab.protections.Clear();
    // Reloading the same address, its new requests cannot be told from the
    // old page's: all count.
    tab.protectionsLeft = next == left ? std::string() : left;
    // The filter acted just before this load started (#324, #326).
    if (!tab.linkPrivacyPending.empty() && system_time() - tab.linkPrivacyPendingAt < 10000000)
        for (const auto& [kind, detail] : tab.linkPrivacyPending)
            kind == "parameters" ? tab.protections.Add(kind, next, detail, "") : tab.protections.Add(kind, detail, "", "");
    tab.linkPrivacyPending.clear();
    if (tab.id == fSelected) RefreshShield();
}

std::string BrowserWindow::ShieldSite(const Tab& tab) const
{
    // Only web pages: the start page, internal pages and files have no
    // protections to choose.
    if (tab.url.rfind("http://", 0) != 0 && tab.url.rfind("https://", 0) != 0) return {};
    return CrossSiteCookieSite(tab.url);
}

SiteShieldChoices BrowserWindow::ShieldChoicesFor(const std::string& site, bool unrecorded) const
{
    return site.empty() || fTor ? SiteShieldChoices() : fShared->ShieldChoices(site, fPrivate || unrecorded);
}

void BrowserWindow::RefreshShield()
{
    Tab* tab = ActiveTab();
    const std::string site = tab && !tab->processExited ? ShieldSite(*tab) : std::string();
    // Compatibility mode (#628) has them down too.
    const auto shields = site.empty() ? SiteShields() : ShieldChoicesFor(site, Unrecorded(tab)).shields;
    const bool down = !site.empty() && (shields.off || shields.compatibility);
    SetAddressShield(!site.empty(), tab ? tab->protections.Stopped() : 0, down);
    if (!fShieldPanel.IsValid()) return;
    // The panel is about one page: another tab, or a page off the web, closes it.
    if (site.empty() || tab->id != fShieldPanelTab) CloseShieldPanel();
    else SendShieldPanelState();
}

void BrowserWindow::SendShieldPanelState()
{
    if (!fShieldPanel.IsValid() || fShieldPanelUpdatePending) return;
    fShieldPanelUpdatePending = true;
    BMessage refresh(kShieldPanelRefresh);
    BMessageRunner::StartSending(BMessenger(this), &refresh, kShieldPanelRefreshDelay, 1);
}

void BrowserWindow::ToggleShieldPanel()
{
    if (fShieldPanel.IsValid()) {
        CloseShieldPanel();
        return;
    }
    // A click on the button while the panel was open took the focus from the
    // panel, which closed; the click is done with.
    if (fShieldPanelClosedAt && system_time() - fShieldPanelClosedAt < 500000) {
        fShieldPanelClosedAt = 0;
        return;
    }
    const Tab* tab = ActiveTab();
    if (!tab || ShieldSite(*tab).empty()) return;
    float width = 0;
    const BRect anchor = ShieldPanelAnchor(width);
    fShieldPanelTab = tab->id;
    fShieldPanelUpdatePending = false;
    auto* panel = new ShieldPanel(this, anchor, ShieldState(*tab), width);
    fShieldPanel = BMessenger(panel);
    panel->Show();
}

void BrowserWindow::CloseShieldPanel(bool wait)
{
    if (wait) {
        if (fShieldPanel.LockTarget()) {
            BLooper* looper = nullptr;
            fShieldPanel.Target(&looper);
            looper->Quit();
        }
    } else if (fShieldPanel.IsValid()) fShieldPanel.SendMessage(B_QUIT_REQUESTED);
    fShieldPanel = {};
}

BMessage BrowserWindow::ShieldState(const Tab& tab) const
{
    BMessage state(kShieldPanelState);
    const std::string site = ShieldSite(tab);
    const auto choices = ShieldChoicesFor(site, Unrecorded(tab));
    const std::string level = fShared->Read([](const Profile& profile) { return profile.contentBlocking; });
    const auto& page = tab.protections;
    state.AddString("site", site.c_str());
    state.AddBool("private", Unrecorded(tab));
    state.AddBool("down", choices.shields.off);
    // Compatibility mode (#628).
    state.AddBool("compatibility", choices.shields.compatibility);
    state.AddInt32("blocking", choices.blockerOff ? 0 : choices.shields.blocking == "standard" ? 1
        : choices.shields.blocking == "aggressive" ? 2 : -1);
    state.AddString("default_level", LevelLabel(level));
    state.AddBool("level_off", level == "off");
    state.AddBool("cross_site_cookies", choices.crossSiteCookies);
    state.AddBool("scripts_off", choices.shields.scriptsOff);
    state.AddBool("fingerprinting_off", choices.fingerprintingOff);
    state.AddBool("fingerprinting_choices", SiteFingerprintingChoices());
    state.AddBool("https_only", choices.shields.httpsOnly);
    // #343: the site's choice (1 on, 0 off, -1 default), the setting for
    // every site, whether this page came over https, and whether the user
    // chose Continue to http Site for its host this session.
    state.AddInt32("https_only_state", choices.shields.httpsOnly ? 1 : choices.shields.httpsOnlyOff ? 0 : -1);
    state.AddBool("https_everywhere", fTor || fShared->Read([](const Profile& profile) { return profile.httpsOnly; }));
    state.AddBool("secure", tab.url.rfind("https://", 0) == 0);
    state.AddBool("https_continued", tab.url.rfind("http://", 0) == 0 && ContinuedOverHttp(LoadFailureHost(tab.url)));
    // Private choices last for that session. Never reveal normal visits.
    const auto policy = fShared->Read([&](const Profile& profile) {
        if (fTor) return Profile::Hardening { true, true, false };
        if (!Unrecorded(tab)) return profile.HardeningFor(tab.url);
        const bool on = profile.hardenedEverywhere || profile.hardenUnfamiliar;
        return Profile::Hardening { on, on, profile.hardenUnfamiliar };
    });
    state.AddInt32("hardened", choices.shields.hardened ? 1 : choices.shields.hardenedOff ? 0 : -1);
    state.AddBool("hardened_default", policy.defaultOn);
    state.AddBool("unfamiliar", policy.unfamiliar && !choices.shields.hardened && !choices.shields.hardenedOff);
    state.AddBool("cookie_notices_shown", choices.shields.cookieNoticesShown);
    state.AddInt32("stopped", int32(page.Stopped()));
    state.AddInt32("cookies", int32(page.cookies));
    state.AddInt32("https", int32(page.https));
    state.AddInt32("hidden", int32(page.hidden));
    state.AddBool("cookie_notice_hidden", page.cookieNoticeHidden);
    // #324, #326, #328.
    state.AddInt32("parameters", int32(page.parameters));
    for (const auto& redirector : page.redirectsSkipped) state.AddString("redirect_skipped", redirector.c_str());
    const auto [removeParameters, forgetAll] = fShared->Read([](const Profile& profile) {
        return std::make_pair(profile.removeTrackingParameters, profile.forgetSitesOnClose);
    });
    state.AddBool("link_tracking_kept", choices.shields.linkTrackingKept);
    state.AddBool("link_tracking_off", !removeParameters && !Unrecorded(tab));
    state.AddInt32("forget_on_close", choices.shields.forgetOnClose ? 1 : choices.shields.keepSignedIn ? 0 : -1);
    state.AddBool("forget_all_on_close", forgetAll);
    // #639: the index of the site's user agent and web fonts choices.
    const auto& agents = SiteUserAgentChoices();
    for (size_t i = 1; i < agents.size(); ++i)
        if (choices.shields.userAgent == agents[i].id) state.AddInt32("user_agent", int32(i));
    const auto& fonts = WebFontChoices();
    const std::string fontsDefault = fShared->Read([](const Profile& profile) { return profile.webFonts; });
    for (size_t i = 0; i < fonts.size(); ++i) {
        if (choices.shields.webFonts == fonts[i].id) state.AddInt32("web_fonts", int32(i));
        if (fontsDefault == fonts[i].id) state.AddString("web_fonts_default", fonts[i].label);
    }
    state.AddBool("reader_always", choices.shields.readerAlways);
    for (const auto& entry : page.sites) {
        BMessage row;
        row.AddString("site", entry.site.c_str());
        row.AddInt32("count", int32(entry.count));
        for (const auto& reason : entry.reasons) {
            row.AddString("reason", ReasonText(reason).c_str());
            row.AddInt32("reason_count", int32(reason.count));
        }
        state.AddMessage("row", &row);
    }
    // The page's link (#324, #326): parameters removed, redirectors skipped.
    if (page.parameters || !page.redirectsSkipped.empty()) {
        BMessage row;
        row.AddString("site", "Link tracking");
        row.AddInt32("count", int32(page.parameters + page.redirectsSkipped.size()));
        if (page.parameters) {
            row.AddString("reason", page.parameters == 1 ? "Tracking parameter removed" : "Tracking parameters removed");
            row.AddInt32("reason_count", int32(page.parameters));
        }
        for (const auto& redirector : page.redirectsSkipped) {
            row.AddString("reason", ("Skipped a tracking redirect through " + redirector).c_str());
            row.AddInt32("reason_count", 0);
        }
        state.AddMessage("row", &row);
    }
    // The access ledger (#471): what scripts read that tells machines apart.
    if (!page.readers.empty()) {
        BMessage row;
        row.AddString("site", "Read by scripts");
        for (const auto& reader : page.readers) {
            const std::string text = reader.site + " — " + reader.Description();
            row.AddString("reason", text.c_str());
            row.AddInt32("reason_count", 0);
        }
        state.AddMessage("row", &row);
    }
    // Hiding rules other than cookie notices': the lists that hid part of
    // the page (once per page each, so without a count).
    if (!page.hidingLists.empty()) {
        BMessage row;
        row.AddString("site", "Hidden on this page");
        for (const auto& list : page.hidingLists) {
            const std::string title = ContentBlockerService::Shared().WhyBlocked(std::string(), list).title;
            row.AddString("reason", (title.empty() ? list : title).c_str());
            row.AddInt32("reason_count", 0);
        }
        state.AddMessage("row", &row);
    }
    return state;
}

std::string BrowserWindow::ProtectionsJSON(const Tab& tab) const
{
    using json = nlohmann::json;
    const std::string site = ShieldSite(tab);
    const auto choices = ShieldChoicesFor(site, Unrecorded(tab));
    const auto& page = tab.protections;
    json bySite = json::array();
    for (const auto& entry : page.sites) {
        json reasons = json::array();
        for (const auto& reason : entry.reasons) {
            json item = {{"kind", reason.kind}, {"why", ReasonText(reason)}, {"count", reason.count}};
            if (!reason.list.empty()) item["list"] = reason.list;
            if (!reason.cname.empty()) item["cname"] = reason.cname;
            reasons.push_back(item);
        }
        bySite.push_back({{"site", entry.site}, {"count", entry.count}, {"reasons", reasons}});
    }
    json report = {{"url", tab.url}, {"site", site}, {"private", Unrecorded(tab)}, {"blocked", page.blocked},
        {"redirected", page.redirected}, {"cloaked", page.cloaked}, {"cookies", page.cookies}, {"https", page.https},
        {"hidden", page.hidden}, {"badge", page.Stopped()}, {"cookieNoticeHidden", page.cookieNoticeHidden},
        {"hidingLists", page.hidingLists}, {"by_site", bySite}, {"parametersRemoved", page.parameters},
        {"redirectsSkipped", page.redirectsSkipped}};
    // The access ledger (#471).
    json reads = json::array();
    for (const auto& reader : page.readers)
        reads.push_back({{"site", reader.site}, {"surfaces", reader.surfaces}, {"fingerprinting", reader.Fingerprinting()}});
    report["reads"] = reads;
    report["fingerprinters"] = page.Fingerprinters();
    if (!site.empty())
        report["choices"] = {{"shieldsDown", choices.shields.off},
            {"blocking", choices.blockerOff ? "off" : choices.shields.blocking.empty() ? "default" : choices.shields.blocking},
            {"crossSiteCookies", choices.crossSiteCookies}, {"scriptsOff", choices.shields.scriptsOff},
            {"fingerprintingOff", choices.fingerprintingOff}, {"httpsOnly", choices.shields.httpsOnly},
            {"cookieNoticesShown", choices.shields.cookieNoticesShown}, {"linkTrackingKept", choices.shields.linkTrackingKept},
            {"forgetOnClose", choices.shields.forgetOnClose}, {"keepSignedIn", choices.shields.keepSignedIn}};
    return report.dump();
}

void BrowserWindow::ReportOpenSites(bool closing)
{
    // Web apps' windows are tabs too. Private and Tor windows' sites are
    // reported for their "this visit" permissions only (#344, "kind"); they
    // are not forgotten when closed (their session goes with them).
    std::set<std::string> sites;
    if (!closing)
        for (const auto& tab : fTabs)
            // An off-the-record visit's site is in no session of the window's (#345).
            if (auto site = ShieldSite(tab); !site.empty() && !tab.offTheRecord) sites.insert(site);
    if (closing && !fSitesReported) return;
    if (fSitesReported && sites == fReportedSites && !closing) return;
    if (!fSitesReported) fSitesMessenger = BMessenger(this);
    fSitesReported = true;
    fReportedSites = sites;
    BMessage report(kOpenSites);
    report.AddMessenger("window", fSitesMessenger);
    report.AddInt32("kind", fTor ? 2 : fPrivate ? 1 : 0);
    if (closing) report.AddBool("closed", true);
    for (const auto& site : sites) report.AddString("site", site.c_str());
    be_app->PostMessage(&report);
}

void BrowserWindow::AskToForgetSite(const std::string& site)
{
    if (site.empty() || fPrivate) return;
    // The whole site goes (main.cpp ForgetSite): name it, not the host.
    const std::string domain = RegistrableDomain(site);
    const std::string whole = domain.empty() ? site : domain;
    const bool folders = fShared->Read([&](const Profile& profile) {
        return std::any_of(profile.liveFolders.begin(), profile.liveFolders.end(),
            [&](const auto& folder) { return RegistrableDomain(live::PageURL(folder)) == whole; });
    });
    const auto downloads = DownloadList::Default().AllEntries();
    const bool paused = std::any_of(downloads.begin(), downloads.end(), [&](const DownloadList::Entry& entry) {
        return entry.state == DownloadStatus::State::Paused && !entry.privateBrowsing
            && (RegistrableDomain(entry.url) == whole || RegistrableDomain(entry.requestURL) == whole);
    });
    const std::string text = "Forget " + whole + "?\n\nIts cookies, stored data and cache, its pages in History, the values typed into its forms"
        + (folders ? ", its live folders" : "") + " and its permissions and protection choices are removed."
        + (paused ? " Paused downloads from it are cancelled." : "") + " Saved passwords stay.";
    auto* alert = LossAlert("Forget This Site", text.c_str(), "Forget");
    BMessage* reply = new BMessage(kForgetSiteConfirmed);
    reply->AddString("site", site.c_str());
    alert->Go(new BInvoker(reply, this));
}
}
#endif

// Summit for Linux: the privacy protections air/OS and Android have, on the
// WPE engine (#483): the built-in ad and tracker blocker (#318, shared
// core/ContentBlockerService over the engine's webkit_summit_content_blocker_*,
// as Android's ContentBlockerJni.cpp), fingerprinting protection (#322, #323:
// webkit_summit_fingerprinting_*), and link tracking protection (#324, #326:
// core/LinkPrivacy's rules applied to the tabs' navigations, Brave's lists
// updated weekly as air/OS's LinkPrivacyService does).
#pragma once

#include "core/ContentBlockerService.h"
#include "core/PrivacyStats.h"
#include "core/SiteForgetting.h"

#include <wpe/webkit.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::linkprivacy {
class Rules;
}

namespace summit::desktop {

class Browser;

// A file of resources/ built into Summit ("content-blocker/easylist.txt"),
// or "" when there is none.
std::string_view BuiltInResource(std::string_view path);

// A block list as Summit's own request (#417: the generic user agent and
// Preferences' proxy; no cookies), conditional on etag / lastModified (304:
// unchanged): the blocker's, link privacy's and Safe Browsing's lists. Any
// thread; stopping cancels it.
summit::ContentBlockerPlatform::Download DownloadBlockList(const std::string& url, const std::string& etag, const std::string& lastModified,
    bool plainHTTP, const std::atomic<bool>& stopping, std::string& error);

class Protections {
public:
    explicit Protections(Browser&);
    ~Protections();

    // Once, before the first page: the lists compiled at an earlier start
    // apply, and the updater starts (its first check waits a while).
    void start(const std::filesystem::path& directory);
    // A network session was made (the normal, private or Tor one): its
    // fingerprinting and content blocker choices.
    void sessionCreated(WebKitNetworkSession*);
    // The private or Tor session was made or ended: at Off the blocker's
    // lists are in use while one exists (#559).
    void privateSessionsChanged();
    // Preferences changed: the blocker's level and fingerprinting protection
    // for the pages loaded from now on.
    void apply();
    // Whether pages at the start wait for the blocker's lists (#858): not
    // when it is off, also when a private window has its lists in use then.
    bool pagesWaitForLists() const;
    // Whether the engine has the blocker (false: Preferences says so).
    bool blockerAvailable() const;

    // A tab's navigation to url from the page at source ("" for none): where
    // it should go instead (a tracking redirector skipped, tracking
    // parameters removed), or nullopt to let it go.
    std::optional<std::string> filterNavigation(const std::string& url, const std::string& source, bool isPrivate) const;
    // Copy Clean Link.
    std::string cleanForSharing(const std::string& url) const;
    std::string copiedAddress(const std::string& url, bool removeTrackingParameters, bool isPrivate) const;
    // A site's shield choices changed (or were forgotten): the engine gets
    // them for its next pages.
    void siteChanged(const std::string& site);
    // A tab's page was made: click-to-load placeholders for the embedded
    // players and posts the "summit-embeds" list stops (#469).
    void pageCreated(WebKitWebView*);

    // The Privacy Report (#342, #483): what the protections of normal
    // windows did in the last 30 days (core/PrivacyStats, kept in
    // privacy-stats.json beside the blocker's folder; written half a minute
    // after a change and at quit). The page summit:privacy-report shows it.
    void recordParametersStripped();
    void recordDangerousBlocked();
    // Clear History: the days from since on (0: all of them); Forget This Site.
    void forgetStatisticsSince(int64_t since);
    void forgetStatisticsSite(const std::string& site);
    std::string privacyReportPage();
    void saveStatistics();

    // Bounce tracking (#326, #483; Preferences' "Forget sites that pages
    // only bounce through", Profile::forgetBounceTrackers), as air/OS's
    // LinkPrivacyService and main.cpp: a normal window's main-frame
    // navigation from the page at source to target, and the user's clicks
    // and keys in a page (interacted). Sites a navigation only went through
    // (a server redirect, or a page that moved on by itself to another
    // site) lose their cookies and storage an hour later unless the user
    // acted on them in the last 45 days, one of their tabs is open, or they
    // are kept signed in or allowed cross-site cookies. Kept in
    // bounce-sites.json beside the blocker's folder.
    void navigationDecided(const std::string& source, const std::string& target, bool redirect, bool userGesture, bool formSubmission,
        bool browserInitiated);
    void interacted(const std::string& url);
    void forgetBouncesSite(const std::string& site);
    // What was recorded from since on (0: all of it). The sites in withData
    // stay known as used, at the time given: what they kept (a sign-in) is not
    // that of a site only bounced through.
    void forgetBouncesSince(int64_t since, const std::set<std::string>& withData, int64_t usedAt);
    void saveBounces();
    // The first-run setup let Summit's own connections go (#647): the link
    // lists that waited are fetched now if due.
    void ownConnectionsReleased() { scheduleLinkListUpdate(5); }

private:
    // The sessions made so far (normal, private, Tor).
    std::vector<WebKitNetworkSession*> sessions() const;
    void giveBlockerChoices(WebKitNetworkSession*);
    void giveBlendIn(WebKitNetworkSession*);
    void loadLinkRules();
    void scheduleLinkListUpdate(unsigned seconds);
    void updateLinkLists();
    static void embedsMessage(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer self);
    static void protectionEvent(guint64 page, const char* kind, const char* url, const char* list, const char* type, const char* cname,
        const char* pageURL, gpointer self);

    Browser& fBrowser;
    std::shared_ptr<summit::linkprivacy::Rules> fRules;
    std::filesystem::path fLinkListDirectory;
    guint fLinkListSource = 0;
    bool fStarted = false;
    summit::PrivacyStats fStats;
    std::filesystem::path fStatsPath;
    guint fStatsSave = 0;
    summit::forgetting::Bounces fBounces;
    std::filesystem::path fBouncesPath;
    bool fBouncesDirty = false;
    guint fBounceSweep = 0;
    void sweepBounces();
    bool fStatsDirty = false;
    void statisticsChanged();
};

} // namespace summit::desktop

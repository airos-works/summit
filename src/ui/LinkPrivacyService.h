#pragma once
// Tracking parameters and tracking redirects (#324, #326), and the sites a
// page only bounced through. The rules are Brave's lists (resources/link-
// privacy), built into Summit and updated with the filter lists; they act in
// the engine's navigation filter (BWebKitContext::SetNavigationFilter), before
// a navigation's request is sent.
#include "core/LinkPrivacy.h"
#include "core/SiteForgetting.h"
#include <Messenger.h>
#include <SupportDefs.h>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

class BWebKitNavigationFilter;

namespace summit {

// What the filter did, sent to the tab's window (its "view" is the tab's
// BWebKitView messenger) before the cleaned page loads: "kind" "parameters"
// (with "count") or "redirect" (with "site", the redirector skipped), "url"
// the address loaded instead.
constexpr uint32 kLinkPrivacyEvent = 'lpev';
// To the application: a site the browser bounced through ("site"), or one the
// user acted on ("interacted"), for bounce tracking.
constexpr uint32 kBounceSeen = 'lpbs';

class LinkPrivacyService {
public:
    static LinkPrivacyService& Shared();
    // Reads the built-in rules and the updated copies kept in directory, and
    // starts the updater (weekly, with the filter lists). Once.
    void Start(const std::filesystem::path& directory, const BMessenger& application);
    void Stop();

    struct Choices {
        bool removeParameters = true, skipRedirects = true, skipAMP = true, bounces = true;
        // Sites whose links keep their parameters (SiteShields::linkTrackingKept).
        std::set<std::string> sitesKept;
    };
    void SetChoices(Choices);
    // The filter for a context's pages; private sessions always remove
    // parameters and skip redirects (a site's choice still applies), and
    // report no bounces (their data goes with the session). A context of a
    // profile (or of one of its containers: container) also applies the
    // containers' website rules (#635, Containers::Rules): a navigation a
    // rule sends to another container is dropped and reopened there
    // (kRouteToContainer to the tab's window).
    std::shared_ptr<BWebKitNavigationFilter> Filter(bool privateSession, uint32 container = 0);
    // Copy Clean Link, Share and Send Link (#324).
    std::string CleanForSharing(const std::string& url) const;
    // What any other command that copies or sends an address gives (#822).
    std::string Copied(const std::string& url, bool removeTrackingParameters, bool privateOrTor) const;
    // How many rules are loaded, and when the lists were last updated (0:
    // the built-in ones), for Preferences.
    struct Status {
        size_t query = 0, clean = 0, debounce = 0;
        int64 updated = 0;
    };
    Status CurrentStatus() const;
    // Updates the lists now (Preferences › Privacy › Update).
    void UpdateNow();

    // The lists in use; null until they are read.
    std::shared_ptr<const linkprivacy::Rules> Rules() const;

private:
    class NavigationFilter;
    void Load();
    void Run();
    bool Update(std::string& error);

    mutable std::mutex fMutex;
    std::shared_ptr<const linkprivacy::Rules> fRules;
    Choices fChoices;
    std::filesystem::path fDirectory;
    BMessenger fApplication;
    int64 fUpdated = 0;
    bool fStarted = false;
    std::atomic<bool> fStopping { false }, fUpdateNow { false };
    std::thread fThread;
    std::mutex fWakeMutex;
    std::condition_variable fWake;
};
}

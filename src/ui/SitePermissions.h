#pragma once
#include <Handler.h>
#include <Messenger.h>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

class BMessageRunner;
class BWebKitContext;

namespace summit {
class FaviconCache;

// What a page asked of one WebKit context (BWebKitContext::SetPermissionListener):
// permission prompts, web notifications shown as Haiku notifications, and
// positions for pages that asked for the location. One per context, run by
// the application looper.
class SitePermissionService final : public BHandler {
public:
    // Saves (or, with nullopt, forgets) a decision: the application stores it
    // in the profile and gives it to every context.
    // until: when it lapses (seconds since 1970), 0 for never (#344).
    using DecisionSaver = std::function<void(const std::string& permission, const std::string& origin, std::optional<bool> allowed,
        int64 until)>;
    // The state the context has for a permission without this service's
    // temporary answers (a saved decision, or -1): given back when one ends.
    using SavedValue = std::function<int32(const std::string& permission, const std::string& origin)>;
    SitePermissionService(std::shared_ptr<BWebKitContext>, bool privateBrowsing, std::filesystem::path favicons, DecisionSaver);
    ~SitePermissionService() override;
    void SetTor(bool tor) { fTor = tor; }
    // The name of the extension with this origin, or nothing.
    void SetExtensionNames(std::function<std::string(const std::string& origin)> names) { fExtensionNames = std::move(names); }
    void SetSavedValue(SavedValue saved) { fSaved = std::move(saved); }
    // Whether requests to send notifications are refused unasked (#730);
    // the engine answers for sites with a saved answer itself.
    void SetBlockNotifications(std::function<bool()> block) { fBlockNotifications = std::move(block); }
    // Ends the temporary answers (#344) that are over: "this visit" ones
    // whose site (CrossSiteCookieSite) no tab of this context shows any
    // more, and timed ones (private and Tor windows keep those here) whose
    // time is up.
    void EndVisits(const std::set<std::string>& openSites, int64 now);
    // When EndVisits() next has one to end (seconds since the epoch, as now),
    // or 0: the forgetting pulse runs then (#621).
    int64 NextVisitEnd(const std::set<std::string>& openSites, int64 now) const;
    // How long an answer lasts, as the prompt offers it.
    enum Duration : int32 { kThisVisit = 0, kDay = 1, kWeek = 2, kAlways = 3 };
    void MessageReceived(BMessage*) override;
    // A click on one of this context's notifications (from ArgvReceived).
    void NotificationClicked(uint64 identifier);
    // Answers the oldest open prompt as its window would, and closes the
    // window (kAnswerPermissionPrompt). False when none is open. shareAudio:
    // a shared screen takes the computer's sound with it when offered.
    // duration: a Duration, -1 for the prompt's default.
    bool AnswerOpenPrompt(int32 which, int32 deviceIndex, bool shareAudio = true, int32 duration = -1);
    bool IsPrivate() const { return fPrivate; }
    // A page that asked is gone (its tab shows another one): "not now" for
    // its requests. Without a page: for those of closed tabs.
    void PageLeft(const BMessenger* page);
    // Its tab is in another window now, where its questions follow it.
    void PageMoved(const BMessenger& from, const BMessenger& to);

private:
    void Ask(const BMessage&);
    std::string Asker(const std::string& origin) const;
    void Answered(const BMessage&);
    void Cancelled(const BMessage&);
    void ShowNotification(const BMessage&);
    void StartLocation(bool highAccuracy);
    void StopLocation();
    void LocationResult(const BMessage&);
    std::weak_ptr<BWebKitContext> fContext;
    const bool fPrivate;
    // A Tor window's questions (#330) warn about what the answer reveals.
    bool fTor = false;
    std::unique_ptr<FaviconCache> fFavicons;
    DecisionSaver fSave;
    SavedValue fSaved;
    std::function<std::string(const std::string&)> fExtensionNames;
    std::function<bool()> fBlockNotifications;
    // Answers given to the context for a while only (#344): "this visit"
    // (until 0) for the site's tabs, and in private and Tor windows timed
    // ones too. given: when, so that a tab that has not reported its site
    // yet (windows report about 2 s after their messages) does not end it at once.
    struct Temporary {
        std::string site;
        int64 until = 0;
        bigtime_t given = 0;
    };
    std::map<std::pair<std::string, std::string>, Temporary> fTemporary;
    // Each screen selection belongs to one request. Other permission prompts
    // can share a decision for the same permission and origin.
    using PromptKey = std::tuple<std::string, std::string, uint64>;
    static PromptKey KeyForPrompt(const std::string& permission, const std::string& origin, uint64 identifier);
    std::map<PromptKey, std::vector<uint64>> fPrompts;
    std::map<uint64, BMessage> fRequests;   // the engine's, by identifier
    // Their windows, and for a screen the devices it offers and whether it
    // offers the computer's sound too.
    struct PromptWindow {
        BMessenger window;
        std::vector<std::string> devices;
        bool audio = false;
    };
    std::map<PromptKey, PromptWindow> fPromptWindows;
    struct Shown {
        BMessenger view;
    };
    std::map<uint64, Shown> fNotifications;
    // Location: pages are watching while fWatching; a lookup is running while
    // fLookingUp; the last answer is reused for a minute.
    bool fWatching = false;
    bool fLookingUp = false;
    std::unique_ptr<BMessageRunner> fRefresh;
    struct Position {
        double latitude = 0, longitude = 0, accuracy = 0, timestamp = 0;
        bigtime_t at = 0;
    };
    std::optional<Position> fLast;
};

// The click argument Summit's notifications carry: the application calls
// NotificationClicked on the service the notification came from.
constexpr const char* kNotificationClickArgument = "--summit-notification-click";
}

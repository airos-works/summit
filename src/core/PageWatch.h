#pragma once
// "Notify me when this page changes…" (#1376, docs/since-last-visit.md): pages
// that Summit loads out of sight and compares as Since Last Visit does. A
// watched page is a tracked one with a small file beside it, in the folder
// "watch" of the tracked pages': whatever stops the tracking (clearing the
// history, forgetting the site, Stop Tracking Changes, also in an older version
// of Summit) ends the watch. Not synced.
//
// How a front end uses it. The dialog: CanWatch() says whether the command is
// there; run WatchScript() in the tab and give its value to Start(). The list
// in Settings: List(), ResultText(), Stop().
//
// The checks, at start and at NextDue() (at most an hour ahead, CleanUpDelay):
//   while (auto watch = watches.Take(now, around)) {
//       load watch->Address() in a hidden view of watch->container: no sound,
//       no questions, no windows, no downloads, with the blocker and the site's
//       settings; when it has settled, run WatchScript(*watch) in the world
//       where Track Changes runs;
//       auto news = watches.Finish(*watch, { loaded, status, answer }, now);
//       if (news) show Notice(profile, *news) as a notification;
//   }
// One page at a time. If Summit quits, the network goes or the system ends the
// job in the middle, call Interrupted(): that is neither a change nor a
// failure. Several starters can do this at once, also in several processes (on
// Android the app and a job): Take() gives a page to one of them. Nothing here
// needs a window or writes the profile. A job without the app gives
// SetOwnConnectionChoices() the profile's choices first.
#include "SinceLastVisit.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::pagewatch {
// Its id in OwnConnections.h.
inline constexpr const char* kConnection = "page-watch";
inline constexpr int kHours[] = { 1, 6, 24, 7 * 24 };
inline constexpr size_t kMaxWatches = 100;
inline constexpr int kFailuresToTell = 6;

enum class Kind { Change, Appears, Disappears, Below };
struct Condition {
    Kind kind = Kind::Change;
    std::string words;  // Appears and Disappears, as typed
    double amount = 0;  // Below
};
// "1.299,95 €", "$1,299.95", "1299": a price as people write it. Nothing for
// what is none.
std::optional<double> ParseAmount(std::string_view text);

struct Watch {
    std::string key;         // sincelastvisit::StoreKey
    uint32_t container = 0;
    std::string space;       // the tab's space when it was chosen
    int hours = 24;
    Condition condition;
    int64_t checked = 0;     // seconds since the epoch: the last check that had a result
    int failures = 0;        // in a row
    std::string result;      // of that check, for ResultText
    std::string Address() const { return std::string(sincelastvisit::KeyPage(key)); }

    // Of the store's.
    int64_t tried = 0, claimed = 0;
    std::string claim;
    bool met = false, password = false;
    std::vector<uint64_t> told;
};

// Only http and https pages of recorded tabs, with Since Last Visit on, and
// nothing in the local network: a name without a dot, .local and the like, a
// private address. Not a page whose address leads to a part of an app ("#/").
bool CanWatch(const SinceLastVisitPreferences&, const std::string& pageURL, bool unrecorded);

// Its value is JSON: fingerprints, and whether the words are there or the
// price. No text but the page's title, which is for the notification.
std::string WatchScript(const Condition&);

enum class Started {
    Yes,
    AlreadySo, // watched, and told when it is so again: the text is there already, or the price is below
    NoPrice,   // not watched: the page shows none
    No,        // not watched: not such a page, too many, or it could not be saved
};

// What is around: Take() gives nothing while one of these says so.
struct Around {
    const SinceLastVisitPreferences& preferences;
    bool metered = false, saving = false;            // the connection; the energy saver
    std::function<bool(uint32_t)> hasContainer = {}; // a deleted one's watches go
};
struct Answer {
    bool loaded = false;
    int status = 0;      // HTTP's, 0 if not known
    std::string value;   // WatchScript's
};
struct News {
    enum class What { Changed, Met, Failing } what = What::Changed;
    Watch watch;
    std::string title; // the page's, kept nowhere
};

class Watches {
public:
    // pages: the profile's, which has to live longer.
    explicit Watches(sincelastvisit::Store& pages);
    Started Start(const SinceLastVisitPreferences&, const std::string& pageURL, uint32_t container, const std::string& space, int hours,
        const Condition&, std::string_view value, int64_t now, bool unrecorded);
    // The page stays tracked.
    bool Stop(const std::string& key);
    std::optional<Watch> Find(const std::string& pageURL, uint32_t container) const;
    std::vector<Watch> List() const;
    // Seconds since the epoch, 0: nothing is watched.
    int64_t NextDue() const;
    std::optional<Watch> Take(int64_t now, const Around&);
    void Interrupted(const Watch&);
    // Nothing when there is nothing to tell, and when the watch was stopped
    // meanwhile.
    std::optional<News> Finish(const Watch&, const Answer&, int64_t now);

private:
    std::filesystem::path File(const std::string& key) const;
    std::vector<Watch> Read() const;
    bool Write(const Watch&) const;
    std::optional<Watch> Current(const Watch&) const;

    sincelastvisit::Store& fPages;
    mutable std::mutex fMutex;
};

// The earliest time of the next check: after the watch's hours, longer after
// failures, and never less than an hour after the last attempt.
int64_t DueAt(const Watch&);

// A watch's row in Settings is there only when this says so (#1377).
bool MayShow(const Profile&, const Watch&);
// "No change", "Changed", "The site asks to sign in"…
std::string ResultText(const Watch&);
// "Every 6 hours".
std::string HoursLabel(int hours);
// "When “in stock” appears".
std::string ConditionLabel(const Condition&);

// What the notification says. Of a page of a locked space neither the page nor
// its address: locked is true then, and a click asks to unlock the space first.
struct NoticeText {
    std::string title, body;
    bool locked = false;
};
NoticeText Notice(const Profile&, const News&);
}

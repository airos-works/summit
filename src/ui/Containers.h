#pragma once
#include <Message.h>
#include <Messenger.h>
#include <SupportDefs.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/ContainerRules.h"

class BWebKitContext;

namespace summit {
// Firefox's containers (contextualIdentities): tabs whose cookies and site
// storage are their own, apart from the profile's and each other's. The
// engine keeps the list (BWebKitContext::GetContainers; extensions such as
// Multi-Account Containers change it); this keeps an engine context for each
// container, which only the application thread can make, so that windows can
// open tabs in one from their own threads.
struct ContainerInfo {
    uint32 id = 0;
    std::string name, color, icon;
    uint32 rgb = 0;
    // A temporary container (#634): removed with its data once no tab and
    // no closed tab holds it.
    bool temporary = false;
};
// The container of that name, or that had it (0: none), and the other way; any thread. Not a
// temporary one: its name is given again later to another.
uint32 ContainerNumberOf(const std::string& name);
std::string ContainerNameOf(uint32 id);
class Containers {
public:
    static Containers& Shared();
    // Application thread: the profile's list again, with a context for each
    // container (made once); nullptr forgets them all (quitting).
    void Sync(const std::shared_ptr<BWebKitContext>& profile);
    // Names they had before (Profile::earlierContainerNames): given before
    // the first Sync, which keeps them up to date. Any thread.
    void SetEarlierNames(std::map<std::string, uint32_t> names);
    std::map<std::string, uint32_t> EarlierNames() const;
    // Called for each container context Sync makes, before a tab can use it
    // (the session's network settings and navigation filter, #329).
    void SetConfigure(std::function<void(BWebKitContext&, uint32 container)> configure) { fConfigure = std::move(configure); }
    // Any thread.
    std::shared_ptr<BWebKitContext> Context(uint32 id) const;
    std::vector<ContainerInfo> List() const;
    std::optional<ContainerInfo> Find(uint32 id) const;
    // The contexts of the containers made so far.
    std::vector<std::shared_ptr<BWebKitContext>> Contexts() const;

    // Temporary containers (#634). The application names them (from the
    // profile) and is told (kTemporaryContainersCheck) when one may have
    // lost its last holder; each window says which it holds (its tabs and
    // its Reopen Closed Tab list), by a key of its own, an empty set when it
    // closes. Any thread.
    void SetTemporary(const std::set<uint32>& temporary, const BMessenger& application);
    bool IsTemporary(uint32 id) const;
    void SetHeld(uint64 holder, std::set<uint32> held);
    std::vector<std::set<uint32>> Held() const;

    // Website rules (#635) for the navigation filter, which runs on the
    // application thread: the profile's rules, and the tabs (their views)
    // a rule opened, which keep their loads until the user navigates in
    // them. Any thread.
    void SetRules(std::vector<ContainerRule> rules);
    std::vector<ContainerRule> Rules() const;
    // A tab a rule opened (its view): its first navigation, that
    // navigation's redirects and what the page does by itself stay in it,
    // until the user starts a navigation in it. RoutedNavigation tells the
    // filter whether a navigation is one of those (and ends it at the
    // user's); ForgetRouted when the tab closes.
    void MarkRouted(const BMessenger& view);
    bool RoutedNavigation(const BMessenger& view, bool userStarted, bool redirect);
    void ForgetRouted(const BMessenger& view);
    // The container each tab's view was made in, kept after the tab closed:
    // a link's new tab may be gone before its download is reported.
    void NoteView(const BMessenger& view, uint32 container);
    uint32 ContainerOf(const BMessenger& view) const;
    // A page that keeps trying to go to a site a rule sends elsewhere opens
    // one tab for it, not one per try: false within a few seconds of the
    // last move from the same view, unless the user started this one.
    bool AllowRoute(const BMessenger& view, bool userStarted);
private:
    mutable std::mutex fLock;
    std::vector<ContainerInfo> fList;
    // Kept when they are all forgotten (quitting): the last save needs them.
    std::map<uint32, std::string> fNames;
    std::map<std::string, uint32_t> fEarlierNames;
    std::map<uint32_t, std::string> LastingNames() const; // with fLock held
    friend uint32 ContainerNumberOf(const std::string&);
    friend std::string ContainerNameOf(uint32);
    std::map<uint32, std::shared_ptr<BWebKitContext>> fContexts;
    std::function<void(BWebKitContext&, uint32)> fConfigure;
    std::set<uint32> fTemporary;
    BMessenger fApplication;
    std::map<uint64, std::set<uint32>> fHeld;
    std::vector<ContainerRule> fRules;
    // Routed views, and whether their first navigation was seen.
    std::map<BMessenger, bool> fRouted;
    std::map<BMessenger, uint32> fViews;
    // When a view's navigation last moved to another container.
    std::map<BMessenger, bigtime_t> fLastRoute;
};
// Website data requests of a profile that go to its own store and to every
// container's, as Firefox clears and lists them (Preferences › Privacy,
// browsingData without a cookieStoreId). Each store answers its own
// identifier (B_WEBKIT_WEBSITE_DATA_REMOVED or _SIZES); Reply() returns the
// request once the last store has, with the first error and the sizes of
// each site added up. Used on one looper.
class StoreRequests {
public:
    struct Request {
        uint64 key = 0;
        int remaining = 0;
        std::string error;
        std::map<std::string, uint64> sizes;
        // FetchWebsiteDataUses: a cookie's domain and when it was set, in
        // seconds since the epoch (0: not known).
        std::vector<std::pair<std::string, int64>> cookies;
    };
    // Calls issue for the profile's context and each container's, each with
    // an identifier of its own; key names the request to the caller.
    void Issue(uint64 key, const std::shared_ptr<BWebKitContext>& profile,
        const std::function<void(BWebKitContext&, uint64 identifier)>& issue);
    // A store's answer: the whole request when it was the last, else none
    // (also for identifiers of other requests).
    std::optional<Request> Reply(const BMessage&);
    bool Knows(const BMessage& message) const { return fPending.count(message.GetUInt64("identifier", 0)) > 0; }
private:
    std::map<uint64, std::shared_ptr<Request>> fPending;
    uint64 fNext = 0;
};
} // namespace summit

#pragma once
// Looks at the pages somebody wants to hear about when they change (#1376,
// core/PageWatch.h), one at a time in a view that is never shown, and tells of
// changes with a notification. Lives on the application's looper.
#if SUMMIT_MODERN_WEBKIT
#include "core/PageWatch.h"
#include <Handler.h>
#include <MessageRunner.h>
#include <Messenger.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class BWebKitContext;
class BWebKitView;
class BWindow;

namespace summit {
class SharedProfile;

class PageWatcher final : public BHandler {
public:
    // A notification's click starts Summit with this, a watch's Name() and
    // the profile.
    static constexpr const char* kClickArgument = "--watched-page";
    // context: a container's, or null. mayLoad: whether anything but a Tor
    // window is open.
    PageWatcher(std::shared_ptr<SharedProfile> profile, std::function<std::shared_ptr<BWebKitContext>(uint32 container)> context,
        std::function<bool()> mayLoad, std::function<void()> siteChanged);
    ~PageWatcher() override;
    // After a page was added or the clock went on. Without a watched page it
    // does nothing until it is called again.
    void Schedule();
    void MessageReceived(BMessage*) override;
    // The site being looked at, for what goes when a site's last tab closes.
    std::string Site() const;
    // Whether the view is a hidden one: it asks nothing and downloads nothing.
    // Any thread.
    static bool Owns(const BMessenger& view);
    // Names a watch without saying its address.
    static std::string Name(const pagewatch::Watch&);

private:
    void Look();
    void State(const BMessage&);
    void Done(const pagewatch::Answer&);
    void Broken();
    void Close();
    void Wake(uint32 what, bigtime_t delay);
    void Tell(const pagewatch::News&);

    std::shared_ptr<SharedProfile> fProfile;
    std::function<std::shared_ptr<BWebKitContext>(uint32)> fContext;
    std::function<bool()> fMayLoad;
    std::function<void()> fSiteChanged; // after Site() changed
    pagewatch::Watches fWatches;
    std::optional<pagewatch::Watch> fWatch;
    BWindow* fWindow = nullptr;
    BWebKitView* fView = nullptr;
    BMessenger fViewMessenger;
    uint64 fGeneration = 0;
    bool fLoading = false, fSettling = false;
    int32 fStatus = 0, fTurn = 0;
    std::unique_ptr<BMessageRunner> fDue, fTimer, fDeadline;
};
}
#endif

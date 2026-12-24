#pragma once
// Fetching feeds (#335): the followed ones in the background while Summit
// runs, and any feed once for a preview. Feeds/ beside the profile holds them
// (core/Feeds.h).
#if SUMMIT_MODERN_WEBKIT
#include "core/Feeds.h"
#include <Looper.h>
#include <Messenger.h>
#include <filesystem>
#include <memory>
#include <set>
#include <string>

class BMessageRunner;

namespace summit {
// The window's messages: the address field's feed button, one of its menu's
// feeds ("url"), Bookmarks › Show Feeds and the OPML file panels.
constexpr uint32 kFeedButton = 'fdbt', kFeedMenuCommand = 'fdmc', kShowFeeds = 'fdsh', kFeedsImportChosen = 'fdim',
    kFeedsExportChosen = 'fdex',
    kFeedsFileRead = 'fdfr'; // the picked file's "text", or "error"
class FeedService final : public BLooper {
public:
    // Sent to listeners when feeds or posts changed ("posts": new posts came,
    // "feeds": the list or a feed's settings changed).
    static constexpr uint32 kFeedsChanged = 'fdch';
    // Sent to a preview's requester: "url", "status" (HTTP, or 0), "error",
    // "body" (the feed), "final_url".
    static constexpr uint32 kPreviewFetched = 'fdpv';
    // The service of the profile in directory (created and run the first
    // time); it ends with the application.
    static FeedService& For(const std::filesystem::path& profileDirectory);
    FeedService(const FeedService&) = delete;
    FeedService& operator=(const FeedService&) = delete;
    std::shared_ptr<FeedStore> Store() const { return fStore; }
    void AddListener(const BMessenger&);
    void RemoveListener(const BMessenger&);
    // Fetches the feed now (every feed when id is empty).
    void Refresh(const std::string& id = {});
    void Preview(const std::string& url, const BMessenger& requester);
    // Listeners hear of a change made by a window.
    void Changed(bool posts);
    void MessageReceived(BMessage*) override;

private:
    explicit FeedService(const std::filesystem::path& profileDirectory);
    void Tick();
    void Fetch(const FeedSubscription&);
    void Fetched(BMessage*);
    void Notify(const FeedSubscription&, const std::vector<FeedPost>& added);
    const std::filesystem::path fProfile; // its folder
    std::shared_ptr<FeedStore> fStore;
    std::set<BMessenger> fListeners;
    std::set<std::string> fFetching;
    std::unique_ptr<BMessageRunner> fTimer;
};
}
#endif

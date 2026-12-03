#pragma once
// The feed reader's pages (#335): summit:feeds, with the followed feeds and
// their posts, and the preview of a feed before it is followed. Their actions
// are summit-feeds: links (and forms) carrying the run's token, which the
// window carries out (BrowserWindowFeeds.cpp).
#include "Feeds.h"
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace summit {
constexpr const char* kFeedsPage = "summit:feeds";
constexpr const char* kFeedsPageScheme = "summit-feeds";
// A preview: kFeedPreviewPrefix + the feed's address, percent-encoded.
constexpr const char* kFeedPreviewPrefix = "summit:feed?url=";
std::string FeedPreviewAddress(const std::string& feedURL);
// The feed's address of a preview address; empty when it is none.
std::string FeedPreviewTarget(std::string_view address);

// What the Feeds page shows: all, unread, starred, feed:ID, folder:NAME or
// search (query).
struct FeedsPageView {
    std::string view = "unread";
    std::string query;
    bool operator==(const FeedsPageView&) const = default;
};
// The posts of view, newest first, with their feed's identifier; at most
// limit.
std::vector<std::pair<std::string, FeedPost>> FeedsViewPosts(const FeedStore&, const FeedsPageView&, size_t limit = 300);
using FeedIconSource = std::function<std::string(const std::string& siteURL)>;
std::string RenderFeedsPage(const FeedStore&, const FeedsPageView&, const std::string& token, const FeedIconSource& icons = {});

// A feed before it is followed; error when it could not be fetched or read.
struct FeedPreview {
    std::string url;
    std::optional<ParsedFeed> feed;
    std::string error;
    // Its identifier when it is followed already.
    std::string followed;
    bool loading = false;
};
std::string RenderFeedPreview(const FeedPreview&, const std::vector<std::string>& folders, const std::string& token);

struct FeedsPageLink {
    // view, read, unread, star, unstar, read-all, refresh, follow, unfollow,
    // settings, save, import, export or raw
    std::string action;
    std::string token;
    std::map<std::string, std::string> fields;
    std::string Field(const std::string& name) const;
};
std::optional<FeedsPageLink> ParseFeedsPageLink(std::string_view url);
}

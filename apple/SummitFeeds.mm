#import "SummitFeeds.h"
#import "SummitFetch.h"
#include "core/FeedPages.h"
#include "core/Profile.h"
#include "../src/ui/FeedProbe.h"
#include <ctime>
#include <set>

using namespace summit;
namespace {
std::string Native(NSString *value) { return value.UTF8String ?: ""; }
NSString *String(const std::string& value) { return @(value.c_str()) ?: @""; }
bool Allowed(NSString *address)
{
    auto url = [NSURL URLWithString:address];
    return address.length <= 2048 && url.host.length && !url.user && !url.password
        && ([url.scheme.lowercaseString isEqual:@"https"] || [url.scheme.lowercaseString isEqual:@"http"])
        && !SyncAuthorizationURL(Native(address));
}
int MaxAge(NSString *header)
{
    for (NSString *field in [header.lowercaseString componentsSeparatedByString:@","]) {
        auto part = [field stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if ([part hasPrefix:@"max-age="]) return (int)std::clamp<NSInteger>([part substringFromIndex:8].integerValue, 0, 86400);
    }
    return 0;
}
}

@implementation SummitFeedRequest {
    @public
    FeedSubscription _source;
    FeedPreview _preview;
    bool _unchanged;
    std::string _etag, _modified;
    int _maxAge;
}
+ (instancetype)preview:(NSString *)address
{
    if (!Allowed(address)) return nil;
    auto result = [SummitFeedRequest new];
    result->_preview.url = Native(address);
    return result;
}
- (NSString *)identifier { return String(_source.id); }
- (NSString *)address { return String(_preview.url); }
- (BOOL)parsed { return _preview.feed.has_value(); }
- (void)fetch
{
    auto request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:self.address]];
    [request setValue:@"Summit Feed Reader" forHTTPHeaderField:@"User-Agent"];
    [request setValue:@"application/atom+xml, application/rss+xml, application/feed+json, application/rdf+xml, */*;q=0.1"
        forHTTPHeaderField:@"Accept"];
    if (!_source.etag.empty()) [request setValue:String(_source.etag) forHTTPHeaderField:@"If-None-Match"];
    if (!_source.lastModified.empty()) [request setValue:String(_source.lastModified) forHTTPHeaderField:@"If-Modified-Since"];
    auto result = [SummitFetch feed:request];
    auto response = result.response;
    auto status = response.statusCode;
    _maxAge = MaxAge([response valueForHTTPHeaderField:@"Cache-Control"]);
    if (result.failure) _preview.error = Native(result.failure);
    else if (status == 304 && (!_source.etag.empty() || !_source.lastModified.empty())) _unchanged = true;
    else if (status < 200 || status >= 300) _preview.error = "HTTP " + std::to_string(status);
    else {
        _etag = Native([response valueForHTTPHeaderField:@"ETag"]).substr(0, 500);
        _modified = Native([response valueForHTTPHeaderField:@"Last-Modified"]).substr(0, 100);
        _preview.feed = ParseFeed({(const char *)result.bytes.bytes, result.bytes.length}, Native(response.URL.absoluteString));
        if (!_preview.feed) _preview.error = "The address did not return an RSS, Atom or JSON feed.";
    }
}
@end

@implementation SummitFeeds {
    @public
    std::shared_ptr<FeedStore> _store;
    // Removing and following the same URL reuses its ID. Discard any
    // outstanding request for the old subscription, even in that case.
    NSMapTable<NSString *, SummitFeedRequest *> *_pending;
}
- (instancetype)initWithFolder:(NSURL *)folder
{
    if ((self = [super init])) {
        _store = FeedStore::Open(folder.fileSystemRepresentation);
        _pending = [NSMapTable strongToWeakObjectsMapTable];
    }
    return self;
}
+ (NSString *)probe { return @(kFeedProbeScript); }
+ (NSString *)previewTarget:(NSString *)address { return String(FeedPreviewTarget(Native(address))); }
- (BOOL)follows:(NSString *)address { return _store->FindURL(Native(address)).has_value(); }
- (NSArray<SummitFeedRequest *> *)requests:(NSString *)identifier dueOnly:(BOOL)due
{
    auto requests = [NSMutableArray array];
    for (auto& feed : due ? _store->Due(std::time(nullptr)) : _store->Feeds()) {
        if (identifier.length && feed.id != Native(identifier)) continue;
        if ([_pending objectForKey:String(feed.id)]) continue;
        auto request = [SummitFeedRequest preview:String(feed.url)];
        if (!request) continue;
        request->_source = std::move(feed);
        [_pending setObject:request forKey:request.identifier];
        [requests addObject:request];
    }
    return requests;
}
- (NSDictionary *)finish:(SummitFeedRequest *)request
{
    auto key = request.identifier;
    if ([_pending objectForKey:key] != request) return nil;
    [_pending removeObjectForKey:key];
    const auto& keyID = request->_source.id;
    auto existing = _store->Find(keyID);
    if (!existing) return nil;
    auto now = std::time(nullptr);
    bool success = request.parsed || request->_unchanged;
    std::vector<FeedPost> added;
    if (request.parsed) added = _store->Merge(keyID, std::move(*request->_preview.feed), now);
    _store->Update(keyID, [&](FeedSubscription& feed) {
        feed.lastChecked = now;
        feed.error = request->_preview.error;
        if (success) {
            feed.lastSuccess = now;
            feed.failures = 0;
            if (!request->_unchanged) {
                feed.etag = request->_etag;
                feed.lastModified = request->_modified;
            }
            feed.maxAge = request->_maxAge;
        } else ++feed.failures;
        feed.nextCheck = NextFeedCheck(feed, success, now);
    });
    return @{@"unchanged": request->_unchanged ? @"1" : @"0", @"id": key, @"title": String(existing->title), @"count": @(added.size()).stringValue,
        @"notify": existing->notify && existing->lastSuccess && !added.empty() ? @"1" : @"0",
        @"latest": added.empty() ? @"" : String(added.front().title), @"error": String(request->_preview.error)};
}
- (NSInteger)importList:(NSData *)data
{
    if (!data.length || data.length > 8 * 1024 * 1024) return -1;
    auto feeds = ParseOPML({(const char *)data.bytes, data.length});
    NSInteger added = 0;
    bool valid = false;
    for (const auto& feed : feeds) {
        if (!Allowed(String(feed.url))) continue;
        valid = true;
        if (!_store->FindURL(feed.url) && !_store->Follow(feed.url, feed.title, feed.siteURL, feed.folder, 60).empty()) ++added;
    }
    return valid ? added : -1;
}
- (NSData *)exportList
{
    auto xml = ExportOPML(_store->Feeds());
    return [NSData dataWithBytes:xml.data() length:xml.size()];
}
@end

@implementation SummitFeedPage {
    SummitFeeds *_feeds;
    SummitFeedRequest *_preview;
    FeedsPageView _view;
    std::string _token, _confirm;
}
- (instancetype)initWithFeeds:(SummitFeeds *)feeds preview:(SummitFeedRequest *)preview
{
    if ((self = [super init])) {
        _feeds = feeds;
        _preview = preview;
    }
    return self;
}
- (NSString *)render
{
    _token = Native([NSUUID.UUID.UUIDString stringByReplacingOccurrencesOfString:@"-" withString:@""]);
    auto& store = *_feeds->_store;
    if (!_preview) return String(RenderFeedsPage(store, _view, _token));
    auto& preview = _preview->_preview;
    auto followed = store.FindURL(preview.url);
    preview.followed = followed ? followed->id : "";
    std::set<std::string> folders;
    for (const auto& feed : store.Feeds()) if (!feed.folder.empty()) folders.insert(feed.folder);
    return String(RenderFeedPreview(preview, {folders.begin(), folders.end()}, _token));
}
- (NSDictionary *)performLink:(NSString *)address
{
    auto link = ParseFeedsPageLink(Native(address));
    if (!link || link->token != _token) return nil;
    auto& store = *_feeds->_store;
    const auto& action = link->action;
    auto keyID = link->Field("id");
    auto feed = link->Field("feed"), post = link->Field("post");
    if (_preview) {
        const auto& preview = _preview->_preview;
        if (action == "raw" && link->Field("url") == preview.url)
            return @{@"action": @"raw", @"url": _preview.address};
        if (action == "follow") {
            if (!preview.feed || preview.url != link->Field("url") || store.FindURL(preview.url)) return nil;
        } else if (preview.followed.empty() || !((action == "unfollow" && keyID == preview.followed)
            || (action == "view" && link->Field("view") == "feed:" + preview.followed))) return nil;
    } else if (action == "follow" || action == "raw") return nil;

    if (action == "view") {
        _view = {link->Field("view"), link->Field("q")};
        if (_view.view != "search") _view.query.clear();
        else if (_view.query.empty()) _view.view = "unread";
        _preview = nil;
    } else if (action == "read" || action == "unread") {
        store.SetRead(feed, post, action == "read");
    } else if (action == "star" || action == "unstar") {
        store.SetStarred(feed, post, action == "star");
    } else if (action == "read-all") {
        if (_view.view.starts_with("feed:")) store.MarkAllRead(_view.view.substr(5));
        else if (_view.view == "all" || _view.view == "unread") store.MarkAllRead("");
        else for (const auto& [key, item] : FeedsViewPosts(store, _view, SIZE_MAX))
            if (!item.read) store.SetRead(key, item.id, true);
    } else if (action == "follow" || action == "settings") {
        auto title = link->Field("title"), folder = link->Field("folder");
        bool notify = link->Field("notify") == "1";
        int interval = 60;
        try { interval = std::clamp(std::stoi(link->Field("interval")), 0, 7 * 24 * 60); } catch (...) {}
        if (action == "follow") {
            auto& preview = _preview->_preview;
            keyID = store.Follow(preview.url, title, preview.feed->link, folder, interval);
            if (keyID.empty()) return @{@"action": @"error", @"message": @"Could not follow this feed."};
            _preview->_source.id = keyID;
            [_feeds->_pending setObject:_preview forKey:String(keyID)];
            [_feeds finish:_preview];
            _preview = nil;
            _view = {"feed:" + keyID, ""};
        }
        store.Update(keyID, [&](FeedSubscription& item) {
            if (action == "settings") {
                if (!title.empty() && title.size() <= 300) item.title = title;
                if (folder.size() <= 200) item.folder = folder;
                if (interval != item.interval) {
                    item.interval = interval;
                    item.nextCheck = NextFeedCheck(item, item.failures == 0, item.lastChecked);
                }
            }
            item.notify = notify;
        });
        return @{@"action": String(action), @"notify": notify ? @"1" : @"0"};
    } else if (action == "unfollow") {
        auto item = store.Find(keyID);
        if (!item) return nil;
        _confirm = keyID;
        return @{@"action": @"unfollow", @"id": String(keyID), @"title": String(item->title),
            @"count": @(store.Posts(keyID).size()).stringValue};
    } else if (action == "save") {
        for (const auto& item : store.Posts(feed))
            if (item.id == post && Allowed(String(item.link)))
                return @{@"action": @"save", @"url": String(item.link), @"title": String(item.title)};
        return nil;
    }
    return @{@"action": String(action), @"id": String(keyID)};
}
- (BOOL)unfollow:(NSString *)identifier
{
    if (_confirm.empty() || _confirm != Native(identifier)) return NO;
    _confirm.clear();
    if (!_feeds->_store->Unfollow(Native(identifier))) return NO;
    [_feeds->_pending removeObjectForKey:identifier];
    _preview = nil;
    _view = {};
    return YES;
}
@end

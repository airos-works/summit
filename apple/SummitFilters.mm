#import "SummitBridge.h"
#include "core/FilterListText.h"

using namespace summit;

namespace {
std::atomic<bool> online { false };
constexpr NSUInteger limit = 32 * 1024 * 1024;
NSString *String(const std::string& value)
{
    return [NSString stringWithUTF8String:value.c_str()] ?: @"";
}
}

// A separate session per fetch. Do not share any cookies, credentials or cache
// with a tab, even for redirects. Enforce the size limit on decoded data.
@interface SummitListRequest : NSObject <NSURLSessionDataDelegate>
@property(nonatomic) NSMutableData *bytes;
@property(nonatomic) NSHTTPURLResponse *response;
@property(nonatomic) NSString *failure;
@property(nonatomic) dispatch_semaphore_t finished;
@end

@implementation SummitListRequest
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))completion
{
    completion([request.URL.scheme.lowercaseString isEqual:@"https"] && !request.URL.user
        && !request.URL.password ? request : nil);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task
    didReceiveResponse:(NSURLResponse *)response completionHandler:(void (^)(NSURLSessionResponseDisposition))completion
{
    if (![response isKindOfClass:NSHTTPURLResponse.class] || response.expectedContentLength > (int64_t)limit) {
        self.failure = @"Invalid or oversized list";
        completion(NSURLSessionResponseCancel);
        return;
    }
    self.response = (NSHTTPURLResponse *)response;
    completion(NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data
{
    if (data.length > limit - self.bytes.length) {
        self.failure = @"List exceeds 32 MiB";
        [task cancel];
        return;
    }
    [self.bytes appendData:data];
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error
{
    if (error && !self.failure) self.failure = error.localizedDescription;
    dispatch_semaphore_signal(self.finished);
}
@end

namespace {
class FilterPlatform final : public ContentBlockerPlatform {
    // Only used on the main queue. The service retains the platform for the
    // lifetime of the process. WebKit callbacks never wait for the worker.
    WKContentRuleListStore *store;
    NSMutableDictionary<NSString *, WKContentRuleList *> *compiled;
    void (^apply)(NSArray<WKContentRuleList *> *);
public:
    FilterPlatform(NSURL *directory, void (^handler)(NSArray<WKContentRuleList *> *))
        : store([WKContentRuleListStore storeWithURL:[directory URLByAppendingPathComponent:@"Store" isDirectory:YES]])
        , compiled([NSMutableDictionary dictionary])
        , apply([handler copy]) { }
#if TARGET_OS_IOS
    uint64_t LargestListText() const override { return 24 * 1024 * 1024; }
#endif
    bool UsesSystemWebKit() const override { return TARGET_OS_IOS; }
    bool Supported() const override { return store != nil; }

    void Request(const std::string& identifier, uint64_t request, NSString *json)
    {
        auto key = String(identifier);
        dispatch_async(dispatch_get_main_queue(), ^{
            auto start = std::chrono::steady_clock::now();
            auto reply = ^(WKContentRuleList *list, NSError *error) {
                if (list) compiled[key] = list;
                auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                ContentBlockerService::Shared().EngineAnswered(request, list ? "" :
                    (error.localizedDescription.UTF8String ?: "No list returned"), 0, seconds);
            };
            if (json)
                [store compileContentRuleListForIdentifier:key encodedContentRuleList:json completionHandler:reply];
            else
                [store lookUpContentRuleListForIdentifier:key completionHandler:reply];
        });
    }
    void Compile(const std::string&, const std::string& identifier, const std::string& path, uint64_t request) override
    {
        @autoreleasepool {
            auto json = [NSString stringWithContentsOfFile:String(path) encoding:NSUTF8StringEncoding error:nil];
            if (json) Request(identifier, request, json);
            else ContentBlockerService::Shared().EngineAnswered(request, "Unable to read list", 0, 0);
        }
    }
    void LookUp(const std::string&, const std::string& identifier, uint64_t request) override
    {
        @autoreleasepool { Request(identifier, request, nil); }
    }
    void Remove(const std::string&, const std::string& identifier) override
    {
        @autoreleasepool {
            auto key = String(identifier);
            dispatch_async(dispatch_get_main_queue(), ^{
                [compiled removeObjectForKey:key];
                [store removeContentRuleListForIdentifier:key completionHandler:^(NSError *) {}];
            });
        }
    }
    void SetActive(const std::vector<std::string>& identifiers) override
    {
        auto names = identifiers;
        dispatch_async(dispatch_get_main_queue(), ^{
            auto lists = [NSMutableArray array];
            for (const auto& name : names) {
                auto list = compiled[String(name)];
                if (!list) return;
                [lists addObject:list];
            }
            apply(lists);
        });
    }
    std::string BuiltInText(const std::string& name) override
    {
        @autoreleasepool {
            auto ext = name == "scriptlets" || name == "redirects" ? @"json"
                : name == "procedural" || name == "generic" || name == "picker" ? @"js" : @"txt";
            auto path = [NSBundle.mainBundle pathForResource:String(name) ofType:ext];
            NSData *data = path ? [NSData dataWithContentsOfFile:path] : nil;
            return data.length ? std::string((const char *)data.bytes, data.length) : std::string();
        }
    }
    std::vector<std::string> Languages() override
    {
        @autoreleasepool {
            std::vector<std::string> result;
            for (NSString *language in NSLocale.preferredLanguages) result.emplace_back(language.UTF8String);
            return result;
        }
    }
    Download Fetch(const std::string& url, const std::string& etag, const std::string& modified,
        bool, const std::atomic<bool>& stopping, std::string& error) override
    {
        @autoreleasepool {
            error.clear();
            auto address = [NSURL URLWithString:String(url)];
            if (!online || stopping || ![address.scheme.lowercaseString isEqual:@"https"]
                || !address.host.length || address.user || address.password) {
                error = "Filter list updates need an enabled HTTPS connection";
                return {};
            }
            auto config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
            config.HTTPCookieStorage = nil;
            config.URLCredentialStorage = nil;
            config.URLCache = nil;
            config.timeoutIntervalForResource = 60;
            auto delegate = [SummitListRequest new];
            delegate.bytes = [NSMutableData data];
            delegate.finished = dispatch_semaphore_create(0);
            auto session = [NSURLSession sessionWithConfiguration:config delegate:delegate delegateQueue:nil];
            auto request = [NSMutableURLRequest requestWithURL:address];
            if (!etag.empty()) [request setValue:String(etag) forHTTPHeaderField:@"If-None-Match"];
            if (!modified.empty()) [request setValue:String(modified) forHTTPHeaderField:@"If-Modified-Since"];
            [[session dataTaskWithRequest:request] resume];
            // This is the service's worker, never the UI thread.
            while (dispatch_semaphore_wait(delegate.finished, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 4))) {
                if (stopping || !online) {
                    [session invalidateAndCancel];
                    error = "Updates stopped";
                    return {};
                }
            }
            [session finishTasksAndInvalidate];
            if (delegate.failure) { error = delegate.failure.UTF8String; return {}; }
            Download result;
            result.status = delegate.response.statusCode;
            result.etag = [delegate.response valueForHTTPHeaderField:@"ETag"].UTF8String ?: "";
            result.lastModified = [delegate.response valueForHTTPHeaderField:@"Last-Modified"].UTF8String ?: "";
            if (delegate.bytes.length) result.body.assign((const char *)delegate.bytes.bytes, delegate.bytes.length);
            return result;
        }
    }
};
}

@implementation SummitSubscription
- (instancetype)initWithState:(const ContentBlockerService::ListState&)state
{
    if (!(self = [super init])) return nil;
    _identifier = String(state.list.name);
    _title = String(filterlists::Title(state));
    _group = String(filterlists::GroupTitle(state.list.category));
    _enabled = state.enabled;
    _custom = filterlists::CanRemove(state);
    _detail = String(filterlists::Origin(state));
    if (state.enabled && state.rules)
        _detail = [NSString stringWithFormat:@"%@ rules · %@", String(filterlists::Count(state.rules)), _detail];
    return self;
}
@end

@implementation SummitFilters
+ (NSArray<SummitSubscription *> *)subscriptions
{
    auto result = [NSMutableArray array];
    for (const auto& state : filterlists::ByGroup(ContentBlockerService::Shared().Lists())) {
        // The bundled baseline stays enabled until every replacement
        // group is available. Only optional lists appear in this editor.
        if (!state.list.defaultOn && !state.list.generated)
            [result addObject:[[SummitSubscription alloc] initWithState:state]];
    }
    return result;
}
+ (NSString *)subscribe:(NSString *)address
{
    address = [address stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    auto url = [NSURL URLWithString:address];
    if (![url.scheme.lowercaseString isEqual:@"https"] || !url.host.length || url.user || url.password || url.fragment)
        return @"Use an HTTPS list address without credentials or a fragment.";
    std::string error;
    ContentBlockerService::Shared().AddList(url.absoluteString.UTF8String, error);
    return String(error);
}
+ (void)enable:(SummitSubscription *)entry active:(BOOL)enabled
{
    ContentBlockerService::Shared().SetListEnabled(entry.identifier.UTF8String, enabled);
}
+ (void)unsubscribe:(SummitSubscription *)entry
{
    if (entry.custom) ContentBlockerService::Shared().RemoveList(entry.identifier.UTF8String);
}
+ (NSString *)personalRules { return String(ContentBlockerService::Shared().MyFilters()); }
+ (NSString *)saveRules:(NSString *)text
{
    if ([text lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > 1024 * 1024)
        return @"Personal rules must fit in 1 MiB.";
    std::string rules(text.UTF8String);
    if (rules.size() != [text lengthOfBytesUsingEncoding:NSUTF8StringEncoding]) return @"Invalid rule text.";
    auto& service = ContentBlockerService::Shared();
    service.SetMyFilters(rules);
    if (service.MyFilters() != rules) return @"Summit could not save these rules.";
    const auto problems = ContentBlockerService::Problems(rules);
    if (problems.empty()) return @"";
    auto message = filterlists::ProblemsTitle(rules, problems.size());
    for (size_t i = 0; i < problems.size() && i < 5; ++i)
        message += "\n" + filterlists::ProblemText(problems[i].first, problems[i].second);
    return String(message);
}

+ (void)start:(NSURL *)directory online:(BOOL)enabled apply:(void (^)(NSArray<WKContentRuleList *> *))apply
{
    online = enabled;
    auto& service = ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<FilterPlatform>(directory, apply));
    service.Start(directory.fileSystemRepresentation, contentblocker::Level::Standard);
}
+ (void)setOnline:(BOOL)enabled { online = enabled; }
+ (void)update { if (online) ContentBlockerService::Shared().UpdateNow(); }
+ (NSString *)status
{
    auto& service = ContentBlockerService::Shared();
    auto status = service.CurrentStatus();
    return String(filterlists::StatusText(status) + "\n" + filterlists::Summary(service.Lists()));
}
+ (void)stop { ContentBlockerService::Shared().Stop(); }
@end

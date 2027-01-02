#import "SummitFetch.h"

@interface SummitFetch ()
@property(nonatomic) NSMutableData *bytes;
@property(nonatomic) NSHTTPURLResponse *response;
@property(nonatomic) NSString *failure;
@property(nonatomic) dispatch_semaphore_t finished;
@end

@implementation SummitFetch {
    NSUInteger _limit, _count, _redirects;
    NSFileHandle *_file;
    BOOL _feed;
}
+ (instancetype)fetch:(NSURLRequest *)request limit:(NSUInteger)limit
    file:(NSFileHandle *)file stopping:(BOOL (^)(void))stopping
{
    return [self fetch:request limit:limit file:file stopping:stopping feed:NO];
}
+ (instancetype)feed:(NSURLRequest *)request
{
    return [self fetch:request limit:8 * 1024 * 1024 file:nil stopping:nil feed:YES];
}
+ (instancetype)fetch:(NSURLRequest *)request limit:(NSUInteger)limit file:(NSFileHandle *)file
    stopping:(BOOL (^)(void))stopping feed:(BOOL)feed
{
    auto result = [SummitFetch new];
    result->_feed = feed;
    BOOL allowed = [request.URL.scheme.lowercaseString isEqual:@"https"]
        || (feed && [request.URL.scheme.lowercaseString isEqual:@"http"]);
    if (!allowed || !request.URL.host.length
        || request.URL.user || request.URL.password || NSThread.isMainThread) {
        result.failure = @"Invalid download request";
        return result;
    }
    result->_limit = limit;
    result->_file = file;
    if (!file) result.bytes = [NSMutableData data];
    result.finished = dispatch_semaphore_create(0);
    auto config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    config.HTTPCookieStorage = nil;
    config.URLCredentialStorage = nil;
    config.URLCache = nil;
    config.timeoutIntervalForResource = feed ? 45 : file ? 180 : 60;
    auto session = [NSURLSession sessionWithConfiguration:config delegate:result delegateQueue:nil];
    [[session dataTaskWithRequest:request] resume];
    BOOL cancelled = NO;
    while (dispatch_semaphore_wait(result.finished, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 4))) {
        if (!cancelled && stopping && stopping()) {
            cancelled = YES;
            [session invalidateAndCancel];
        }
    }
    if (cancelled) result.failure = @"Updates stopped";
    else [session finishTasksAndInvalidate];
    return result;
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))completion
{
    BOOL allowed = [request.URL.scheme.lowercaseString isEqual:@"https"]
        || (_feed && [response.URL.scheme.lowercaseString isEqual:@"http"] && [request.URL.scheme.lowercaseString isEqual:@"http"]);
    if (++_redirects > (_feed ? 5 : 8) || !allowed || !request.URL.host.length || request.URL.user || request.URL.password) {
        completion(nil);
        return;
    }
    if (_feed) {
        NSMutableURLRequest *next = request.mutableCopy;
        [next setValue:nil forHTTPHeaderField:@"Referer"];
        if (![response.URL.host isEqual:request.URL.host] || ![response.URL.scheme isEqual:request.URL.scheme]
            || ((response.URL.port || request.URL.port) && ![response.URL.port isEqual:request.URL.port])) {
            [next setValue:nil forHTTPHeaderField:@"If-None-Match"];
            [next setValue:nil forHTTPHeaderField:@"If-Modified-Since"];
        }
        completion(next);
    } else completion(request);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task
    didReceiveResponse:(NSURLResponse *)response completionHandler:(void (^)(NSURLSessionResponseDisposition))completion
{
    if (![response isKindOfClass:NSHTTPURLResponse.class] || response.expectedContentLength > (int64_t)_limit) {
        self.failure = @"Invalid or oversized response";
        completion(NSURLSessionResponseCancel);
        return;
    }
    self.response = (NSHTTPURLResponse *)response;
    completion(NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data
{
    if (data.length > _limit - _count) {
        self.failure = @"Download exceeds the size limit";
        [task cancel];
        return;
    }
    _count += data.length;
    if (_file) {
        NSError *error = nil;
        if (![_file writeData:data error:&error]) {
            self.failure = error.localizedDescription ?: @"Could not save the download";
            [task cancel];
        }
    } else [self.bytes appendData:data];
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error
{
    if (error && !self.failure) self.failure = error.localizedDescription;
    dispatch_semaphore_signal(self.finished);
}
@end

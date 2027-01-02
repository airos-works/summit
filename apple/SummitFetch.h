#import <Foundation/Foundation.h>

// A separate session per fetch. Do not share any cookies, credentials or cache
// with a tab, even for redirects. Enforce the size limit on decoded data.
@interface SummitFetch : NSObject <NSURLSessionDataDelegate>
@property(nonatomic, readonly) NSMutableData *bytes;
@property(nonatomic, readonly) NSHTTPURLResponse *response;
@property(nonatomic, readonly) NSString *failure;
// Synchronous, worker threads only. Supply a file to stream to disk.
+ (instancetype)fetch:(NSURLRequest *)request limit:(NSUInteger)limit
    file:(NSFileHandle *)file stopping:(BOOL (^)(void))stopping;
+ (instancetype)feed:(NSURLRequest *)request;
@end

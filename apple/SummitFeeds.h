#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN
// A snapshot of a subscription's request. Fetch on a worker, commit on
// the profile's feed queue, never from a WebKit content process.
@interface SummitFeedRequest : NSObject
@property(nonatomic, readonly) NSString *identifier, *address;
@property(nonatomic, readonly) BOOL parsed;
+ (nullable instancetype)preview:(NSString *)address;
- (void)fetch;
@end

@interface SummitFeeds : NSObject
- (instancetype)initWithFolder:(NSURL *)folder;
+ (NSString *)probe;
+ (NSString *)previewTarget:(NSString *)address;
- (BOOL)follows:(NSString *)address;
- (NSArray<SummitFeedRequest *> *)requests:(NSString *)identifier dueOnly:(BOOL)due;
- (nullable NSDictionary<NSString *, NSString *> *)finish:(SummitFeedRequest *)request;
- (NSInteger)importList:(NSData *)data;
- (NSData *)exportList;
@end

// Each sheet owns its selection and a fresh token for each rendering.
@interface SummitFeedPage : NSObject
- (instancetype)initWithFeeds:(SummitFeeds *)feeds preview:(nullable SummitFeedRequest *)preview;
- (NSString *)render;
- (nullable NSDictionary<NSString *, NSString *> *)performLink:(NSString *)link;
- (BOOL)unfollow:(NSString *)identifier;
@end
NS_ASSUME_NONNULL_END

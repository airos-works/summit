#import "SummitCore.h"
#import <WebKit/WebKit.h>

#import <TargetConditionals.h>
#if TARGET_OS_OSX
// Implemented by the matching Summit build of WebKit.
@interface WKPreferences (Summit)
- (void)summitApplyPreferences;
@end

@interface WKWebpagePreferences (Summit)
- (void)summitExcludeRuleLists:(NSSet<NSString *> * _Nonnull)identifiers;
@end

#endif

NS_ASSUME_NONNULL_BEGIN
@interface SummitSubscription : NSObject
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *title;
@property(nonatomic, readonly) NSString *group;
@property(nonatomic, readonly) NSString *detail;
@property(nonatomic, readonly) BOOL enabled;
@property(nonatomic, readonly) BOOL custom;
@end

@interface SummitFilters : NSObject
+ (void)start:(NSURL *)directory online:(BOOL)online
        apply:(void (^)(NSArray<WKContentRuleList *> *))apply;
+ (void)setOnline:(BOOL)online;
+ (void)update;
+ (NSArray<SummitSubscription *> *)subscriptions;
+ (NSString *)subscribe:(NSString *)address;
+ (void)enable:(SummitSubscription *)entry active:(BOOL)enabled;
+ (void)unsubscribe:(SummitSubscription *)entry;
+ (NSString *)personalRules;
+ (NSString *)saveRules:(NSString *)text;
+ (NSString *)status;
+ (void)stop;
@end
NS_ASSUME_NONNULL_END

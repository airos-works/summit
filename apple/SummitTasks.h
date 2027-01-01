#import <WebKit/WebKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface SummitTaskRow : NSObject
@property(nonatomic, readonly) int32_t pid;
@property(nonatomic, readonly) uint64_t started;
@property(nonatomic, readonly) NSString *role;
@property(nonatomic, readonly) NSString *title;
@property(nonatomic, readonly) NSString *cpu;
@property(nonatomic, readonly) NSString *memory;
@property(nonatomic, readonly) NSArray<NSString *> *tabs;
@end

// One sampler per open Task Manager. Only CPU counters and process
// identities survive between reads, never web views, addresses or titles.
@interface SummitTasks : NSObject
- (void)addTab:(NSString *)identifier view:(nullable WKWebView *)view title:(NSString *)title
       private:(BOOL)hidden unloaded:(BOOL)unloaded;
- (NSArray<SummitTaskRow *> *)sample;
- (BOOL)endProcess:(SummitTaskRow *)row;
@end

@interface SummitPowerWarning : NSObject
@property(nonatomic, readonly) NSString *site;
@property(nonatomic, readonly) NSString *cpu;
@property(nonatomic, readonly) NSArray<NSNumber *> *indices;
@end

@interface SummitPowerMonitor : NSObject
- (void)addProcess:(int32_t)pid address:(NSString *)address hidden:(BOOL)hidden since:(int64_t)since exempt:(BOOL)exempt;
- (NSArray<SummitPowerWarning *> *)checkAt:(int64_t)now
                                    sample:(int64_t (NS_NOESCAPE ^)(int32_t))read NS_SWIFT_NAME(check(at:sample:));
- (void)quiet:(NSString *)site now:(int64_t)now;
+ (int64_t)cpuMicros:(int32_t)pid;
@end

NS_ASSUME_NONNULL_END

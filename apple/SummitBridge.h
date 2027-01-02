#import "SummitCore.h"
#import <WebKit/WebKit.h>

#import <TargetConditionals.h>
#if TARGET_OS_OSX
#import "SummitTasks.h"

// The bundled Mac engine supports user style sheets and text-only zoom.
// The mobile target uses only public WebKit APIs.
@interface WKWebViewConfiguration (SummitTweaks)
- (void)_setColorFilterEnabled:(BOOL)value NS_SWIFT_NAME(summitColorFilter(_:));
@end
@interface WKWebView (SummitTweaks)
@property(nonatomic, setter=_setTextZoomFactor:) double _textZoomFactor NS_SWIFT_NAME(summitTextZoom);
@end
@interface WKUserContentController (SummitStyles)
- (void)summitReplaceStyle:(NSString * _Nonnull)style pattern:(NSString * _Nonnull)pattern;
@end

// Only move an actual link activation out of a pinned page. The bundled
// engine distinguishes it from a redirect or script-initiated navigation.
@interface WKNavigationAction (SummitPin)
- (BOOL)_isUserInitiated NS_SWIFT_NAME(summitUserInitiated());
- (BOOL)_isRedirect NS_SWIFT_NAME(summitRedirect());
@end

// The inspector and frame handle belong to the bundled engine. Keep
// these selectors out of the system WebKit build on iPhone and iPad.
@protocol SummitInspector <NSObject>
@property(nonatomic, readonly) BOOL isVisible;
@property(nonatomic, readonly) BOOL isConnected;
- (void)show;
- (void)showConsole;
- (void)showMainResourceForFrame:(NSObject * _Nonnull)frame NS_SWIFT_NAME(showSource(_:));
- (void)toggleElementSelection;
- (void)close;
@end

@interface WKWebView (SummitInspection)
@property(nonatomic, readonly, nullable) id<SummitInspector> _inspector NS_SWIFT_NAME(summitInspector);
@property(nonatomic, readonly, nullable) NSObject *_mainFrame NS_SWIFT_NAME(summitMainFrame);
@end

// Cocoa SPI from the bundled WebKit. The system iOS build has no
// access to process IDs, so it uses the mobile budget and OS warnings.
@interface WKWebView (SummitMemory)
- (pid_t)_webProcessIdentifier NS_SWIFT_NAME(summitProcessID());
@property(nonatomic, readonly) BOOL _isPlayingAudio NS_SWIFT_NAME(summitAudible);
- (NSUInteger)_mediaMutedState NS_SWIFT_NAME(summitMutedState());
- (void)_setPageMuted:(NSUInteger)state NS_SWIFT_NAME(summitSetPageMuted(_:));
- (BOOL)_isPictureInPictureActive NS_SWIFT_NAME(summitPictureInPicture());
- (NSInteger)_displayCaptureState NS_SWIFT_NAME(summitDisplayCapture());
- (NSInteger)_systemAudioCaptureState NS_SWIFT_NAME(summitSystemAudioCapture());
@end

// The bundled engine supplies _WKContextMenuElementInfo and its hit
// test result. Describe just their selectors without linking the hosted
// SDK checks to the engine's concrete classes.
@protocol SummitLinkHit <NSObject>
@property(nonatomic, readonly, getter=isSelected) BOOL selected;
@property(nonatomic, readonly, nullable) NSURL *absoluteLinkURL;
@property(nonatomic, readonly, nullable) NSString *linkLabel;
@end

@protocol SummitMenuElement <NSObject>
@property(nonatomic, readonly) BOOL allowsFollowingLink;
@property(nonatomic, readonly, nonnull) id<SummitLinkHit> hitTestResult;
@end

// Implemented by the matching Summit build of WebKit.
@interface WKPreferences (Summit)
- (void)summitApplyPreferences;
- (void)_setDeveloperExtrasEnabled:(BOOL)enabled NS_SWIFT_NAME(summitDeveloperExtras(_:));
- (void)_setAllowsPictureInPictureMediaPlayback:(BOOL)allowed NS_SWIFT_NAME(summitAllowPicture(_:));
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

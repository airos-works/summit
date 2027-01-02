#import <Foundation/Foundation.h>
#import "SummitTabLayout.h"
#import "SummitFeeds.h"

NS_ASSUME_NONNULL_BEGIN
typedef NS_ENUM(NSInteger, SummitLoadStart) {
    SummitLoadStartPage, SummitLoadStartPerson, SummitLoadStartAutomatic
};

@interface SummitResend : NSObject
@property(nonatomic, readonly) BOOL showTab;
@property(nonatomic, readonly) NSString *title;
@property(nonatomic, readonly) NSString *message;
@property(nonatomic, readonly) NSString *confirm;
@property(nonatomic, readonly) NSString *cancel;
- (nullable instancetype)initWithAddress:(NSString *)address start:(SummitLoadStart)start
    visible:(BOOL)visible busy:(BOOL)busy refused:(BOOL)refused;
@end

#if TARGET_OS_OSX
typedef NS_ENUM(NSInteger, SummitPinAction) {
    SummitPinActionClose,
    SummitPinActionReset,
    SummitPinActionUnload,
};

@interface SummitPinLabel : NSObject
@property(nonatomic, readonly) NSString *title;
@property(nonatomic, readonly) NSInteger count;
@property(nonatomic, readonly) NSString *badge;
@end

// Immutable so the window's last choices can be shared by several tabs.
@interface SummitViewport : NSObject
+ (NSArray<NSString *> *)devices;
+ (NSArray<NSString *> *)agents;
@property(nonatomic, readonly) NSInteger device;
@property(nonatomic, readonly) NSInteger agent;
@property(nonatomic, readonly) NSInteger width;
@property(nonatomic, readonly) NSInteger height;
@property(nonatomic, readonly, nullable) NSString *userAgent;
- (SummitViewport *)choosingDevice:(NSInteger)index NS_SWIFT_NAME(choosingDevice(_:));
- (SummitViewport *)choosingAgent:(NSInteger)index NS_SWIFT_NAME(choosingAgent(_:));
- (SummitViewport *)sized:(int)width height:(int)height NS_SWIFT_NAME(sized(_:_:));
@end

#endif

@interface SummitCapture : NSObject
+ (NSString *)metrics;
+ (NSString *)prepare;
+ (NSString *)hideFixed;
+ (NSString *)restore;
+ (NSString *)startArea;
+ (NSString *)readArea;
+ (NSString *)stopArea;
+ (NSString *)areaHint;
+ (BOOL)picking:(NSString *)result;
+ (NSString *)filename:(NSString *)title address:(NSString *)address;
// A nil area selects the viewport unless full is set. Full-page rectangles
// are in document coordinates. Other rectangles are relative to the view.
- (nullable instancetype)initWithMetrics:(NSString *)metrics zoom:(double)zoom scale:(double)scale
                                    full:(BOOL)full area:(nullable NSString *)area;
@property(nonatomic, readonly) NSInteger tileCount;
- (CGRect)rectangleAtIndex:(NSInteger)index NS_SWIFT_NAME(rectangle(at:));
@property(nonatomic, readonly) NSString *question;
@property(nonatomic, readonly) NSInteger width;
@property(nonatomic, readonly) NSInteger height;
@end

#if TARGET_OS_OSX
typedef NS_ENUM(NSInteger, SummitEditAction) {
    SummitEditActionStart, SummitEditActionCount, SummitEditActionNext, SummitEditActionPrevious,
    SummitEditActionReplace, SummitEditActionReplaceAll, SummitEditActionUndoAll, SummitEditActionEnd
};

@interface SummitPageEdit : NSObject
+ (NSString *)selectionScript:(BOOL)jump;
+ (NSString *)findText:(NSString *)selection;
+ (NSString *)script:(SummitEditAction)action find:(NSString *)find replacement:(NSString *)replacement
           matchCase:(BOOL)matchCase wholeWord:(BOOL)wholeWord withoutUndo:(BOOL)withoutUndo;
- (nullable instancetype)initWithResult:(NSString *)json;
@property(nonatomic, readonly) NSString *selection;
@property(nonatomic, readonly) NSString *status;
@property(nonatomic, readonly) BOOL ready;
@property(nonatomic, readonly) BOOL moreSteps;
@property(nonatomic, readonly) BOOL askBeforeContinuing;
@property(nonatomic, readonly) NSInteger seconds;
@property(nonatomic, readonly) NSInteger replaced;
@end
#endif

@interface SummitHiddenRule : NSObject
@property(nonatomic, readonly) NSUInteger line;
@property(nonatomic, readonly) NSString *rule;
@property(nonatomic, readonly) NSString *selectorText;
- (nullable NSString *)removingFrom:(NSString *)filters;
@end

@interface SummitTweak : NSObject
@property(nonatomic, readonly) NSString *host;
@property(nonatomic, readonly) NSString *pattern;
@property(nonatomic, readonly) BOOL empty;
@property(nonatomic, readonly) BOOL dark;
@property(nonatomic, readonly) NSString *font;
@property(nonatomic, readonly) NSInteger textSize;
@property(nonatomic, readonly) BOOL hideSticky;
@property(nonatomic, readonly) BOOL allowCopy;
@property(nonatomic, readonly) NSString *css;
@property(nonatomic, readonly) NSString *script;
@property(nonatomic, readonly) BOOL runScript;
@property(nonatomic, readonly) BOOL runInPrivate;
@property(nonatomic, readonly) NSString *style;
@property(nonatomic, readonly) NSString *stickyScript;
@property(nonatomic, readonly) NSString *copyScript;
+ (NSString *)editScript;
+ (NSInteger)minimumTextSize;
+ (NSInteger)maximumTextSize;
- (SummitTweak *)reset;
- (nullable SummitTweak *)appearance:(BOOL)dark font:(NSString *)font textSize:(NSInteger)size
    hideSticky:(BOOL)hideSticky allowCopy:(BOOL)allowCopy css:(NSString *)css;
- (nullable SummitTweak *)changingScript:(NSString *)script approved:(BOOL)approved inPrivate:(BOOL)inPrivate;
- (NSString *)program:(BOOL)hidden restricted:(BOOL)restricted;
- (NSArray<SummitHiddenRule *> *)hiddenRules:(NSString *)filters;
+ (NSString *)countsScript:(NSArray<SummitHiddenRule *> *)rules;
@end

@interface SummitEngine : NSObject
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) NSString *keyword;
@property(nonatomic, readonly) NSString *address;
@property(nonatomic, readonly) NSString *suggestions;
+ (NSString *)linksScript;
+ (NSUInteger)descriptionLimit;
+ (nullable NSString *)firstLink:(NSString *)json page:(NSString *)page;
+ (nullable SummitEngine *)fromXML:(NSString *)xml NS_SWIFT_NAME(parse(_:));
@end

@interface SummitSiteSearch : NSObject
@property(nonatomic, readonly) NSString *label;
@property(nonatomic, readonly) NSString *host;
@property(nonatomic, readonly) NSString *typed;
- (NSString *)destination:(NSString *)query;
@end

@interface SummitCommand : NSObject
@property(nonatomic) NSString *identifier;
@property(nonatomic) NSString *title;
@property(nonatomic, nullable) NSString *calculation;
@property(nonatomic, nullable) NSString *createAddress;
@property(nonatomic) BOOL preferred;
@end

@interface SummitSidebarPaint : NSObject
@property(nonatomic, readonly) NSArray<NSNumber *> *stops;
@property(nonatomic, readonly) double grain;
@property(nonatomic, readonly) double secondary;
@property(nonatomic, readonly) BOOL lowered;
@property(class, nonatomic, readonly) NSData *grainTile;
@property(class, nonatomic, readonly) NSInteger grainSize;
- (NSArray<NSNumber *> *)lineInSize:(CGSize)size NS_SWIFT_NAME(line(in:));
@end

@interface SummitSpaceTheme : NSObject
@property(nonatomic, readonly) NSArray<NSNumber *> *colors;
@property(nonatomic, readonly) NSInteger angle;
@property(nonatomic, readonly) NSInteger strength;
@property(nonatomic, readonly) NSInteger grain;
- (instancetype)initWithColors:(NSArray<NSNumber *> *)colors angle:(NSInteger)angle
    strength:(NSInteger)strength grain:(NSInteger)grain;
- (SummitSidebarPaint *)paintDark:(BOOL)dark accent:(uint32_t)accent NS_SWIFT_NAME(paint(dark:accent:));
@end

@interface SummitSpace : NSObject
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) NSString *icon;
@property(nonatomic, readonly) NSString *mark;
@property(nonatomic, readonly) NSString *color;
@property(nonatomic, readonly) uint32_t rgb;
@property(nonatomic, readonly, nullable) SummitSpaceTheme *theme;
@property(nonatomic, readonly) uint32_t container;
@end

// A transient snapshot. Indices are local to this one lookup and start
// at 1, so restored windows can have overlapping tab numbers.
@interface SummitOpenTabs : NSObject
- (void)addAddress:(NSString *)address container:(uint32_t)container local:(BOOL)local lastUsed:(int64_t)lastUsed
    NS_SWIFT_NAME(add(_:container:local:lastUsed:));
- (NSInteger)findAddress:(NSString *)address container:(uint32_t)container scope:(NSString *)scope
    NS_SWIFT_NAME(find(_:container:scope:));
@end

@interface SummitPage : NSObject
@property(nonatomic, copy) NSString *tabName;
@property(nonatomic, copy) NSString *tabIcon;
+ (NSString *)cleanTabName:(NSString *)text;
+ (NSString *)cleanTabIcon:(NSString *)text;
@property(nonatomic, copy) NSString *pinID;
@property(nonatomic, readonly) NSString *address;
@property(nonatomic, readonly) NSString *title;
@property(nonatomic, copy) NSString *space;
@property(nonatomic) uint32_t container;
@property(nonatomic) BOOL temporary;
- (instancetype)initWithAddress:(NSString *)address title:(NSString *)title;
@end

// Immutable snapshots. URLs need not be unique across imported folders.
@interface SummitBookmark : NSObject
@property(nonatomic, readonly) int64_t number;
@property(nonatomic, readonly) int64_t parent;
@property(nonatomic, readonly) NSInteger position;
@property(nonatomic, readonly) NSString *title;
@property(nonatomic, readonly) NSString *address;
@property(nonatomic, readonly) NSString *tags;
@property(nonatomic, readonly) NSString *keywords;
@property(nonatomic, readonly) NSString *notes;
@property(nonatomic, readonly) BOOL folder;
@property(nonatomic, readonly) BOOL separator;
@property(nonatomic, readonly) BOOL smart;
@property(nonatomic, readonly) BOOL web;
@property(nonatomic, readonly) NSArray<SummitBookmark *> *children;
@end

@interface SummitPin : NSObject
@property(nonatomic, readonly) SummitPage *page;
@property(nonatomic, readonly) NSString *customName;
@property(nonatomic, readonly) BOOL favorite;
@property(nonatomic, readonly) BOOL folder;
@property(nonatomic, readonly) BOOL available;
@property(nonatomic, readonly) NSInteger depth;
@property(nonatomic, readonly) NSString *parent;
@end

@interface SummitOfflineCapture : NSObject
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *address;
- (BOOL)stage:(NSData *)pdf;
@end

@interface SummitWindow : NSObject
@property(nonatomic) BOOL compact;
@property(nonatomic) BOOL focus;
@property(nonatomic, readonly) SummitTabLayout *layout;
@property(nonatomic, readonly) NSArray<NSNumber *> *numbers;
@property(nonatomic, readonly) NSArray<SummitPage *> *tabs;
@property(nonatomic, readonly) NSUInteger selected;
- (instancetype)initWithTabs:(NSArray<SummitPage *> *)tabs selected:(NSUInteger)selected;
- (instancetype)initWithTabs:(NSArray<SummitPage *> *)tabs selected:(NSUInteger)selected
    numbers:(NSArray<NSNumber *> *)numbers layout:(SummitTabLayout *)layout;
@end

@interface SummitExtension : NSObject
+ (BOOL)isStorePage:(NSString *)address;
+ (nullable instancetype)reviewStore:(NSString *)address root:(NSURL *)folder
    replacing:(nullable SummitExtension *)previous error:(NSError **)error;
@property(nonatomic, readonly) NSString *source;
@property(nonatomic, readonly) NSString *version;
@property(nonatomic, readonly) BOOL updating;
+ (nullable NSString *)digest:(NSURL *)folder error:(NSError **)error;
+ (nullable instancetype)stage:(NSURL *)source root:(NSURL *)folder error:(NSError **)error;
+ (nullable NSArray<SummitExtension *> *)installed:(NSURL *)folder error:(NSError **)error;
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) NSString *fingerprint;
@property(nonatomic, readonly) NSURL *folder;
@property(nonatomic, readonly) BOOL enabled;
@property(nonatomic, readonly) BOOL blocked;
- (BOOL)install:(NSString *)name version:(NSString *)version fingerprint:(NSString *)digest
    permissions:(NSArray<NSString *> *)permissions sites:(NSArray<NSString *> *)sites error:(NSError **)error;
- (BOOL)approved:(NSArray<NSString *> *)permissions sites:(NSArray<NSString *> *)sites;
- (BOOL)enable:(BOOL)enabled error:(NSError **)error;
- (BOOL)removeWithError:(NSError **)error;
@end

// An exact account identity. A display title would shorten or normalize
// a username, which could make Edit or Remove target a different account.
@interface SummitAccount : NSObject
@property(nonatomic, readonly) NSString *origin;
@property(nonatomic, readonly) NSString *user;
@end

@interface SummitFieldOffer : NSObject
@property(nonatomic, readonly) NSString *origin;
@property(nonatomic, readonly) NSString *summary;
@property(nonatomic, readonly) BOOL saving;
@property(nonatomic, readonly) BOOL password;
@property(nonatomic, readonly) BOOL updating;
@property(nonatomic, readonly) NSArray<NSString *> *choices;
- (BOOL)prepare;
- (nullable NSString *)answer:(NSUInteger)choice;
@end

@interface SummitSyncField : NSObject
@property(nonatomic, readonly) NSString *kind;
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *label;
@property(nonatomic, readonly) NSString *value;
@property(nonatomic, readonly) NSArray<NSString *> *options;
@property(nonatomic, readonly) NSArray<NSString *> *labels;
@end

@interface SummitSyncPanel : NSObject
- (nullable NSArray<SummitSyncField *> *)refresh;
- (BOOL)changesCategories:(NSDictionary<NSString *, NSString *> *)values;
- (BOOL)needsVerification:(NSString *)action values:(NSDictionary<NSString *, NSString *> *)values;
- (void)press:(NSString *)action values:(NSDictionary<NSString *, NSString *> *)values;
@end

@interface SummitSyncDevice : NSObject
@property(nonatomic, readonly) NSString *identifier;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) NSString *detail;
@property(nonatomic, readonly) NSArray<SummitPage *> *tabs;
@end

@interface SummitMemoryTab : NSObject
@property(nonatomic, copy) NSString *address;
@property(nonatomic) int64_t lastUsed;
@property(nonatomic) int64_t audibleUntil;
@property(nonatomic) int64_t reopened;
@property(nonatomic) uint32_t switches;
@property(nonatomic) BOOL pinned;
@property(nonatomic) BOOL busy;
@property(nonatomic) BOOL privateMode;
@property(nonatomic) uint64_t bytes;
@end

// Immutable snapshots. Only definitions belong to the profile. A response
// and its refresh clock belong to one running browser profile.
typedef NS_ENUM(NSInteger, SummitLiveFilter) {
    SummitLiveFilterMine, SummitLiveFilterReviews, SummitLiveFilterAssigned, SummitLiveFilterQuery
};

@interface SummitLiveFolder : NSObject
@property(nonatomic, readonly) NSString *identifier, *name, *title, *host, *query, *space, *problem;
@property(nonatomic, readonly) NSString *requestAddress, *pageAddress;
@property(nonatomic, readonly) BOOL gitLab, issues, collapsed;
@property(nonatomic, readonly) SummitLiveFilter filter;
- (instancetype)initWithOriginal:(nullable SummitLiveFolder *)original name:(NSString *)name
    gitLab:(BOOL)gitLab host:(NSString *)host issues:(BOOL)issues filter:(SummitLiveFilter)filter
    query:(NSString *)query space:(NSString *)space;
- (BOOL)matchesSpace:(NSString *)space;
- (BOOL)sameListing:(SummitLiveFolder *)other;
@end

@interface SummitLiveItem : NSObject
@property(nonatomic, readonly) NSString *address, *title, *place, *author, *state;
@property(nonatomic, readonly) NSInteger comments;
@end

@interface SummitLiveList : NSObject
@property(nonatomic, readonly) SummitLiveFolder *folder;
@property(nonatomic, readonly) NSString *message;
@property(nonatomic, readonly) NSArray<SummitLiveItem *> *items;
@property(nonatomic, readonly) NSUInteger more;
- (instancetype)initWithFolder:(SummitLiveFolder *)folder;
- (BOOL)due:(int64_t)now visible:(BOOL)visible manual:(BOOL)manual;
- (SummitLiveList *)reading:(NSInteger)status data:(NSData *)data at:(int64_t)now;
@end

// One owner on the main actor. Only the core writer touches its snapshots.
@interface SummitCore : NSObject
@property(nonatomic, readonly, nullable) SummitFeeds *feeds;
@property(nonatomic, readonly) BOOL canEditLiveFolders, connectionsEnabled;
@property(nonatomic) BOOL refreshLiveFolders, refreshFeeds;
@property(nonatomic, readonly) NSArray<SummitLiveFolder *> *liveFolders;
- (NSString *)saveLiveFolder:(SummitLiveFolder *)folder replacing:(nullable SummitLiveFolder *)original;
- (BOOL)collapseLiveFolder:(SummitLiveFolder *)original collapsed:(BOOL)collapsed;
- (BOOL)removeLiveFolder:(SummitLiveFolder *)original;
#if TARGET_OS_IOS
+ (NSString *)paperScript;
+ (CGSize)paperSize:(NSString *)hint fallback:(CGSize)fallback;
#endif
@property(nonatomic, readonly, nullable) NSURL *extensionDirectory;
@property(nonatomic, readonly, nullable) NSURL *filterDirectory;
- (instancetype)initWithFolder:(NSURL *)folder;
@property(nonatomic, readonly) NSString *warning;
@property(nonatomic, readonly) NSArray<SummitWindow *> *windows;
@property(nonatomic, readonly) NSArray<SummitSpace *> *spaces;
// The named stores a space owns, independent of its new-tab choice.
@property(nonatomic, readonly) NSArray<SummitSpace *> *containers;
@property(nonatomic) int64_t newTabContainer;
+ (NSString *)temporaryName:(uint32_t)identifier;
- (BOOL)useContainer:(uint32_t)container space:(NSString *)identifier;
- (BOOL)changePinContainer:(NSString *)identifier from:(uint32_t)previous to:(uint32_t)container;
@property(nonatomic, readonly) NSArray<SummitPin *> *pins;
- (nullable NSString *)pinPage:(SummitPage *)page favorite:(BOOL)favorite privateMode:(BOOL)hidden
    NS_SWIFT_NAME(pinPage(_:favorite:privateMode:));
- (BOOL)addPinFolder:(NSString *)title space:(NSString *)space favorite:(BOOL)favorite;
- (BOOL)renamePin:(NSString *)identifier title:(NSString *)title;
- (BOOL)movePin:(NSString *)identifier space:(NSString *)space favorite:(BOOL)favorite parent:(NSString *)parent;
- (BOOL)unpin:(NSString *)identifier;
- (nullable NSString *)addSpace:(NSString *)name container:(uint32_t)container;
- (nullable NSString *)addSpace:(NSString *)name container:(uint32_t)container icon:(NSString *)icon;
- (NSString *)resolvedSpace:(NSString *)identifier;
- (BOOL)renameSpace:(NSString *)identifier name:(NSString *)name;
- (BOOL)editSpace:(NSString *)identifier name:(NSString *)name icon:(NSString *)icon;
- (BOOL)changeSpaceColor:(NSString *)identifier color:(NSString *)color;
- (BOOL)changeSpaceTheme:(NSString *)identifier theme:(nullable SummitSpaceTheme *)theme;
- (BOOL)moveSpace:(NSString *)identifier earlier:(BOOL)earlier;
- (NSString *)neighborSpace:(NSString *)identifier previous:(BOOL)previous;
- (BOOL)removeSpace:(NSString *)identifier;
+ (NSString *)permissionOrigin:(NSString *)address;
// nil asks through WebKit. Private tabs only inherit saved refusals.
- (nullable NSNumber *)answer:(NSString *)kind origin:(NSString *)origin privateMode:(BOOL)hidden;
- (void)remember:(NSString *)kind origin:(NSString *)origin answer:(nullable NSNumber *)answer;
- (NSString *)ruleSite:(NSString *)address;
- (BOOL)blockingOff:(NSString *)address;
- (void)setBlockingOff:(BOOL)off address:(NSString *)address;
- (BOOL)assignSite:(NSString *)address container:(uint32_t)container;
- (uint32_t)route:(NSString *)address current:(uint32_t)container privateMode:(BOOL)hidden
           routed:(BOOL)routed form:(BOOL)form;
@property(nonatomic, readonly) NSArray<SummitPage *> *bookmarks;
@property(nonatomic, readonly) NSArray<SummitBookmark *> *bookmarkRoots;
@property(nonatomic) BOOL showBookmarksBar;
@property(nonatomic, readonly) BOOL canUndoBookmarkDeletion;
- (nullable SummitBookmark *)bookmarkAtAddress:(NSString *)address NS_SWIFT_NAME(bookmark(at:));
- (NSString *)bookmarkPath:(int64_t)number;
- (NSArray<SummitBookmark *> *)smartResults:(int64_t)number container:(uint32_t)container;
- (int64_t)saveBookmark:(int64_t)number folder:(BOOL)folder parent:(int64_t)parent title:(NSString *)title
    address:(NSString *)address tags:(NSString *)tags keywords:(NSString *)keywords notes:(NSString *)notes;
- (BOOL)moveBookmark:(int64_t)number parent:(int64_t)parent position:(NSInteger)position;
- (BOOL)placeBookmark:(SummitPage *)page parent:(int64_t)parent position:(NSInteger)position;
- (NSUInteger)bookmarkTabs:(NSArray<SummitPage *> *)pages folder:(NSString *)name;
- (BOOL)deleteBookmark:(int64_t)number;
- (BOOL)undoBookmarkDeletion;
@property(nonatomic, readonly) NSArray<SummitPage *> *history;
@property(nonatomic, readonly) NSArray<SummitPage *> *reading;
- (BOOL)hasOwnHistory:(uint32_t)container;
- (NSString *)beginOwnHistory:(uint32_t)container;
- (NSString *)endOwnHistory:(uint32_t)container merge:(BOOL)merge;
- (void)clearOwnHistory:(uint32_t)container;
- (NSArray<SummitPage *> *)historyForContainer:(uint32_t)container NS_SWIFT_NAME(history(in:));
- (NSArray<SummitPage *> *)frequentForContainer:(uint32_t)container NS_SWIFT_NAME(frequent(in:));
@property(nonatomic, readonly) NSDictionary<NSString *, NSString *> *engines;
- (nullable SummitTweak *)tweakForAddress:(NSString *)address NS_SWIFT_NAME(tweak(for:));
- (NSString *)saveTweak:(SummitTweak *)value replacing:(SummitTweak *)original privateMode:(BOOL)hidden;
@property(nonatomic, readonly) NSArray<SummitEngine *> *customEngines;
- (NSString *)saveEngine:(nullable SummitEngine *)original name:(NSString *)name keyword:(NSString *)keyword
    address:(NSString *)address suggestions:(NSString *)suggestions;
- (BOOL)removeEngine:(SummitEngine *)original;
- (nullable SummitSiteSearch *)siteSearch:(NSString *)typed privateMode:(BOOL)hidden;
@property(nonatomic, copy) NSString *searchEngine;
@property(nonatomic, copy) NSString *privateEngine;
@property(nonatomic) BOOL addressInSidebar;
@property(nonatomic) BOOL recentTabOrder;
@property(nonatomic) BOOL pullToReload;
- (BOOL)mayPullInFullScreen:(BOOL)fullScreen selecting:(BOOL)selecting loading:(BOOL)loading
    NS_SWIFT_NAME(mayPull(inFullScreen:selecting:loading:));
+ (double)pullSign:(double)distance;
+ (BOOL)pullReloads:(double)distance;
@property(nonatomic, copy) NSString *memorySaver;
@property(nonatomic, readonly) NSString *memorySummary;
@property(nonatomic, readonly) NSArray<NSString *> *keepAwakeSites;
- (BOOL)saveKeepAwakeSites:(NSString *)sites;
- (BOOL)keepAwake:(NSString *)address;
+ (NSString *)editedFormScript;
- (NSArray<NSNumber *> *)idlePages:(NSArray<SummitMemoryTab *> *)pages now:(int64_t)now
    used:(uint64_t)used warning:(NSInteger)warning;
#if TARGET_OS_OSX
@property(nonatomic, copy) NSString *pinnedClose;
@property(nonatomic) BOOL unreadBadges;
+ (BOOL)leavesPinnedSite:(NSString *)address destination:(NSString *)destination;
- (BOOL)showsUnreadForPin:(NSString *)identifier;
- (void)showUnread:(BOOL)enabled forPin:(NSString *)identifier;
- (nullable SummitPinLabel *)pinLabel:(NSString *)identifier title:(NSString *)title;
- (SummitPinAction)pinActionWhenUnloaded:(BOOL)unloaded atTarget:(BOOL)atTarget
    NS_SWIFT_NAME(pinAction(unloaded:atTarget:));
- (BOOL)updatePin:(SummitPage *)page privateMode:(BOOL)hidden;
- (BOOL)editPin:(SummitPin *)pin name:(NSString *)name address:(NSString *)address;
@property(nonatomic) BOOL busyTabWarnings;
+ (uint64_t)footprint:(int32_t)process;
+ (NSString *)pictureScript;
+ (NSString *)soundSite:(NSString *)address;
@property(nonatomic, readonly) NSArray<NSString *> *mutedSites;
- (BOOL)siteMuted:(NSString *)address;
- (BOOL)muteSite:(NSString *)address muted:(BOOL)muted privateMode:(BOOL)hidden;
- (BOOL)unmuteHost:(NSString *)host privateMode:(BOOL)hidden;
#endif
@property(nonatomic) BOOL newTabsNextToCurrent;
@property(nonatomic) BOOL smallWindowsAbove;
@property(nonatomic) BOOL returnToOpener;
@property(nonatomic, copy) NSString *switchToOpen;
@property(nonatomic) BOOL hoverCards;
@property(nonatomic) BOOL switcherCards;
- (NSArray<SummitCommand *> *)commands:(NSString *)typed available:(NSArray<NSString *> *)available
    page:(BOOL)page privateMode:(BOOL)hidden;
- (void)pickCommand:(NSString *)identifier typed:(NSString *)typed;
+ (NSString *)readAloudScript;
+ (NSString *)speechLanguage:(NSString *)language text:(NSString *)text;

+ (NSArray<NSNumber *> *)openTabs:(NSArray<SummitPage *> *)pages matching:(NSString *)typed limit:(NSUInteger)limit;
@property(nonatomic) BOOL verticalTabs;
@property(nonatomic) BOOL sidebarRight;
@property(nonatomic) BOOL compactMode;
@property(nonatomic) BOOL verticalTabsCollapsed;
@property(nonatomic) NSInteger verticalTabsWidth;
@property(nonatomic) BOOL restoreSession;
@property(nonatomic) BOOL removeTracking;
@property(nonatomic) BOOL skipRedirects;
@property(nonatomic) BOOL blockTrackers;
@property(nonatomic) BOOL httpsOnly;
@property(nonatomic) BOOL allowAutoplay;
- (nullable NSURLRequest *)resolve:(NSString *)text privateMode:(BOOL)hidden;
- (NSArray<SummitPage *> *)suggest:(NSString *)text privateMode:(BOOL)hidden container:(uint32_t)container;
- (NSString *)display:(NSString *)url;
- (NSString *)share:(NSString *)url privateMode:(BOOL)hidden;
- (NSString *)markdown:(SummitPage *)page privateMode:(BOOL)hidden;
- (nullable NSString *)highlight:(NSString *)address directive:(NSString *)directive;
- (NSString *)navigation:(NSString *)url from:(NSString *)source;
- (void)saveWindows:(NSArray<SummitWindow *> *)windows;
- (void)visit:(SummitPage *)page;
- (BOOL)bookmarked:(NSString *)url;
- (void)toggleBookmark:(SummitPage *)page;
- (nullable NSString *)readLater:(SummitPage *)page;
- (nullable SummitOfflineCapture *)beginCopy:(NSString *)identifier address:(NSString *)address privateMode:(BOOL)hidden;
- (BOOL)finishCopy:(SummitOfflineCapture *)capture;
- (nullable NSURL *)offlineFile:(NSString *)address;
- (void)removeCopy:(NSString *)address;
- (BOOL)unread:(NSString *)address;
- (void)markReading:(NSString *)address read:(BOOL)read;
- (void)removeReading:(NSString *)url;
- (void)clearHistory;
+ (BOOL)leftPin:(NSString *)target page:(NSString *)page;
- (NSString *)spaceLinks:(NSString *)space pages:(NSArray<SummitPage *> *)pages;
- (NSData *)exportSpaces:(NSArray<SummitPage *> *)pages;
- (NSData *)exportBookmarks;
- (NSString *)importBookmarks:(NSURL *)file;
- (double)zoom:(NSString *)url;
- (double)adjustZoom:(NSString *)url current:(double)value direction:(NSInteger)direction remember:(BOOL)remember;
- (NSArray<NSString *> *)downloadNames;
- (BOOL)recordDownload:(NSURL *)file privateMode:(BOOL)hidden;
- (BOOL)clearDownloads;
+ (BOOL)isAttachment:(NSString *)field;
+ (NSString *)filename:(NSString *)name number:(NSUInteger)number;
+ (BOOL)onion:(NSString *)url;
- (void)prepareDetails:(NSData * _Nullable (^)(BOOL seal, NSData *input))protect;
@property(nonatomic, readonly) BOOL detailsAvailable;
@property(nonatomic) BOOL savePasswords;
@property(nonatomic) BOOL suggestPasswords;
+ (NSString *)mediaScript;
+ (NSString *)detailScript:(BOOL)passwords;
- (nullable SummitFieldOffer *)offer:(NSString *)text address:(NSString *)address secure:(BOOL)secure
                         privateMode:(BOOL)hidden passwords:(BOOL)passwords container:(uint32_t)container;
- (BOOL)saveAddress:(SummitFieldOffer *)offer;
- (nullable NSArray<SummitAccount *> *)signInAccounts;
- (BOOL)forgetAccount:(SummitAccount *)item NS_SWIFT_NAME(forgetAccount(_:));
- (BOOL)changeAccount:(SummitAccount *)item user:(NSString *)user password:(NSString *)password
    NS_SWIFT_NAME(changeAccount(_:user:password:));
- (nullable NSString *)passwordReport;
- (NSString *)importPasswords:(NSURL *)file;
- (NSArray<NSString *> *)neverSave;
- (void)excludePasswords:(BOOL)exclude origin:(NSString *)origin;
- (void)clearForms;
- (void)startSync:(NSString *)platform name:(NSString *)name;
- (SummitSyncPanel *)syncPanel;
- (BOOL)processSync;
- (NSInteger)nextSyncMilliseconds;
- (nullable NSURL *)takeAuthorizationURL;
- (NSArray<SummitSyncDevice *> *)syncDevices;
- (NSString *)sendPage:(SummitPage *)page to:(NSString *)device;
- (void)forgetDevice:(NSString *)identifier;
- (NSString *)openArrivals:(void (^)(SummitPage *))open;
+ (NSArray<NSNumber *> *)tabOrder:(NSArray<SummitPage *> *)pages byTitle:(BOOL)byTitle;
+ (BOOL)isSyncAuthorization:(NSString *)address;
- (NSString *)flush;
@end
NS_ASSUME_NONNULL_END

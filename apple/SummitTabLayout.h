#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

NS_ASSUME_NONNULL_BEGIN

@interface SummitSpaceSwipe : NSObject
- (NSInteger)moveX:(double)x y:(double)y precise:(BOOL)precise milliseconds:(int64_t)milliseconds
    NS_SWIFT_NAME(move(x:y:precise:milliseconds:));
@property(nonatomic, readonly) BOOL sideways;
- (void)end;
@end

@interface SummitTabRow : NSObject
@property(nonatomic) int64_t number;
@property(nonatomic) BOOL header;
@property(nonatomic) int64_t parent;
@property(nonatomic) NSInteger depth;
@property(nonatomic) NSUInteger count;
@property(nonatomic) BOOL collapsed;
@property(nonatomic) NSString *title;
@property(nonatomic) NSString *path;
@property(nonatomic) NSString *color;
@property(nonatomic) uint32_t rgb;
@end

@interface SummitTileDrop : NSObject
@property(nonatomic, readonly) NSString *edge;
@property(nonatomic, readonly) CGRect frame;
- (instancetype)initAtPoint:(CGPoint)point size:(CGSize)size;
@end

@interface SummitPane : NSObject
@property(nonatomic) int64_t number;
@property(nonatomic) CGRect frame;
@property(nonatomic) BOOL splitter;
@property(nonatomic) BOOL horizontal;
@end

typedef struct {
    int64_t group;
    int64_t tab;
    bool after;
    int64_t into;
} SummitGroupMove;

// Immutable values for the window's undo stack. Never retain a Tab or a
// web view, and leave the page's own title and site icon alone.
@interface SummitTabAttributes : NSObject
@property(nonatomic, readonly) NSString *space;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) NSString *icon;
- (instancetype)initWithSpace:(NSString *)space name:(NSString *)name icon:(NSString *)icon;
@end

@interface SummitTabLayout : NSObject
+ (int64_t)nextID;
+ (NSArray<NSNumber *> *)highlight:(NSArray<NSNumber *> *)members active:(int64_t)active
    target:(int64_t)target selected:(BOOL)selected;
+ (NSString *)addressLines:(NSArray<NSString *> *)addresses;
- (void)sync:(NSArray<NSNumber *> *)tabs pins:(NSArray<NSNumber *> *)pins;
- (void)opened:(int64_t)child from:(int64_t)opener;
- (void)selected:(int64_t)tab;
- (int64_t)preferredTab:(NSArray<NSNumber *> *)candidates favorites:(NSArray<NSNumber *> *)favorites;
- (int64_t)openerAfterClosing:(int64_t)tab enabled:(BOOL)enabled NS_SWIFT_NAME(opener(afterClosing:enabled:));
@property(nonatomic, readonly) NSArray<NSNumber *> *order;
@property(nonatomic, readonly) uint64_t arrangementVersion;
- (SummitTabLayout *)arrangementSnapshot;
- (void)restoreArrangement:(SummitTabLayout *)snapshot;
@property(nonatomic, readonly) NSString *undoName;
@property(nonatomic, readonly) NSString *redoName;
- (void)noteChange:(NSString *)name;
@property(nonatomic, copy) NSDictionary<NSNumber *, SummitTabAttributes *> *tabAttributes;
- (NSDictionary<NSNumber *, SummitTabAttributes *> *)restoreChange:(BOOL)redo;
- (void)leaveSplitForSpace:(int64_t)tab NS_SWIFT_NAME(leaveSplitForSpace(_:));
- (void)clearChanges;
- (BOOL)moveGroup:(SummitGroupMove)move;
- (BOOL)transferGroup:(SummitGroupMove)move tabs:(NSArray<NSNumber *> *)tabs to:(SummitTabLayout *)destination;
- (BOOL)transfer:(NSArray<NSNumber *> *)numbers to:(SummitTabLayout *)destination
    unpin:(NSArray<NSNumber *> *)unpin keepGroups:(BOOL)keepGroups;
@property(nonatomic, readonly) NSArray<NSNumber *> *cycleOrder;
@property(nonatomic, readonly) int64_t cycleCurrent;
- (void)stepCycle:(NSArray<NSNumber *> *)eligible reverse:(BOOL)reverse;
- (int64_t)finishCycle:(NSArray<NSNumber *> *)eligible;
- (void)cancelCycle;
+ (NSArray<NSNumber *> *)duplicateTabs:(NSArray<NSNumber *> *)tabs addresses:(NSArray<NSString *> *)addresses
    fixed:(NSArray<NSNumber *> *)fixed recent:(NSArray<NSNumber *> *)recent;
- (BOOL)tidy:(NSArray<NSNumber *> *)tabs addresses:(NSArray<NSString *> *)addresses
    titles:(NSArray<NSString *> *)titles fixed:(NSArray<NSNumber *> *)fixed;
- (NSArray<SummitTabRow *> *)rows:(NSArray<NSNumber *> *)visible selected:(int64_t)selected;
- (NSArray<SummitTabRow *> *)groups:(NSArray<NSNumber *> *)visible;
- (int64_t)groupOf:(int64_t)tab NS_SWIFT_NAME(groupOf(_:));
- (NSArray<NSNumber *> *)members:(int64_t)group;
- (int64_t)groupTabs:(NSArray<NSNumber *> *)tabs into:(int64_t)group title:(NSString *)title parent:(int64_t)parent;
- (void)ungroup:(int64_t)tab;
- (void)dissolve:(int64_t)group;
- (void)rename:(int64_t)group title:(NSString *)title;
- (void)color:(int64_t)group name:(NSString *)color;
- (void)collapse:(int64_t)group state:(BOOL)state;
- (BOOL)canNest:(int64_t)group inside:(int64_t)parent;
- (void)nest:(int64_t)group inside:(int64_t)parent;
- (void)move:(int64_t)tab relativeTo:(int64_t)other after:(BOOL)after;
- (BOOL)tile:(NSArray<NSNumber *> *)tabs arrangement:(NSString *)arrangement;
- (BOOL)join:(int64_t)tab anchor:(int64_t)anchor edge:(NSString *)edge;
- (void)untile:(int64_t)number all:(BOOL)all;
- (NSArray<NSNumber *> *)tiles:(int64_t)number;
- (int64_t)neighbor:(int64_t)tab previous:(BOOL)previous;
- (int64_t)pane:(int64_t)tab towards:(NSString *)command;
- (BOOL)equalize:(int64_t)tab splitter:(int64_t)splitter size:(CGSize)size;
- (int64_t)follower:(int64_t)tab;
- (void)follow:(int64_t)tab;
- (void)follow:(int64_t)tab withPage:(int64_t)page;
- (NSArray<SummitPane *> *)cells:(int64_t)tab;
- (NSArray<SummitPane *> *)panes:(int64_t)tab size:(CGSize)size;
- (void)resize:(int64_t)tab splitter:(int64_t)splitter position:(CGFloat)position size:(CGSize)size;
@end
NS_ASSUME_NONNULL_END

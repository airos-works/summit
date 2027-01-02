#import "SummitCore.h"
#import "SummitFetch.h"
#include "core/SignedExtensionFolder.h"
#include "core/ExtensionUpdate.h"
#include "core/Address.h"
#include "core/SiteSearch.h"
#include "core/PageTweaks.h"
#include "core/Commands.h"
#include "core/MediaControls.h"
#include "core/SiteDefaults.h"
#include "core/MemorySaver.h"
#include "core/FormResend.h"
#include "core/PullToReload.h"
#include "core/PrintPaper.h"
#include "core/TabHygiene.h"
#include "core/PlaceLinks.h"
#include "core/SpaceLock.h"
#include "core/WindowTabs.h"
#include "core/TabOrganizer.h"
#include "core/SyncPanel.h"
#include "core/SavedDetails.h"
#include "core/SyncVault.h"
#include "ui/PageScripts.h"
#include <TargetConditionals.h>
#include "core/Bangs.h"
#include "core/BookmarkIO.h"
#include "core/BookmarkQueries.h"
#include "core/BrowserImport.h"
#include "core/PasswordReport.h"
#include <fstream>
#include <unistd.h>
#include "core/ContainerRules.h"
#include "core/ContentBlocker.h"
#include "core/FrequentSites.h"
#include "core/ExtensionCatalog.h"
#include <algorithm>
#include "core/LinkPrivacy.h"
#include "core/PageLinks.h"
#include <cmath>
#include "core/PageCapture.h"
#include "core/PageSelection.h"
#include "core/PageLanguage.h"
#if TARGET_OS_OSX
#include <libproc.h>
#include "core/FindReplace.h"
#include "../linux/common/Responsive.h"
#endif
#include "core/ProfileLock.h"
#include "core/LiveFolders.h"
#include "core/OwnConnections.h"
#include "core/Protocol.h"
#include "core/ProfileWriter.h"
#include "core/ContainerHistory.h"
#include "core/Suggest.h"
#include "core/Zoom.h"
#include "core/DownloadPlace.h"
#include "core/DownloadHistory.h"
#include "core/Tor.h"

using namespace summit;

namespace {
std::string Native(NSString *text)
{
    NSData *data = [text dataUsingEncoding:NSUTF8StringEncoding];
    return data.length ? std::string(static_cast<const char *>(data.bytes), data.length) : std::string();
}

NSString *String(const std::string& value)
{
    return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding] ?: @"";
}

std::string Resource(NSString *name)
{
    NSString *file = [NSBundle.mainBundle pathForResource:name ofType:nil];
    return file ? Native([NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil]) : std::string();
}

PageRecord Record(SummitPage *page)
{
    return {WithoutUserInfo(Native(page.address)), Native(page.title)};
}

template<class Pages> NSArray<SummitPage *> *Rows(const Pages& pages)
{
    auto result = [NSMutableArray<SummitPage *> array];
    for (auto& page : pages)
        [result addObject:[[SummitPage alloc] initWithAddress:String(page.url) title:String(page.title)]];
    return result;
}
}

#if TARGET_OS_OSX
@implementation SummitViewport {
    desktop::ResponsiveState _state;
}
+ (NSArray<NSString *> *)devices
{
    auto labels = [NSMutableArray<NSString *> array];
    for (auto& device : desktop::ResponsiveDevices())
        [labels addObject:[NSString stringWithFormat:@"%s (%d × %d)", device.name, device.width, device.height]];
    return labels;
}
+ (NSArray<NSString *> *)agents
{
    auto labels = [NSMutableArray<NSString *> array];
    for (auto& agent : desktop::ResponsiveAgents()) [labels addObject:String(agent.name)];
    return labels;
}
- (instancetype)init
{
    if ((self = [super init])) _state.active = true;
    return self;
}
- (NSInteger)device { return _state.device; }
- (NSInteger)agent
{
    NSInteger index = 0;
    for (auto& agent : desktop::ResponsiveAgents()) {
        if (_state.agent == agent.id) return index;
        ++index;
    }
    return 0;
}
- (NSInteger)width { return _state.width; }
- (NSInteger)height { return _state.height; }
- (NSString *)userAgent
{
    auto agent = desktop::ResponsiveUserAgent(_state);
    return agent ? String(agent) : nil;
}
- (SummitViewport *)choosingDevice:(NSInteger)index
{
    auto devices = desktop::ResponsiveDevices();
    auto next = [SummitViewport new];
    next->_state = _state;
    if (index >= 0 && static_cast<size_t>(index) < devices.size()) {
        next->_state.device = static_cast<int>(index);
        next->_state.width = devices[index].width;
        next->_state.height = devices[index].height;
    } else next->_state.device = -1;
    return next;
}
- (SummitViewport *)choosingAgent:(NSInteger)index
{
    auto agents = desktop::ResponsiveAgents();
    if (index < 0 || static_cast<size_t>(index) >= agents.size()) return self;
    auto next = [SummitViewport new];
    next->_state = _state;
    next->_state.agent = agents[index].id;
    return next;
}
- (SummitViewport *)sized:(int)width height:(int)height
{
    auto next = [SummitViewport new];
    auto state = _state;
    state.width = width;
    state.height = height;
    next->_state = desktop::ResponsiveNormalized(state);
    return next;
}
@end

#endif

@implementation SummitCapture {
    std::vector<CGRect> _rectangles;
}
- (NSInteger)tileCount { return _rectangles.size(); }
- (CGRect)rectangleAtIndex:(NSInteger)index
{
    return index >= 0 && size_t(index) < _rectangles.size() ? _rectangles[index] : CGRectNull;
}
+ (NSString *)metrics { return String(pagecapture::kMetricsScript); }
+ (NSString *)prepare { return String(pagecapture::kPrepareScript); }
+ (NSString *)hideFixed { return String(pagecapture::kHideFixedScript); }
+ (NSString *)restore { return String(pagecapture::kRestoreScript); }
+ (NSString *)startArea { return String(pagecapture::kAreaStartScript); }
+ (NSString *)readArea { return String(pagecapture::kAreaScript); }
+ (NSString *)stopArea { return String(pagecapture::kAreaStopScript); }
+ (NSString *)areaHint { return String(pagecapture::kAreaHint); }
+ (BOOL)picking:(NSString *)result
{
    return pagecapture::ParseArea(Native(result)).state == pagecapture::Area::State::Picking;
}
+ (NSString *)filename:(NSString *)title address:(NSString *)address
{
    auto now = std::time(nullptr);
    std::tm local { };
    localtime_r(&now, &local);
    return String(pagecapture::FileName(Native(title), Native(address), local));
}
- (instancetype)initWithMetrics:(NSString *)text zoom:(double)zoom scale:(double)scale
                           full:(BOOL)full area:(NSString *)area
{
    self = [super init];
    auto metrics = pagecapture::ParseMetrics(Native(text));
    if (!self || !metrics || !(scale >= 1 && scale <= 4) || !(zoom >= .05 && zoom <= 20)) return nil;
    pagecapture::Display display { zoom, scale };
    pagecapture::Limits limits;
#if TARGET_OS_IOS
    limits.pixels = 40'000'000;
#endif
    _question = @"";
    if (full) {
        auto plan = pagecapture::PlanFullPage(*metrics, display, limits);
        if (plan.tiles.empty()) return nil;
        _width = plan.pixelWidth;
        _height = plan.pixelHeight;
        _question = String(pagecapture::Message(plan));
        if (std::lround(metrics->width * zoom * scale) > limits.side)
            _question = @"This page is too wide to capture whole. Capture only the part that fits?";
        for (auto tile : plan.tiles)
            _rectangles.push_back(CGRectMake(tile.x, tile.y, tile.width, tile.height));
    } else {
        auto visible = pagecapture::VisibleTile(*metrics, display);
        auto tile = visible;
        if (area) {
            auto picked = pagecapture::ParseArea(Native(area));
            if (picked.state != pagecapture::Area::State::Taken) return nil;
            tile = pagecapture::AreaTile(picked, *metrics, display);
        }
        auto rect = CGRectIntersection(CGRectMake(0, 0, visible.width, visible.height),
            CGRectMake(tile.x - visible.x, tile.y - visible.y, tile.width, tile.height));
        if (CGRectIsEmpty(rect) || rect.size.width * scale > limits.side || rect.size.height * scale > limits.side) return nil;
        _width = std::lround(rect.size.width * scale);
        _height = std::lround(rect.size.height * scale);
        if (_width * _height > limits.pixels) return nil;
        _rectangles.push_back(rect);
    }
    return self;
}
@end

#if TARGET_OS_OSX
@implementation SummitPageEdit
+ (NSString *)selectionScript:(BOOL)jump
{
    return String(jump ? pageselection::kJumpToSelectionScript : pageselection::kSelectionForFindScript);
}
+ (NSString *)findText:(NSString *)selection { return String(pageselection::FindText(Native(selection))); }
+ (NSString *)script:(SummitEditAction)action find:(NSString *)find replacement:(NSString *)replacement
           matchCase:(BOOL)matchCase wholeWord:(BOOL)wholeWord withoutUndo:(BOOL)withoutUndo
{
    using Action = findreplace::Action;
    constexpr Action actions[] = { Action::Start, Action::Count, Action::Next, Action::Previous, Action::Replace,
        Action::ReplaceAll, Action::UndoAll, Action::End };
    if (action < 0 || action >= NSInteger(std::size(actions))) return @"";
    return String(findreplace::Script(actions[action], { Native(find), Native(replacement),
        bool(matchCase), bool(wholeWord), bool(withoutUndo) }));
}
- (instancetype)initWithResult:(NSString *)json
{
    using Result = findreplace::Result;
    const auto parsed = findreplace::ParseResult(Native(json));
    if (!parsed || !(self = [super init])) return nil;
    _ready = parsed->state == Result::State::Ok;
    _status = String(_ready ? findreplace::CountText(*parsed) : findreplace::Message(*parsed));
    _selection = String(parsed->selection);
    _replaced = parsed->replaced;
    _moreSteps = parsed->next == Result::Then::Continue;
    _askBeforeContinuing = parsed->next == Result::Then::AskWithoutUndo;
    _seconds = parsed->secondsLeft;
    return self;
}
@end
#endif

@implementation SummitHiddenRule {
    std::string _host;
}
- (instancetype)initWithRule:(const HiddenElementRule&)rule host:(const std::string&)host
{
    if ((self = [super init])) {
        _host = host;
        _line = rule.line;
        _rule = String(rule.rule);
        _selectorText = String(rule.selector);
    }
    return self;
}
- (NSString *)removingFrom:(NSString *)filters
{
    const auto text = Native(filters);
    for (auto& rule : HiddenElementRules(text, _host))
        if (rule.line == _line && rule.rule == Native(_rule)) return String(RemoveFilterLine(text, _line));
    return nil;
}
@end

// Snapshots let the panel reject stale changes and undo a reset without
// granting a new or synced script permission to run.
@implementation SummitTweak {
    PageTweak _value;
}
- (instancetype)initWithHost:(NSString *)host value:(const PageTweak&)value
{
    if ((self = [super init])) {
        _host = [host copy];
        _value = value;
    }
    return self;
}
- (const PageTweak&)value { return _value; }
- (NSString *)pattern { return String(PageTweakPatterns(Native(_host))); }
- (BOOL)empty { return _value.Empty(); }
- (BOOL)dark { return _value.dark; }
- (NSString *)font { return String(_value.font); }
- (NSInteger)textSize { return _value.textSize; }
- (BOOL)hideSticky { return _value.hideSticky; }
- (BOOL)allowCopy { return _value.allowCopy; }
- (NSString *)css { return String(_value.css); }
- (NSString *)script { return String(_value.script); }
- (BOOL)runScript { return _value.runScript; }
- (BOOL)runInPrivate { return _value.runInPrivate; }
- (NSString *)style { return String(PageTweakStyleSheet(_value)); }
- (NSString *)stickyScript { return String(PageTweakScripts(_value).own); }
- (NSString *)copyScript { return String(PageTweakScripts(_value).page); }
+ (NSString *)editScript { return String(kPageTweakEditTextScript); }
+ (NSInteger)minimumTextSize { return kMinimumTweakTextSize; }
+ (NSInteger)maximumTextSize { return kMaximumTweakTextSize; }
- (SummitTweak *)reset { return [[SummitTweak alloc] initWithHost:_host value:PageTweak{}]; }
- (SummitTweak *)appearance:(BOOL)dark font:(NSString *)font textSize:(NSInteger)size
    hideSticky:(BOOL)hideSticky allowCopy:(BOOL)allowCopy css:(NSString *)css
{
    auto value = _value;
    value.css = Native(css);
    if (value.css.size() > kMaximumTweakCSS || size < kMinimumTweakTextSize || size > kMaximumTweakTextSize) return nil;
    value.dark = dark;
    value.font = Native(font);
    value.textSize = int(size);
    value.hideSticky = hideSticky;
    value.allowCopy = allowCopy;
    return [[SummitTweak alloc] initWithHost:_host value:SanitizedTweak(std::move(value))];
}
- (SummitTweak *)changingScript:(NSString *)script approved:(BOOL)approved inPrivate:(BOOL)inPrivate
{
    auto value = _value;
    value.script = Native(script);
    if (!ValidTweakScript(value.script)) return nil;
    value.runScript = approved;
    value.runInPrivate = inPrivate;
    return [[SummitTweak alloc] initWithHost:_host value:SanitizedTweak(std::move(value))];
}
- (NSString *)program:(BOOL)hidden restricted:(BOOL)restricted
{
    return String(TweakProgram(_value, Native(_host), hidden, restricted));
}
- (NSArray<SummitHiddenRule *> *)hiddenRules:(NSString *)filters
{
    auto result = [NSMutableArray<SummitHiddenRule *> array];
    auto host = Native(_host);
    for (const auto& rule : HiddenElementRules(Native(filters), host))
        [result addObject:[[SummitHiddenRule alloc] initWithRule:rule host:host]];
    return result;
}
+ (NSString *)countsScript:(NSArray<SummitHiddenRule *> *)rules
{
    std::vector<std::string> selectors;
    for (SummitHiddenRule *item in rules) selectors.push_back(Native(item.selectorText));
    return String(HiddenElementCountScript(selectors));
}
@end

@implementation SummitEngine {
    CustomEngine _engine;
}
- (instancetype)initWithEngine:(const CustomEngine&)engine
{
    if ((self = [super init])) _engine = engine;
    return self;
}
- (NSString *)identifier { return String(_engine.id); }
- (NSString *)name { return String(_engine.name); }
- (NSString *)keyword { return String(_engine.keyword); }
- (NSString *)address { return String(_engine.address); }
- (NSString *)suggestions { return String(_engine.suggestions); }
- (BOOL)matches:(const CustomEngines&)engines
{
    auto it = engines.find(_engine.id);
    return it != engines.end() && it->second == _engine;
}
+ (NSString *)linksScript { return String(kOpenSearchLinksScript); }
+ (NSUInteger)descriptionLimit { return kMaxOpenSearchBytes; }
+ (NSString *)firstLink:(NSString *)json page:(NSString *)page
{
    auto links = ParseOpenSearchLinks(Native(json), Native(page));
    return links.empty() ? nil : String(links.front().url);
}
+ (SummitEngine *)fromXML:(NSString *)xml
{
    std::string error;
    auto engine = ParseOpenSearch(Native(xml), error);
    return engine ? [[self alloc] initWithEngine:*engine] : nil;
}
@end

@implementation SummitSiteSearch {
    SiteSearchMode _site;
}
- (instancetype)initWithText:(NSString *)text hidden:(BOOL)hidden profile:(const Profile&)profile
{
    if (!(self = [super init])) return nil;
    if (!_site.Enter(Native(text), hidden, [&](auto word) { return profile.bookmarks.ResolveKeyword(word).has_value(); }))
        return nil;
    return self;
}
- (NSString *)label { return String(_site.Label()); }
- (NSString *)host { return String(_site.Host()); }
- (NSString *)typed { return String(_site.Typed()); }
- (NSString *)destination:(NSString *)query { return String(_site.URL(Native(query))); }
@end

@implementation SummitCommand
@end

@implementation SummitResend
- (instancetype)initWithAddress:(NSString *)address start:(SummitLoadStart)start
    visible:(BOOL)visible busy:(BOOL)busy refused:(BOOL)refused
{
    const auto source = start == SummitLoadStartPerson ? LoadStart::Person
        : start == SummitLoadStartAutomatic ? LoadStart::Summit : LoadStart::Page;
    const auto action = BeforeFormIsSentAgain({ source, bool(visible), bool(busy), bool(refused) });
    if (action == FormResend::Refuse) return nil;
    if ((self = [super init])) {
        _showTab = action == FormResend::ShowTabAndAsk;
        const auto words = AskToSendFormAgain(Native(address));
        _title = String(words.title);
        _message = String(words.text);
        _confirm = String(words.confirm);
        _cancel = String(words.cancel);
    }
    return self;
}
@end

@implementation SummitSidebarPaint {
    int _angle;
}
- (instancetype)initWithTheme:(const SpaceTheme&)theme dark:(BOOL)dark accent:(uint32_t)accent
{
    if (!(self = [super init])) return nil;
    _angle = theme.angle;
    uint32_t ink = dark ? 0xffffff : 0;
    ThemeSurface surface { dark ? 0x242426u : 0xf4f4f6u, {
        { ink }, { ink, 1, accent, 0.20 }, { ink, 1, ink, 0.13 },
        { ink, 0.67 }, { ink, 0.67, accent, 0.10 }, { ink, 0.67, ink, 0.05 }
    } };
    for (auto& text : surface.texts) text.alpha = ReadableFade(text, surface.background);
    const auto paint = PaintTheme(theme, surface);
    auto values = [NSMutableArray<NSNumber *> array];
    for (auto color : paint.stops) [values addObject:@(color)];
    _stops = values;
    _secondary = *std::max_element(paint.alphas.begin() + 3, paint.alphas.end());
    _grain = paint.grain;
    _lowered = paint.lowered;
    return self;
}
+ (NSData *)grainTile
{
    const auto& tile = GrainTile();
    return [NSData dataWithBytes:tile.data() length:tile.size()];
}
+ (NSInteger)grainSize { return kGrainSize; }
- (NSArray<NSNumber *> *)lineInSize:(CGSize)size
{
    auto line = ThemeLine(_angle, size.width, size.height);
    return @[@(line[0]), @(line[1]), @(line[2]), @(line[3])];
}
@end

@implementation SummitSpaceTheme {
    SpaceTheme _value;
}
- (instancetype)initWithTheme:(const SpaceTheme&)theme
{
    if (!(self = [super init])) return nil;
    _value = CleanTheme(theme);
    _angle = _value.angle;
    _strength = _value.strength;
    _grain = _value.grain;
    auto values = [NSMutableArray<NSNumber *> array];
    for (auto color : _value.colors) [values addObject:@(color)];
    _colors = values;
    return self;
}
- (instancetype)initWithColors:(NSArray<NSNumber *> *)colors angle:(NSInteger)angle
    strength:(NSInteger)strength grain:(NSInteger)grain
{
    SpaceTheme theme;
    for (NSNumber *value in colors) theme.colors.push_back(value.unsignedIntValue);
    theme.angle = int(angle);
    theme.strength = int(strength);
    theme.grain = int(grain);
    return [self initWithTheme:theme];
}
- (const SpaceTheme&)value { return _value; }
- (SummitSidebarPaint *)paintDark:(BOOL)dark accent:(uint32_t)accent
{
    return [[SummitSidebarPaint alloc] initWithTheme:_value dark:dark accent:accent];
}
@end

@implementation SummitSpace
- (instancetype)initWithEntry:(const SpaceEntry&)entry
{
    if ((self = [super init])) {
        _identifier = String(entry.id);
        _name = String(entry.space.name);
        _icon = String(entry.space.icon);
        _mark = String(SpaceMark(entry.space));
        _color = String(entry.space.color);
        _rgb = FindGroupColor(entry.space.color).rgb;
        if (entry.space.theme) _theme = [[SummitSpaceTheme alloc] initWithTheme:*entry.space.theme];
        _container = entry.container;
    }
    return self;
}
@end

@implementation SummitBookmark
- (instancetype)initWithNode:(const BookmarkNode&)node parent:(int64_t)parent position:(NSInteger)position
{
    if (!(self = [super init])) return nil;
    _number = node.id;
    _parent = parent;
    _position = position;
    _title = String(node.title);
    _address = String(node.url);
    _folder = node.folder;
    _separator = node.separator;
    _smart = IsBookmarkQueryURL(node.url);
    _web = !node.folder && !node.separator && !SyncAuthorizationURL(node.url) && !WebActionURL(node.url).empty();
    _tags = String(BookmarkTagsText(node.metadata.tags));
    _keywords = String(BookmarkKeywordsText(node.metadata.keywords));
    _notes = String(node.metadata.description);
    auto children = [NSMutableArray<SummitBookmark *> arrayWithCapacity:node.children.size()];
    for (const auto& child : node.children)
        [children addObject:[[SummitBookmark alloc] initWithNode:child parent:node.id position:children.count]];
    _children = [children copy];
    return self;
}
@end

@implementation SummitOpenTabs {
    std::vector<LoadedTab> _items;
}
- (void)addAddress:(NSString *)address container:(uint32_t)container local:(BOOL)local lastUsed:(int64_t)lastUsed
{
    _items.push_back({ int64_t(_items.size() + 1), Native(address), container, bool(local), lastUsed });
}
- (NSInteger)findAddress:(NSString *)address container:(uint32_t)container scope:(NSString *)scope
{
    return FindOpenTab(_items, Native(address), container, ParseSwitchToOpen(Native(scope)));
}
@end

@implementation SummitPage
+ (NSString *)cleanTabName:(NSString *)text { return String(CleanTabName(Native(text))); }
+ (NSString *)cleanTabIcon:(NSString *)text { return String(CleanTabIcon(Native(text))); }
- (instancetype)initWithAddress:(NSString *)address title:(NSString *)title
{
    if ((self = [super init])) {
        _tabName = @"";
        _tabIcon = @"";
        _address = [address copy];
        _space = @"";
        _pinID = @"";
        _title = String(DisplayText(Native(title), 256));
    }
    return self;
}
@end

static std::string ContainerLabel(const std::vector<SpaceEntry>& spaces, uint32_t number)
{
    if (number)
        for (const auto& entry : spaces)
            if (entry.container == number) return entry.space.name;
    return {};
}

#if TARGET_OS_OSX
@implementation SummitPinLabel
- (instancetype)initWithPin:(const Pin&)pin title:(NSString *)title showUnread:(BOOL)enabled
{
    if (!(self = [super init])) return nil;
    auto parsed = enabled ? ParseUnreadTitle(Native(title)) : UnreadTitle { 0, Native(title) };
    _title = String(pin.title.empty() ? parsed.title : pin.title);
    _count = parsed.count;
    _badge = String(UnreadBadgeText(parsed.count));
    return self;
}
@end
#endif

@implementation SummitPin
- (instancetype)initWithRow:(const PlacedPin&)row spaces:(const std::vector<SpaceEntry>&)spaces
{
    if (!(self = [super init])) return nil;
    const auto& pin = row.pin;
    _page = [[SummitPage alloc] initWithAddress:String(pin.url) title:String(PinLabel(pin))];
    _customName = String(pin.title);
    _page.pinID = String(row.id);
    _favorite = row.space == kFavorites;
    _page.space = _favorite ? @"" : String(row.space);
    _parent = String(row.parent);
    _depth = row.depth;
    _folder = pin.folder;
    // Never open a pin from another device in a different cookie jar.
    if (!pin.container.empty()) {
        for (const auto& entry : spaces) {
            if (!entry.container || entry.space.name != pin.container) continue;
            if (_page.container) return self; // Ambiguous name.
            _page.container = entry.container;
        }
        if (!_page.container) return self;
    }
    _available = !pin.folder && PinTravels(pin) && !SyncAuthorizationURL(pin.url) && !WebActionURL(pin.url).empty();
    return self;
}
@end

static bool ReadingFolder(NSURL *folder)
{
    if (!folder) return false;
    auto attributes = [NSFileManager.defaultManager attributesOfItemAtPath:folder.path error:nil];
    return [attributes.fileType isEqual:NSFileTypeDirectory];
}

// The PDF is produced by WKWebView, never fetched as a document from the
// network. Stage bytes off the profile thread, then rename on the profile
// thread only after checking the original item still owns the destination.
@implementation SummitOfflineCapture {
    NSURL *_temporary;
}
- (instancetype)initWithID:(NSString *)identifier address:(NSString *)address folder:(NSURL *)folder
{
    if (!(self = [super init])) return nil;
    _identifier = [identifier copy];
    _address = [address copy];
    _temporary = [folder URLByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingString:@".tmp"]];
    return self;
}
- (BOOL)stage:(NSData *)pdf
{
    if (!pdf.length || pdf.length > 32 * 1024 * 1024) return NO;
    auto manager = NSFileManager.defaultManager;
    auto folder = _temporary.URLByDeletingLastPathComponent;
    if (![manager createDirectoryAtURL:folder withIntermediateDirectories:YES
        attributes:@{NSFilePosixPermissions: @0700} error:nil]) return NO;
    if (!ReadingFolder(folder)) return NO;
    return [pdf writeToURL:_temporary options:NSDataWritingWithoutOverwriting error:nil];
}
- (BOOL)publish:(NSURL *)destination
{
    if (!ReadingFolder(destination.URLByDeletingLastPathComponent)) return NO;
    if (rename(_temporary.fileSystemRepresentation, destination.fileSystemRepresentation)) return NO;
    _temporary = nil;
    return YES;
}
- (void)dealloc
{
    if (ReadingFolder(_temporary.URLByDeletingLastPathComponent)) unlink(_temporary.fileSystemRepresentation);
}
@end

@interface SummitTabLayout (Session)
- (WindowTabs&)model;
@end

@implementation SummitWindow
- (instancetype)initWithTabs:(NSArray<SummitPage *> *)tabs selected:(NSUInteger)selected
{
    auto ids = [NSMutableArray<NSNumber *> array];
    for (NSUInteger i = 0; i < tabs.count; ++i) [ids addObject:@([SummitTabLayout nextID])];
    return [self initWithTabs:tabs selected:selected numbers:ids layout:[SummitTabLayout new]];
}
- (instancetype)initWithTabs:(NSArray<SummitPage *> *)tabs selected:(NSUInteger)selected
    numbers:(NSArray<NSNumber *> *)numbers layout:(SummitTabLayout *)layout
{
    if ((self = [super init])) {
        _tabs = [tabs copy];
        _layout = layout;
        _numbers = [numbers copy];
        _selected = selected;
    }
    return self;
}
@end

@implementation SummitExtension {
    std::unique_ptr<StagedExtensionPackage> _staged;
    std::filesystem::path _root;
    InstalledExtension _entry;
    std::string _replacing;
}

static void ExtensionError(NSError **error, const std::string& message)
{
    if (error) *error = [NSError errorWithDomain:@"works.airos.summit.extensions" code:1
        userInfo:@{ NSLocalizedDescriptionKey: String(message) }];
}

+ (NSString *)digest:(NSURL *)folder error:(NSError **)error
{
    try { return String(ExtensionCatalog::UnpackedFingerprint(folder.fileSystemRepresentation)); }
    catch (const std::exception& exception) { ExtensionError(error, exception.what()); return nil; }
}

+ (BOOL)isStorePage:(NSString *)address
{
    return ParseExtensionStoreURL(Native(address)).has_value();
}

static NSData *StoreDownload(const std::string& url, NSUInteger limit, NSFileHandle *file)
{
    auto address = [NSURL URLWithString:String(url)];
    if (!address) throw std::runtime_error("Invalid store address.");
    auto download = [SummitFetch fetch:[NSURLRequest requestWithURL:address] limit:limit file:file stopping:nil];
    if (download.failure) throw std::runtime_error(Native(download.failure));
    if (download.response.statusCode != 200) throw std::runtime_error("The store did not return an available extension.");
    return download.bytes;
}

+ (instancetype)reviewStore:(NSString *)address root:(NSURL *)folder replacing:(SummitExtension *)previous error:(NSError **)error
{
    auto temporary = [[NSURL fileURLWithPath:NSTemporaryDirectory()] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    try {
        const auto prior = previous ? &previous->_entry : nullptr;
        auto request = ParseExtensionStoreURL(Native(address));
        if (prior) {
            if (prior->source != "chrome" && prior->source != "firefox")
                throw std::runtime_error("This extension has no store updates.");
            const bool chrome = prior->source == "chrome";
            request = ExtensionStoreItem { chrome ? ExtensionStoreItem::Store::Chrome : ExtensionStoreItem::Store::Firefox,
                prior->identifier, chrome ? ChromePackageURL(prior->identifier) : FirefoxAddonURL(prior->identifier) };
        }
        if (!request) throw std::runtime_error("Use a Chrome Web Store or Firefox Add-ons extension page.");
        const bool chrome = request->store == ExtensionStoreItem::Store::Chrome;
        std::optional<FirefoxStoreFile> metadata;
        if (!chrome) {
            auto data = StoreDownload(request->requestURL, 2 * 1024 * 1024, nil);
            metadata = ParseFirefoxStoreFile({static_cast<const char *>(data.bytes), data.length});
            if (prior && prior->identifier != metadata->identifier)
                throw std::runtime_error("Mozilla returned another extension.");
        }
        auto manager = NSFileManager.defaultManager;
        if (![manager createDirectoryAtURL:temporary withIntermediateDirectories:NO attributes:nil error:error]) return nil;
        struct Cleanup {
            NSURL *url;
            ~Cleanup() { [NSFileManager.defaultManager removeItemAtURL:url error:nil]; }
        } cleanup { temporary };
        auto archive = [temporary URLByAppendingPathComponent:chrome ? @"package.crx" : @"package.xpi"];
        if (![NSData.data writeToURL:archive options:NSDataWritingWithoutOverwriting error:error]) return nil;
        auto file = [NSFileHandle fileHandleForWritingToURL:archive error:error];
        if (!file) return nil;
        StoreDownload(chrome ? request->requestURL : metadata->url, chrome ? 128 * 1024 * 1024 : metadata->size, file);
        if (![file closeAndReturnError:error]) return nil;
        auto item = [SummitExtension new];
        item->_root = folder.fileSystemRepresentation;
        auto result = StageSignedExtension(item->_root, archive.fileSystemRepresentation, chrome ? "chrome" : "firefox",
            chrome ? request->identifier : metadata->identifier, prior, chrome ? nullptr : &*metadata);
        item->_staged = std::move(result.folder);
        item->_entry = std::move(result.entry);
        if (prior) item->_replacing = prior->package;
        return item;
    } catch (const std::exception& exception) { ExtensionError(error, exception.what()); return nil; }
}

+ (instancetype)stage:(NSURL *)source root:(NSURL *)folder error:(NSError **)error
{
    auto item = [SummitExtension new];
    item->_root = folder.fileSystemRepresentation;
    std::string message;
    std::error_code statusError;
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(source.fileSystemRepresentation, statusError))) {
        try {
            auto result = StageSignedExtension(item->_root, source.fileSystemRepresentation, "", "");
            item->_staged = std::move(result.folder);
            item->_entry = std::move(result.entry);
            return item;
        } catch (const std::exception& exception) { ExtensionError(error, exception.what()); return nil; }
    }
    item->_staged = ExtensionCatalog(item->_root).Stage(source.fileSystemRepresentation, message);
    if (!item->_staged) { ExtensionError(error, message); return nil; }
    item->_entry.identifier = Native(NSUUID.UUID.UUIDString.lowercaseString);
    item->_entry.unpacked = true;
    return item;
}

+ (NSArray<SummitExtension *> *)installed:(NSURL *)folder error:(NSError **)error
{
    std::vector<InstalledExtension> entries;
    std::string message;
    if (!ExtensionCatalog(folder.fileSystemRepresentation).Load(entries, message)) {
        ExtensionError(error, message);
        return nil;
    }
    auto items = [NSMutableArray<SummitExtension *> array];
    for (auto& entry : entries) {
        auto item = [SummitExtension new];
        item->_root = folder.fileSystemRepresentation;
        item->_entry = std::move(entry);
        [items addObject:item];
    }
    return items;
}

- (NSString *)identifier { return String(_entry.identifier); }
- (NSString *)name { return String(_entry.name); }
- (NSString *)source { return String(_entry.source); }
- (NSString *)version { return String(_entry.version); }
- (BOOL)updating { return !_replacing.empty(); }
- (NSString *)fingerprint { return String(_entry.fingerprint); }
- (BOOL)enabled { return _entry.enabled; }
- (BOOL)blocked { return !_entry.blockReason.empty() || !_entry.unpacked; }
- (NSURL *)folder
{
    auto path = _staged ? _staged->Path() : ExtensionCatalog(_root).PackagePath(_entry);
    return [NSURL fileURLWithFileSystemRepresentation:path.c_str() isDirectory:YES relativeToURL:nil];
}

- (BOOL)install:(NSString *)name version:(NSString *)version fingerprint:(NSString *)digest
    permissions:(NSArray<NSString *> *)permissions sites:(NSArray<NSString *> *)sites error:(NSError **)error
{
    if (!_staged) { ExtensionError(error, "Select an extension first."); return NO; }
    if (!_entry.source.empty() && (_entry.version != Native(version) || _entry.fingerprint != Native(digest))) {
        ExtensionError(error, "The signed package changed during review.");
        return NO;
    }
    _entry.name = Native(name);
    _entry.version = Native(version);
    _entry.fingerprint = Native(digest);
    _entry.autoUpdate = false;
    _entry.permissions.clear();
    _entry.origins.clear();
    for (NSString *value in permissions) _entry.permissions.push_back(Native(value));
    for (NSString *value in sites) _entry.origins.push_back(Native(value));
    std::string message;
    ExtensionCatalog catalog(_root);
    if (_replacing.empty()) {
        if (!catalog.Install(*_staged, _entry, message)) { ExtensionError(error, message); return NO; }
    } else {
        std::vector<InstalledExtension> entries;
        if (!catalog.Load(entries, message)) { ExtensionError(error, message); return NO; }
        if (std::none_of(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.identifier == _entry.identifier && entry.package == _replacing && entry.enabled == _entry.enabled;
        })) {
            ExtensionError(error, "The installed extension changed during review.");
            return NO;
        }
        if (!catalog.Replace(*_staged, _entry, message)) { ExtensionError(error, message); return NO; }
        catalog.RemovePackage(_replacing, message);
        _replacing.clear();
    }
    _entry.package = _staged->Path().parent_path().filename().string();
    _staged.reset();
    return YES;
}

- (BOOL)approved:(NSArray<NSString *> *)permissions sites:(NSArray<NSString *> *)sites
{
    for (NSString *value in permissions)
        if (std::find(_entry.permissions.begin(), _entry.permissions.end(), Native(value)) == _entry.permissions.end()) return NO;
    for (NSString *value in sites)
        if (std::find(_entry.origins.begin(), _entry.origins.end(), Native(value)) == _entry.origins.end()) return NO;
    return YES;
}

- (BOOL)enable:(BOOL)enabled error:(NSError **)error
{
    std::string message;
    if (!ExtensionCatalog(_root).SetEnabled(_entry.identifier, enabled, message)) {
        ExtensionError(error, message);
        return NO;
    }
    _entry.enabled = enabled;
    return YES;
}

- (BOOL)removeWithError:(NSError **)error
{
    ExtensionCatalog catalog(_root);
    std::string message;
    if (!catalog.Forget(_entry.identifier, message) || !catalog.RemovePackage(_entry.package, message)) {
        ExtensionError(error, message);
        return NO;
    }
    return YES;
}
@end

namespace cloud = summit::sync;

@implementation SummitAccount
- (instancetype)initWithOrigin:(NSString *)origin user:(NSString *)user
{
    if (!(self = [super init])) return nil;
    _origin = [origin copy];
    _user = [user copy];
    return self;
}
@end

@implementation SummitFieldOffer {
    cloud::DetailOffer _offer;
    std::shared_ptr<cloud::LocalSignIns> _store;
}
- (instancetype)initWithOffer:(cloud::DetailOffer)offer store:(std::shared_ptr<cloud::LocalSignIns>)store
{
    if (!(self = [super init])) return nil;
    _offer = std::move(offer);
    _store = std::move(store);
    _origin = String(_offer.origin);
    _summary = String(_offer.summary);
    _saving = _offer.Saving();
    _password = _offer.OfPassword();
    return self;
}
- (cloud::DetailOffer&)data { return _offer; }
- (void)dealloc { cloud::Erase(_offer.login.password); }

// The credential file and Keychain may block. Swift calls these two methods
// off the main thread while the native chooser owns this one offer.
- (BOOL)prepare
{
    if (_offer.SignIn() && !cloud::PopulateSignIns(_offer, *_store)) return NO;
    _updating = _offer.update;
    NSMutableArray *choices = [NSMutableArray array];
    for (const auto& entry : _offer.entries)
        [choices addObject:entry.label.empty() ? @"Account without a username" : String(entry.label)];
    _choices = choices;
    return YES;
}
- (NSString *)answer:(NSUInteger)choice
{
    if (_offer.kind == cloud::DetailOffer::SavePassword)
        return _store->Save(_offer.login) ? @"" : nil;
    auto result = cloud::FillDetail(_offer, choice, *_store);
    NSString *value = result.empty() ? nil : String(result);
    cloud::Erase(result);
    return value;
}
@end

@implementation SummitSyncField
- (instancetype)initWithRow:(const cloud::Row&)row
{
    if (!(self = [super init])) return nil;
    using Kind = cloud::RowKind;
    switch (row.kind) {
        case Kind::Heading: _kind = @"heading"; break;
        case Kind::Note: _kind = @"note"; break;
        case Kind::Problem: _kind = @"problem"; break;
        case Kind::Provider: _kind = @"provider"; break;
        case Kind::Interval: _kind = @"interval"; break;
        case Kind::Text: _kind = @"text"; break;
        case Kind::Password: _kind = @"password"; break;
        case Kind::Choice: _kind = @"choice"; break;
        case Kind::Primary: _kind = @"primary"; break;
        case Kind::Button: _kind = @"button"; break;
    }
    _identifier = String(row.id);
    _label = String(row.label);
    _value = String(row.value);
    auto options = [NSMutableArray<NSString *> array];
    auto labels = [NSMutableArray<NSString *> array];
    for (const auto& option : row.options) {
        [options addObject:String(option.id)];
        [labels addObject:String(option.label)];
    }
    _options = options;
    _labels = labels;
    return self;
}
@end

@implementation SummitSyncDevice
- (instancetype)initWithDevice:(const cloud::DeviceTabs&)device
{
    if (!(self = [super init])) return nil;
    _identifier = String(device.id);
    _name = String(device.name);
    _detail = String(cloud::DeviceDetail(device, time(nullptr)));
    _tabs = Rows(device.tabs);
    return self;
}
@end

static cloud::ReadField Fields(NSDictionary<NSString *, NSString *> *values)
{
    return [values](const std::string& name) { return Native(values[String(name)] ?: @""); };
}

@implementation SummitSyncPanel {
    SummitCore *_owner;
    std::unique_ptr<cloud::Panel> _panel;
}
- (instancetype)initWithOwner:(SummitCore *)owner service:(cloud::Service *)service
{
    if ((self = [super init])) {
        _owner = owner;
        _panel = std::make_unique<cloud::Panel>(service);
    }
    return self;
}
- (NSArray<SummitSyncField *> *)refresh
{
    if (!_panel->Refresh()) return nil;
    auto result = [NSMutableArray<SummitSyncField *> array];
    for (const auto& row : _panel->Rows())
        [result addObject:[[SummitSyncField alloc] initWithRow:row]];
    return result;
}
- (BOOL)changesCategories:(NSDictionary<NSString *, NSString *> *)values
{
    return _panel->ChangesCategories(Fields(values));
}
- (BOOL)needsVerification:(NSString *)action values:(NSDictionary<NSString *, NSString *> *)values
{
    return _panel->NeedsVerification(Native(action), Fields(values));
}
- (void)press:(NSString *)action values:(NSDictionary<NSString *, NSString *> *)values
{
    _panel->Press(Native(action), Fields(values));
}
@end

@implementation SummitMemoryTab
@end

static memory::Budget DeviceBudget(const Profile& profile)
{
    const auto mode = memory::ParseMode(profile.memorySaver);
    const auto ram = NSProcessInfo.processInfo.physicalMemory;
#if TARGET_OS_OSX
    return memory::BudgetFor(mode, ram);
#else
    return memory::PhoneBudgetFor(mode, ram);
#endif
}

@implementation SummitLiveFolder {
    live::Folder _folder;
}
- (instancetype)initWithValue:(const live::Folder&)folder
{
    if ((self = [super init])) _folder = folder;
    return self;
}
- (instancetype)initWithOriginal:(SummitLiveFolder *)original name:(NSString *)name
    gitLab:(BOOL)gitLab host:(NSString *)host issues:(BOOL)issues filter:(SummitLiveFilter)filter
    query:(NSString *)query space:(NSString *)space
{
    live::Folder folder;
    folder.id = original ? original->_folder.id : Native([NSUUID.UUID.UUIDString stringByReplacingOccurrencesOfString:@"-" withString:@""]);
    folder.name = Native(name);
    folder.service = gitLab ? live::Service::GitLab : live::Service::GitHub;
    folder.host = Native(host);
    folder.kind = issues ? live::Kind::Issues : live::Kind::Pulls;
    folder.list = static_cast<live::List>(filter);
    folder.query = Native(query);
    folder.space = Native(space);
    folder.collapsed = original && original.collapsed;
    return [self initWithValue:live::Cleaned(std::move(folder))];
}
- (const live::Folder&)value { return _folder; }
- (NSString *)identifier { return String(_folder.id); }
- (NSString *)name { return String(_folder.name); }
- (NSString *)title { return _folder.name.empty() ? String(live::DefaultName(_folder)) : self.name; }
- (NSString *)host { return String(_folder.host); }
- (NSString *)query { return String(_folder.query); }
- (NSString *)space { return String(_folder.space); }
- (NSString *)problem { return String(live::Problem(_folder)); }
- (NSString *)requestAddress { return self.problem.length ? @"" : String(live::RequestURL(_folder)); }
- (NSString *)pageAddress { return self.problem.length ? @"" : String(live::PageURL(_folder)); }
- (BOOL)gitLab { return _folder.service == live::Service::GitLab; }
- (BOOL)issues { return _folder.kind == live::Kind::Issues; }
- (BOOL)collapsed { return _folder.collapsed; }
- (SummitLiveFilter)filter { return static_cast<SummitLiveFilter>(_folder.list); }
- (BOOL)matchesSpace:(NSString *)space
{
    return _folder.space.empty() || _folder.space == (space.length ? Native(space) : kDefaultSpaceID);
}
- (BOOL)sameListing:(SummitLiveFolder *)other
{
    return other && _folder.id == other->_folder.id && _folder.space == other->_folder.space
        && _folder.list == other->_folder.list && live::RequestURL(_folder) == live::RequestURL(other->_folder);
}
@end

@implementation SummitLiveItem
- (instancetype)initWithRow:(const live::Row&)row
{
    if ((self = [super init])) {
        _address = String(row.url);
        _title = String(row.title);
        _place = String(row.place);
        _author = String(row.author);
        _state = String(live::StateName(row.state));
        _comments = row.comments;
    }
    return self;
}
@end

@implementation SummitLiveList {
    live::State _state;
}
- (instancetype)initWithFolder:(SummitLiveFolder *)folder
{
    if ((self = [super init])) {
        _folder = folder;
        _items = @[];
    }
    return self;
}
- (NSString *)message { return String(live::Message([_folder value], _state)); }
- (NSUInteger)more { return _state.more; }
- (BOOL)due:(int64_t)now visible:(BOOL)visible manual:(BOOL)manual
{
    return live::Due(_state, visible, now, manual);
}
- (SummitLiveList *)reading:(NSInteger)status data:(NSData *)data at:(int64_t)now
{
    auto next = [[SummitLiveList alloc] initWithFolder:_folder];
    next->_state = _state;
    if (status == 0) live::Failed(next->_state, now);
    else live::Read([_folder value], next->_state, int(status), {static_cast<const char *>(data.bytes), data.length}, now);
    auto items = [NSMutableArray array];
    for (const auto& row : next->_state.rows) [items addObject:[[SummitLiveItem alloc] initWithRow:row]];
    next->_items = [items copy];
    return next;
}
@end

@implementation SummitCore {
    Profile _profile;
    memory::Pressure _pressure;
    NSArray<SummitBookmark *> *_bookmarkRoots;
    std::optional<Bookmarks> _beforeDeletion;
    ProfileLock _lock;
    ProfileWriter _writer;
    NSMapTable<NSString *, SummitOfflineCapture *> *_captures;
    NSURL *_copies;
    std::filesystem::path _path;
    linkprivacy::Rules _rules;
    BOOL _writable;
    std::unique_ptr<FormHistory> _forms;
    std::unique_ptr<ContainerHistories> _histories;
    std::shared_ptr<cloud::LocalSignIns> _signIns;
    std::vector<std::pair<uint32_t, cloud::SyncedTab>> _syncTabs;
    std::unique_ptr<cloud::Service> _sync;
}

- (instancetype)initWithFolder:(NSURL *)folder
{
    if (!(self = [super init])) return nil;
    std::filesystem::path directory(folder.fileSystemRepresentation);
    _path = directory / "profile.json";
    NSError *error;
    int64_t holder = 0;
    std::string message;
    if (![NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:&error])
        _warning = error.localizedDescription;
    else if (_lock.Take(directory, NSProcessInfo.processInfo.processIdentifier, holder, message) != ProfileLock::Result::Taken)
        _warning = @"Summit could not lock this profile. Changes will not be saved.";
    else {
        auto loaded = Profile::LoadOrRestore(_path);
        _profile = std::move(loaded.profile);
        _writable = loaded.writable;
        auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
        LoadPins(_profile, [&](uint32_t number) { return ContainerLabel(spaces, number); });
        if (_writable) {
            _feeds = [[SummitFeeds alloc] initWithFolder:[folder URLByAppendingPathComponent:@"Feeds"]];
            _copies = [folder URLByAppendingPathComponent:@"OfflinePages" isDirectory:YES];
            _captures = [NSMapTable strongToWeakObjectsMapTable];
            _extensionDirectory = [folder URLByAppendingPathComponent:@"Extensions" isDirectory:YES];
            _filterDirectory = [folder URLByAppendingPathComponent:@"ContentBlocker" isDirectory:YES];
        }
        _warning = String(loaded.error);
    }
    std::vector<uint32_t> permanent;
    for (SummitSpace *owner in self.containers) permanent.push_back(owner.container);
    _histories = std::make_unique<ContainerHistories>(directory / "Containers", permanent, _writable);
    if (_writable) _forms = std::make_unique<FormHistory>(directory / "form-history.json", true);
    bangs::SetListLoader([] { return Resource(@"bangs.tsv"); });
    _profile.ApplySearchSettings();
    _rules.AddQueryFilter(Resource(@"query-filter.json"));
    _rules.AddQueryFilter(Resource(@"summit-query-filter.json"));
    _rules.AddCleanURLs(Resource(@"clean-urls.json"));
    _rules.AddDebounce(Resource(@"debounce.json"));
    return self;
}

- (NSURL *)downloadIndex
{
    return [NSURL fileURLWithFileSystemRepresentation:(_path.parent_path() / "downloads.json").c_str()
        isDirectory:NO relativeToURL:nil];
}

- (std::vector<DownloadRecord>)downloadRecords
{
    if (!_writable) return {};
    NSData *data = [NSData dataWithContentsOfURL:self.downloadIndex options:NSDataReadingMappedIfSafe error:nil];
    if (!data.length || data.length > 16 * 1024 * 1024) return {};
    return DecodeDownloads(std::string(static_cast<const char *>(data.bytes), data.length));
}

- (NSArray<NSString *> *)downloadNames
{
    NSMutableArray *names = [NSMutableArray array];
    for (const auto& record : [self downloadRecords]) {
        // App containers move across iOS updates. Only reuse the leaf name
        // inside Summit's current Downloads folder, never a path from disk.
        if (record.state != DownloadStatus::State::Succeeded || record.filename.empty()
            || record.filename[0] == '.' || record.filename.find_first_of("/\\:") != std::string::npos) continue;
        [names addObject:String(record.filename)];
    }
    return names;
}

- (BOOL)recordDownload:(NSURL *)file privateMode:(BOOL)hidden
{
    if (hidden || !_writable || !file.isFileURL) return NO;
    auto records = [self downloadRecords];
    DownloadRecord entry;
    entry.state = DownloadStatus::State::Succeeded;
    entry.path = file.fileSystemRepresentation;
    entry.filename = Native(file.lastPathComponent);
    entry.finished = static_cast<int64_t>(NSDate.date.timeIntervalSince1970);
    entry.received = [NSFileManager.defaultManager attributesOfItemAtPath:file.path error:nil].fileSize;
    std::erase_if(records, [&](const auto& old) { return old.filename == entry.filename; });
    records.insert(records.begin(), std::move(entry));
    if (records.size() > 500) records.resize(500);
    return [String(EncodeDownloads(records)) writeToURL:self.downloadIndex atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

- (BOOL)clearDownloads
{
    if (!_writable) return NO;
    return [String(EncodeDownloads({})) writeToURL:self.downloadIndex atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

+ (BOOL)isAttachment:(NSString *)field { return IsAttachmentDisposition(Native(field)); }

#if TARGET_OS_IOS
+ (NSString *)paperScript { return String(printing::kPaperScript); }
+ (CGSize)paperSize:(NSString *)hint fallback:(CGSize)fallback
{
    printing::ApplySize(Native(hint), fallback);
    return fallback;
}
#endif

+ (NSString *)filename:(NSString *)name number:(NSUInteger)number
{
    return String(downloads::FitFileName(Native(name), 220, unsigned(number)));
}
+ (BOOL)onion:(NSString *)url { return tor::IsOnionURL(Native(url)); }

- (void)prepareDetails:(NSData *(^)(BOOL, NSData *))protect
{
    if (_sync || !_writable || _warning.length || _signIns) return;
    _signIns = std::make_shared<cloud::LocalSignIns>(_path.parent_path() / "sign-ins.bin",
        [operation = [protect copy]](bool seal, std::string_view input, std::string& output) {
            @autoreleasepool {
                NSData *data = [NSData dataWithBytesNoCopy:const_cast<char *>(input.data()) length:input.size() freeWhenDone:NO];
                NSData *result = ((NSData *(^)(BOOL, NSData *))operation)(seal, data);
                if (!result.length) return false;
                output.assign(static_cast<const char *>(result.bytes), result.length);
                return true;
            }
        });
}

- (BOOL)detailsAvailable
{
    if (!_signIns || !_sync) return NO;
    const auto status = _sync->GetStatus();
    return !status.connected || !status.locked;
}

#if TARGET_OS_OSX
+ (NSString *)soundSite:(NSString *)address { return String(MuteSiteName(Native(address))); }
- (BOOL)siteMuted:(NSString *)address { return SiteMuted(_profile.mutedSites, Native(address)); }

- (NSArray<NSString *> *)mutedSites
{
    auto sites = [NSMutableArray array];
    for (const auto& site : _profile.mutedSites) [sites addObject:String(site)];
    return sites;
}

- (BOOL)muteSite:(NSString *)address muted:(BOOL)muted privateMode:(BOOL)hidden
{
    if (hidden || !_writable || SyncAuthorizationURL(Native(address))
        || !SetSiteMuted(_profile.mutedSites, Native(address), muted)) return NO;
    [self save];
    return YES;
}

- (BOOL)unmuteHost:(NSString *)host privateMode:(BOOL)hidden
{
    if (hidden || !_writable || !_profile.mutedSites.erase(Native(host))) return NO;
    [self save];
    return YES;
}

+ (NSString *)pictureScript
{
    // Run the desktop video picker in the isolated player world. Cocoa
    // can present the chosen DOM element directly, without a DOM attribute
    // or a cross-process token shared with the page.
    return String(std::string(R"JS(
const mode = 'picture-in-picture';
if (document.pictureInPictureElement) {
    await document.exitPictureInPicture();
    return true;
}
for (const video of document.querySelectorAll('video')) {
    if (video.webkitPresentationMode === mode) {
        video.webkitSetPresentationMode('inline');
        return true;
    }
}
let selected;
const globalThis = { summitVideoMarks: {
    get(video) { selected = video; return 'selected'; }
} };
)JS") + kLargestVideoScript + R"JS(;
if (!selected) return false;
if (document.pictureInPictureEnabled && selected.requestPictureInPicture) {
    await selected.requestPictureInPicture();
    return true;
}
if (!selected.webkitSupportsPresentationMode?.(mode)) return false;
selected.webkitSetPresentationMode(mode);
return true;
)JS");
}
#endif

+ (NSString *)mediaScript
{
    return String(std::string("return ") + kSystemMediaControls + "(" + kMediaControls + ", command, value, false)");
}

+ (NSString *)detailScript:(BOOL)passwords { return String(SavedDetailsScript(passwords)); }

- (SummitFieldOffer *)offer:(NSString *)text address:(NSString *)address secure:(BOOL)secure
                privateMode:(BOOL)hidden passwords:(BOOL)passwords container:(uint32_t)container
{
    if (!self.detailsAvailable || text.length > 131072) return nil;
    auto input = Native(text);
    auto *forms = _histories->Forms(container);
    auto offer = cloud::WebDetailRequest(_profile, forms ? *forms : *_forms, passwords ? cloud::Logins : cloud::Forms,
        Native(address), secure, hidden, passwords, input);
    cloud::Erase(input);
    if (offer.kind == cloud::DetailOffer::None) return nil;
    return [[SummitFieldOffer alloc] initWithOffer:std::move(offer) store:_signIns];
}

- (BOOL)saveAddress:(SummitFieldOffer *)offer
{
    if (!self.detailsAvailable || !cloud::SaveAddress([offer data], _profile)) return NO;
    [self save];
    return YES;
}

- (NSArray<SummitAccount *> *)signInAccounts
{
    std::vector<cloud::SignInSummary> accounts;
    if (!_signIns || !_signIns->Summaries(accounts)) return nil;
    NSMutableArray *result = [NSMutableArray array];
    for (const auto& item : accounts) {
        if (item.id.empty())
            [result addObject:[[SummitAccount alloc] initWithOrigin:String(item.site) user:String(item.user)]];
    }
    return result;
}
- (BOOL)forgetAccount:(SummitAccount *)item
{
    return _signIns && _signIns->Forget(Native(item.origin), Native(item.user));
}
- (BOOL)changeAccount:(SummitAccount *)item user:(NSString *)user password:(NSString *)password
{
    if (!_signIns) return NO;
    cloud::Login updated { Native(item.origin), Native(user), Native(password) };
    const bool changed = _signIns->Change(updated.origin, Native(item.user), updated);
    cloud::Erase(updated.password);
    return changed;
}
- (NSString *)passwordReport
{
    cloud::Secrets saved;
    if (!_signIns || !_signIns->All(saved.logins)) return nil;
    auto report = PasswordReport(saved.logins);
    for (auto& item : saved.logins) cloud::Erase(item.password);
    return String(report);
}
- (NSString *)importPasswords:(NSURL *)file
{
    // The user selects one CSV. Read only that file, without creating a
    // temporary plaintext copy or including account data in diagnostics.
    if (!_signIns || !file.isFileURL) return @"Password storage unavailable.";
    auto info = [file resourceValuesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey, NSURLFileSizeKey] error:nil];
    if (![info[NSURLIsRegularFileKey] boolValue] || [info[NSURLIsSymbolicLinkKey] boolValue])
        return @"Select a CSV file on this device.";
    auto size = [info[NSURLFileSizeKey] unsignedLongLongValue];
    if (!size || size > 8 * 1024 * 1024) return @"Choose a nonempty CSV file up to 8 MiB.";
    std::ifstream input(file.fileSystemRepresentation, std::ios::binary);
    std::string text(size, '\0');
    importing::Imported imported;
    std::string error;
    if (!input.read(text.data(), size) || input.peek() != std::char_traits<char>::eof()) {
        cloud::Erase(text);
        return @"Could not read the entire file.";
    }
    const bool valid = importing::ReadPasswordsCSV(text, imported, error);
    cloud::Erase(text);
    if (!valid) return String(error);
    cloud::LocalSignIns::Added counts;
    if (!_signIns->Add(imported.logins, counts)) return @"Could not save the imported accounts.";
    auto message = [NSString stringWithFormat:@"Added %zu. Kept %zu existing accounts. Skipped %zu.",
        counts.added, counts.kept, counts.refused];
    for (auto& note : imported.notes)
        message = [message stringByAppendingFormat:@"\n%@", String(note)];
    return message;
}

- (NSArray<NSString *> *)neverSave
{
    NSMutableArray *list = [NSMutableArray array];
    for (const auto& host : _profile.passwordNever) [list addObject:String(host)];
    return list;
}

- (void)excludePasswords:(BOOL)exclude origin:(NSString *)origin
{
    if (![origin hasPrefix:@"https://"] || ![[SummitCore permissionOrigin:origin] isEqual:origin]) return;
    if (exclude) _profile.passwordNever.insert(Native(origin));
    else _profile.passwordNever.erase(Native(origin));
    [self save];
}

- (BOOL)savePasswords { return _profile.savePasswords; }
- (void)setSavePasswords:(BOOL)enabled { _profile.savePasswords = enabled; [self save]; }
- (BOOL)suggestPasswords { return _profile.suggestPasswords; }
- (void)setSuggestPasswords:(BOOL)enabled { _profile.suggestPasswords = enabled; [self save]; }
- (void)clearForms
{
    if (_forms) _forms->Clear(0);
    _histories->Clear(nullptr, std::nullopt, 0);
}

- (void)startSync:(NSString *)platform name:(NSString *)name
{
    if (_sync || !_writable || _warning.length) return;
    cloud::Stores stores;
    if (_signIns) {
        stores.forms = _forms.get();
        stores.available = cloud::Logins;
        stores.read = [store = _signIns](uint32_t bits, cloud::Secrets& data) { return store->Read(bits, data); };
        stores.save = [store = _signIns](uint32_t bits, const cloud::Secrets& before, const cloud::Secrets& after) {
            return store->Replace(bits, before, after);
        };
        stores.startedAgain = [store = _signIns] { return store->StartedAgain(); };
        stores.merged = [store = _signIns] { store->Merged(); };
    }
    stores.platform = Native(platform);
    stores.deviceName = Native(name);
    // Service invokes this only on the profile thread. Avoid a cycle back
    // through the core object that owns it.
    stores.openTabs = [tabs = &_syncTabs, histories = _histories.get()] {
        std::vector<cloud::SyncedTab> shared;
        for (const auto& [container, tab] : *tabs)
            if (!histories->Has(container)) shared.push_back(tab);
        return shared;
    };
#if TARGET_OS_OSX
    auto helper = std::filesystem::path(NSBundle.mainBundle.bundleURL.fileSystemRepresentation)
        / "Contents" / "Helpers" / "summit-rclone";
#else
    auto helper = std::filesystem::path(NSBundle.mainBundle.executableURL.fileSystemRepresentation);
#endif
    _sync = std::make_unique<cloud::Service>(_path.parent_path(), helper, std::move(stores));
}

- (SummitSyncPanel *)syncPanel
{
    return [[SummitSyncPanel alloc] initWithOwner:self service:_sync.get()];
}

- (BOOL)processSync
{
    if (!_sync) return NO;
    auto changes = _sync->Process(_profile, _writer, _path);
    if (changes & cloud::Bookmarks) {
        _bookmarkRoots = nil;
        _beforeDeletion.reset();
    }
    if ((changes & cloud::ReadingList) && ReadingFolder(_copies)) {
        // Only metadata travels. Discard copies whose local item vanished
        // or changed address on another device.
        NSMutableSet *kept = [NSMutableSet set];
        for (const auto& item : _profile.readingList)
            if (item.archived) [kept addObject:String(item.id)];
        auto files = [NSFileManager.defaultManager contentsOfDirectoryAtURL:_copies includingPropertiesForKeys:nil options:0 error:nil];
        for (NSURL *file in files) {
            auto key = file.lastPathComponent.stringByDeletingPathExtension;
            if ([file.pathExtension isEqual:@"pdf"] && IsReadingListID(Native(key)) && ![kept containsObject:key])
                unlink(file.fileSystemRepresentation);
        }
    }
    if (changes & cloud::Preferences) {
        _profile.ApplySearchSettings();
        [self updateContainerNames];
    }
    return changes != 0;
}

- (NSInteger)nextSyncMilliseconds
{
    if (!_sync) return -1;
    auto delay = _sync->NextPulseDelay();
    return delay ? delay->count() : -1;
}

+ (NSArray<NSNumber *> *)tabOrder:(NSArray<SummitPage *> *)pages byTitle:(BOOL)byTitle
{
    std::vector<HygieneTab> tabs;
    tabs.reserve(pages.count);
    for (SummitPage *page in pages) {
        // Sorting only needs the original position and keys. Keep the
        // default recording and cleanup policy for this transient list.
        tabs.push_back({ .id = static_cast<int64_t>(tabs.size()),
            .url = Native(page.address), .title = Native(page.title) });
    }
    auto result = [NSMutableArray array];
    for (auto index : SortedTabs(tabs, byTitle ? TabSort::Title : TabSort::Site))
        [result addObject:@(index)];
    return result;
}

+ (BOOL)isSyncAuthorization:(NSString *)address { return SyncAuthorizationURL(Native(address)); }

- (NSURL *)takeAuthorizationURL
{
    auto address = _sync ? _sync->TakeAuthorizationURL() : std::string();
    return address.empty() ? nil : [NSURL URLWithString:String(address)];
}

- (NSArray<SummitSyncDevice *> *)syncDevices
{
    if (!_sync) return @[];
    auto status = _sync->GetStatus();
    if (status.locked || !status.connected || !(status.categories & cloud::Tabs)) return @[];
    auto result = [NSMutableArray<SummitSyncDevice *> array];
    for (const auto& device : _sync->Devices())
        [result addObject:[[SummitSyncDevice alloc] initWithDevice:device]];
    return result;
}

- (NSString *)sendPage:(SummitPage *)page to:(NSString *)device
{
    auto record = Record(page);
    return _sync ? String(_sync->SendTab(Native(device), record.url, record.title)) : @"Open a writable profile first.";
}

- (void)forgetDevice:(NSString *)identifier
{
    if (_sync) _sync->ForgetDevice(Native(identifier));
}

- (NSString *)openArrivals:(void (^)(SummitPage *))open
{
    if (!_sync || _profile.sentTabs.empty()) return @"";
    std::vector<cloud::SentTab> arrived;
    auto pending = _profile.sentTabs;
    for (const auto& tab : pending) {
        if (!cloud::CanSendTab(tab.url) || tor::IsOnionURL(tab.url)) continue;
        if (!_profile.SentTabOpened(tab.id)) continue;
        open([[SummitPage alloc] initWithAddress:String(tab.url) title:String(tab.title)]);
        arrived.push_back(tab);
    }
    return String(cloud::ArrivalText(arrived));
}

- (void)save { if (_writable) _writer.Schedule(_profile, _path); }
- (NSString *)flush
{
    if (_forms) _forms->Flush();
    for (auto id : _histories->Containers()) _histories->Forms(id)->Flush();
    auto error = _writer.Flush();
    auto own = _histories->Flush();
    return String(error.empty() ? own : error);
}

- (NSURLRequest *)resolve:(NSString *)text privateMode:(BOOL)hidden
{
    auto input = Native(text);
    std::string url, post;
    if (auto keyword = _profile.bookmarks.ResolveKeyword(input)) {
        if (!keyword->error.empty()) return nil;
        url = keyword->url;
        if (keyword->post) post = keyword->postData;
    } else {
        auto address = ResolveAddress(input, [&](auto word) {
            return _profile.bookmarks.ResolveKeyword(word).has_value();
        });
        url = address.search && hidden ? SearchURL(address.terms.empty() ? Trim(input) : address.terms, true) : address.url;
    }
    NSURL *target = [NSURL URLWithString:String(WebActionURL(url))];
    if (!target.host.length) return nil;
    auto request = [NSMutableURLRequest requestWithURL:target];
    if (!post.empty()) {
        request.HTTPMethod = @"POST";
        request.HTTPBody = [NSData dataWithBytes:post.data() length:post.size()];
        [request setValue:@"application/x-www-form-urlencoded" forHTTPHeaderField:@"Content-Type"];
    }
    return request;
}

- (NSArray<SummitCommand *> *)commands:(NSString *)typed available:(NSArray<NSString *> *)available
    page:(BOOL)page privateMode:(BOOL)hidden
{
    static const commands::Picks empty;
    std::set<std::string, std::less<>> supported;
    for (NSString *key in available) supported.insert(Native(key));
    auto result = [NSMutableArray<SummitCommand *> array];
    for (auto& command : commands::Suggest(Native(typed), { bool(page), bool(hidden), false },
        hidden ? empty : _profile.commandPicks, time(nullptr), 3, [&](auto id) { return supported.contains(id); })) {
        auto item = [SummitCommand new];
        item.title = String(command.title);
        if (command.kind == Suggestion::Kind::Calculator) {
            item.identifier = @"=";
            item.calculation = String(command.url);
        } else if (command.kind == Suggestion::Kind::QuickCreate) {
            item.identifier = String(command.url);
            item.createAddress = item.identifier;
        } else if (command.kind == Suggestion::Kind::Command) {
            item.identifier = String(command.command);
            item.preferred = command.preferred;
#if TARGET_OS_IOS
            if (command.command == "new-private-window") item.title = @"New Private Tab";
#endif
        } else continue;
        [result addObject:item];
    }
    return result;
}

- (void)pickCommand:(NSString *)identifier typed:(NSString *)typed
{
    commands::RecordPick(_profile.commandPicks, Native(typed), Native(identifier), time(nullptr));
    [self save];
}

+ (NSString *)readAloudScript { return String(pageselection::kReadAloudScript); }
+ (NSString *)speechLanguage:(NSString *)language text:(NSString *)text
{
    auto tag = Native([language stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]);
    auto key = PageLanguageKey(tag);
    if (!key.empty() && key != "mis") {
        std::replace(tag.begin(), tag.end(), '_', '-');
        return String(tag);
    }
    const auto detected = DetectTextLanguages(Native(text));
    return detected.reliable ? String(detected.languages.front().first) : @"";
}

+ (NSArray<NSNumber *> *)openTabs:(NSArray<SummitPage *> *)pages matching:(NSString *)typed limit:(NSUInteger)limit
{
    std::vector<OpenTab> tabs;
    for (SummitPage *page in pages)
        tabs.push_back({ int64_t(tabs.size()), Native(page.address), Native(page.tabName) + " " + Native(page.title), {} });
    AddressMatches matches;
    AddOpenTabs(matches, tabs, Native(typed), limit);
    auto result = [NSMutableArray<NSNumber *> array];
    for (const auto& match : matches.pages) [result addObject:@(match.tabID)];
    return result;
}

- (const Profile&)records:(uint32_t)container
{
    const auto *own = _histories->Find(container);
    return own ? *own : _profile;
}

- (NSArray<SummitPage *> *)suggest:(NSString *)text privateMode:(BOOL)hidden container:(uint32_t)container
{
    static const std::vector<PageRecord> empty;
    return Rows(SuggestPages(hidden ? empty : [self records:container].history, _profile.bookmarks.Pages(), Native(text), time(nullptr), 6));
}

- (NSString *)display:(NSString *)url { return String(DisplayAddress(Native(url))); }
- (NSString *)markdown:(SummitPage *)page privateMode:(BOOL)hidden
{
    NSString *title = page.tabName.length ? page.tabName : page.title;
    return String(MarkdownLink(Native(title), Native([self share:page.address privateMode:hidden]), Native(page.address)));
}

- (NSString *)highlight:(NSString *)address directive:(NSString *)directive
{
    if (SyncAuthorizationURL(Native(address))) return nil;
    auto link = WithTextDirective(_rules.CleanForSharing(Native(address)), Native(directive));
    return link ? String(*link) : nil;
}

- (NSString *)share:(NSString *)url privateMode:(BOOL)hidden
{
    return String(linkprivacy::CopiedAddress(&_rules, Native(url), _profile.removeTrackingParameters, hidden));
}

- (NSString *)navigation:(NSString *)url from:(NSString *)source
{
    auto target = Native(url);
    if (_profile.skipTrackingRedirects)
        if (auto next = _rules.Debounce(target, _profile.skipAMP)) target = *next;
    if (_profile.removeTrackingParameters)
        if (auto clean = _rules.CleanNavigation(target, Native(source))) target = *clean;
    return String(target);
}

- (BOOL)canEditLiveFolders { return _writable; }
- (BOOL)connectionsEnabled { return _profile.services.enabled; }
- (BOOL)refreshLiveFolders { return OwnConnectionAllowed(_profile.services, "live-folders"); }
- (BOOL)refreshFeeds { return OwnConnectionAllowed(_profile.services, "feeds"); }
- (void)setConnection:(const char *)service enabled:(BOOL)enabled
{
    if (!_writable) return;
    if (enabled) _profile.services.off.erase(service);
    else _profile.services.off.insert(service);
    [self save];
}
- (void)setRefreshLiveFolders:(BOOL)value { [self setConnection:"live-folders" enabled:value]; }
- (void)setRefreshFeeds:(BOOL)value { [self setConnection:"feeds" enabled:value]; }

- (NSArray<SummitLiveFolder *> *)liveFolders
{
    auto result = [NSMutableArray array];
    for (const auto& folder : _profile.liveFolders)
        [result addObject:[[SummitLiveFolder alloc] initWithValue:folder]];
    return result;
}

- (NSString *)saveLiveFolder:(SummitLiveFolder *)folder replacing:(SummitLiveFolder *)original
{
    if (!_writable) return @"This profile is read-only.";
    if (folder.problem.length) return folder.problem;
    const auto& value = [folder value];
    if (!value.space.empty() && !_profile.spaces.contains(value.space)
        && !(_profile.spaces.empty() && value.space == kDefaultSpaceID)) return @"This space no longer exists.";
    auto& folders = _profile.liveFolders;
    auto found = std::find_if(folders.begin(), folders.end(), [&](const auto& item) { return item.id == value.id; });
    if (original) {
        if (found == folders.end() || *found != [original value]) return @"This folder has changed. Reopen it and try again.";
        *found = value;
    } else {
        if (found != folders.end()) return @"This folder already exists.";
        if (folders.size() >= live::kMaxFolders) return @"You can have up to 20 live folders.";
        folders.push_back(value);
    }
    [self save];
    return @"";
}
- (BOOL)collapseLiveFolder:(SummitLiveFolder *)original collapsed:(BOOL)collapsed
{
    if (!_writable || !original) return NO;
    auto& folders = _profile.liveFolders;
    auto found = std::find(folders.begin(), folders.end(), [original value]);
    if (found == folders.end()) return NO;
    found->collapsed = collapsed;
    [self save];
    return YES;
}
- (BOOL)removeLiveFolder:(SummitLiveFolder *)original
{
    if (!_writable || !original || !std::erase(_profile.liveFolders, [original value])) return NO;
    [self save];
    return YES;
}

- (NSArray<SummitSpace *> *)spaces
{
    auto result = [NSMutableArray<SummitSpace *> array];
    auto targets = NewTabContainers(_profile.spaces, _profile.spaceContainers, _profile.spaceContainerSources);
    for (auto& entry : OrderedSpaces(_profile.spaces, targets))
        [result addObject:[[SummitSpace alloc] initWithEntry:entry]];
    return result;
}

- (NSArray<SummitSpace *> *)containers
{
    auto result = [NSMutableArray<SummitSpace *> array];
    for (auto& entry : OrderedSpaces(_profile.spaces, _profile.spaceContainers))
        if (entry.container) [result addObject:[[SummitSpace alloc] initWithEntry:entry]];
    return result;
}

+ (NSString *)temporaryName:(uint32_t)identifier { return String(TemporaryContainerName(identifier)); }

static bool KnownContainer(const Profile& profile, int64_t value)
{
    if (value == kNewTabsTemporary || value == kNewTabsNoContainer) return true;
    for (const auto& [id, number] : profile.spaceContainers)
        if (value == number && profile.spaces.contains(id)) return true;
    return false;
}

- (int64_t)newTabContainer
{
    return KnownContainer(_profile, _profile.newTabContainer) ? _profile.newTabContainer : kNewTabsNoContainer;
}

- (void)setNewTabContainer:(int64_t)value
{
    if (!_writable || !KnownContainer(_profile, value)) return;
    _profile.newTabContainer = value;
    [self save];
}

- (BOOL)useContainer:(uint32_t)container space:(NSString *)identifier
{
    const auto id = Native(identifier);
    if (!_writable || !_profile.spaces.contains(id) || !KnownContainer(_profile, container)) return NO;
    std::string source;
    if (container) {
        for (const auto& [owner, number] : _profile.spaceContainers)
            if (number == container && _profile.spaces.contains(owner)) { source = owner; break; }
    }
    _profile.spaceContainerSources[id] = source;
    _profile.spaceContainerSources = ValidSpaceContainerSources(_profile.spaces, _profile.spaceContainers,
        _profile.spaceContainerSources);
    [self save];
    return YES;
}

- (NSString *)resolvedSpace:(NSString *)identifier
{
    return String(SpaceAfterChange(OrderedSpaces(_profile.spaces, _profile.spaceContainers), Native(identifier)));
}

- (NSString *)addSpace:(NSString *)name container:(uint32_t)container
{
    return [self addSpace:name container:container icon:@""];
}

- (NSString *)addSpace:(NSString *)name container:(uint32_t)container icon:(NSString *)icon
{
    if (!_writable || (container && KnownContainer(_profile, container))) return nil;
    auto identifier = AddSpace(_profile.spaces, Native(name), UnusedSpaceColor(_profile.spaces), Native(icon));
    if (identifier.empty()) return nil;
    if (container) {
        _profile.spaceContainers[identifier] = container;
        [self updateContainerNames];
    }
    [self save];
    return String(identifier);
}

- (BOOL)renameSpace:(NSString *)identifier name:(NSString *)name
{
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    return [self editSpace:identifier name:name icon:String(ResolveSpace(spaces, Native(identifier)).space.icon)];
}

// Home is implicit until the first edit or creation of a second space.
static std::string SpaceToEdit(SpaceMap& spaces, NSString *identifier)
{
    auto id = Native(identifier);
    if (spaces.empty() && id.empty()) {
        id = kDefaultSpaceID;
        spaces.emplace(id, Space { kDefaultSpaceName });
    }
    return id;
}

- (BOOL)editSpace:(NSString *)identifier name:(NSString *)name icon:(NSString *)icon
{
    if (!_writable || ![name stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet].length) return NO;
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    const auto& previous = ResolveSpace(spaces, Native(identifier));
    auto updated = _profile.spaces;
    auto id = SpaceToEdit(updated, identifier);
    bool changed = RenameSpace(updated, id, Native(name));
    changed |= SetSpaceIcon(updated, id, Native(icon));
    if (!changed) return NO;
    _profile.spaces = std::move(updated);
    if (previous.container && std::count_if(spaces.begin(), spaces.end(), [&](const auto& space) {
        return space.container && space.space.name == previous.space.name;
    }) == 1) {
        for (auto& [key, pin] : _profile.pins)
            if (pin.container == previous.space.name) pin.container = _profile.spaces.at(id).name;
    }
    [self updateContainerNames];
    [self save];
    return YES;
}

- (BOOL)changeSpaceColor:(NSString *)identifier color:(NSString *)color
{
    if (!_writable) return NO;
    auto updated = _profile.spaces;
    auto id = SpaceToEdit(updated, identifier);
    if (!SetSpaceColor(updated, id, Native(color))) return NO;
    _profile.spaces = std::move(updated);
    [self save];
    return YES;
}

- (BOOL)changeSpaceTheme:(NSString *)identifier theme:(SummitSpaceTheme *)theme
{
    if (!_writable) return NO;
    auto updated = _profile.spaces;
    auto id = SpaceToEdit(updated, identifier);
    if (!SetSpaceTheme(updated, id, theme ? [theme value] : SpaceTheme { })) return NO;
    _profile.spaces = std::move(updated);
    [self save];
    return YES;
}

- (BOOL)moveSpace:(NSString *)identifier earlier:(BOOL)earlier
{
    if (!_writable || !MoveSpace(_profile.spaces, Native(identifier), earlier ? -1 : 1)) return NO;
    [self save];
    return YES;
}

- (NSString *)neighborSpace:(NSString *)identifier previous:(BOOL)previous
{
    return String(NeighbourSpace(OrderedSpaces(_profile.spaces, _profile.spaceContainers), Native(identifier), previous ? -1 : 1));
}

- (BOOL)removeSpace:(NSString *)identifier
{
    // A deleted space leaves live and restored tabs in their original store.
    // Require an explicit decision about its local records before detaching it.
    auto owner = _profile.spaceContainers.find(Native(identifier));
    if (owner != _profile.spaceContainers.end() && _histories->Has(owner->second)) return NO;
    if (!_writable || !RemoveSpace(_profile.spaces, _profile.spaceContainers, Native(identifier))) return NO;
    // Keep a scoped folder scoped, even when the owning space goes away.
    for (auto& folder : _profile.liveFolders)
        if (folder.space == Native(identifier) && !folder.space.empty()) {
            folder.space = Native([self resolvedSpace:@""]);
            if (folder.space.empty()) folder.space = kDefaultSpaceID;
        }
    _profile.spaceContainerSources = ValidSpaceContainerSources(_profile.spaces, _profile.spaceContainers,
        _profile.spaceContainerSources);
    if (!KnownContainer(_profile, _profile.newTabContainer)) _profile.newTabContainer = kNewTabsNoContainer;
    std::set<uint32_t> remaining;
    for (SummitSpace *space in self.containers) remaining.insert(space.container);
    PruneContainerRules(_profile.containerRules, remaining);
    [self save];
    return YES;
}

- (void)updateContainerNames
{
    std::vector<NamedContainer> containers;
    for (SummitSpace *space in self.containers)
        containers.push_back({ space.container, Native(space.name) });
    ResolveContainerRules(_profile.containerRules, containers);
}

+ (NSString *)permissionOrigin:(NSString *)address
{
    return String(ProtocolOrigin(Native(address)));
}

- (NSNumber *)answer:(NSString *)kind origin:(NSString *)origin privateMode:(BOOL)hidden
{
    const auto name = Native(kind);
    const auto site = Native(origin);
    const auto entries = _profile.sitePermissions.find(name);
    if (entries == _profile.sitePermissions.end()) return nil;
    const auto entry = entries->second.find(site);
    if (entry == entries->second.end() || (hidden && entry->second)) return nil;
    const auto until = _profile.SitePermissionUntil(name, site);
    if (until && until <= NSDate.date.timeIntervalSince1970) return nil;
    return @(entry->second);
}

- (void)remember:(NSString *)kind origin:(NSString *)origin answer:(NSNumber *)answer
{
    if (![kind isEqual:@"camera"] && ![kind isEqual:@"microphone"]) return;
    if (![origin hasPrefix:@"https://"] || ![[SummitCore permissionOrigin:origin] isEqual:origin]) return;
    std::optional<bool> value;
    if (answer) value = answer.boolValue;
    if (_profile.SetSitePermission(Native(kind), Native(origin), value)) [self save];
}

- (NSString *)ruleSite:(NSString *)address
{
    return String(ContainerRuleSite(Native(address)));
}

- (BOOL)blockingOff:(NSString *)address
{
    const auto host = CrossSiteCookieSite(Native(address));
    for (auto& site : _profile.BlockerSitesOff())
        if (contentblocker::HostInSite(host, site)) return YES;
    return NO;
}

- (void)setBlockingOff:(BOOL)off address:(NSString *)address
{
    const auto site = ContainerRuleSite(Native(address));
    if (site.empty()) return;
    if (off) _profile.contentBlockingOff.insert(site);
    else _profile.contentBlockingOff.erase(site);
    [self save];
}

- (BOOL)assignSite:(NSString *)address container:(uint32_t)container
{
    if (!_writable || !KnownContainer(_profile, container)) return NO;
    if (!SetContainerRule(_profile.containerRules, ContainerRuleSite(Native(address)), container)) return NO;
    [self updateContainerNames];
    [self save];
    return YES;
}

- (uint32_t)route:(NSString *)address current:(uint32_t)container privateMode:(BOOL)hidden
           routed:(BOOL)routed form:(BOOL)form
{
    ContainerNavigation navigation;
    navigation.url = Native(address);
    navigation.tabContainer = container;
    navigation.privateTab = hidden;
    navigation.routed = routed;
    navigation.formSubmission = form;
    return RouteContainerNavigation(_profile.containerRules, navigation).container;
}

- (NSArray<SummitPin *> *)pins
{
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    auto result = [NSMutableArray<SummitPin *> array];
    for (auto& row : PlacePins(_profile.pins, spaces))
        [result addObject:[[SummitPin alloc] initWithRow:row spaces:spaces]];
    return result;
}

- (BOOL)changePinContainer:(NSString *)identifier from:(uint32_t)previous to:(uint32_t)container
{
    if (!_writable || !KnownContainer(_profile, container)) return NO;
    auto pin = _profile.pins.find(Native(identifier));
    if (pin == _profile.pins.end() || pin->second.folder) return NO;
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    // Pins sync by name. A stale or ambiguous choice cannot select a store.
    auto unique = [&](uint32_t number, const std::string& name) {
        if (!number) return name.empty();
        return !name.empty() && ContainerLabel(spaces, number) == name
            && std::count_if(spaces.begin(), spaces.end(), [&](const auto& item) {
                return item.container && item.space.name == name;
            }) == 1;
    };
    auto name = ContainerLabel(spaces, container);
    if (!unique(previous, pin->second.container) || !unique(container, name)) return NO;
    pin->second.container = name;
    [self save];
    return YES;
}

- (NSString *)pinPage:(SummitPage *)page favorite:(BOOL)favorite privateMode:(BOOL)hidden
{
    if (!_writable || hidden) return nil;
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    Pin pin;
    pin.url = Native(page.address);
    pin.pageTitle = Native(page.title);
    pin.space = favorite ? kFavorites : Native(page.space);
    pin.container = ContainerLabel(spaces, page.container);
    if ((page.container && pin.container.empty()) || SyncAuthorizationURL(pin.url) || !PinTravels(pin)) return nil;
    auto id = AddPin(_profile.pins, spaces, std::move(pin));
    if (id.empty()) return nil;
    [self save];
    return String(id);
}

#if TARGET_OS_OSX
+ (BOOL)leavesPinnedSite:(NSString *)address destination:(NSString *)destination
{
    return LeavesPinnedSite(Native(address), Native(destination));
}

- (BOOL)unreadBadges { return _profile.tabPreferences.unreadBadges; }
- (void)setUnreadBadges:(BOOL)value { _profile.tabPreferences.unreadBadges = value; [self save]; }

- (BOOL)showsUnreadForPin:(NSString *)identifier
{
    auto found = _profile.pins.find(Native(identifier));
    if (found == _profile.pins.end() || found->second.folder) return NO;
    return self.unreadBadges && !_profile.tabPreferences.unreadBadgesOff.contains(AddressHost(found->second.url));
}

- (void)showUnread:(BOOL)enabled forPin:(NSString *)identifier
{
    auto found = _profile.pins.find(Native(identifier));
    if (!_writable || found == _profile.pins.end() || found->second.folder) return;
    auto site = AddressHost(found->second.url);
    if (site.empty()) return;
    auto& off = _profile.tabPreferences.unreadBadgesOff;
    if (enabled) off.erase(site);
    else off.insert(site);
    [self save];
}

- (SummitPinLabel *)pinLabel:(NSString *)identifier title:(NSString *)title
{
    auto found = _profile.pins.find(Native(identifier));
    if (found == _profile.pins.end() || found->second.folder) return nil;
    return [[SummitPinLabel alloc] initWithPin:found->second title:title showUnread:[self showsUnreadForPin:identifier]];
}

- (NSString *)pinnedClose { return String(PinnedCloseName(ParsePinnedClose(_profile.tabPreferences.pinnedClose))); }
- (void)setPinnedClose:(NSString *)value
{
    _profile.tabPreferences.pinnedClose = PinnedCloseName(ParsePinnedClose(Native(value)));
    [self save];
}

- (SummitPinAction)pinActionWhenUnloaded:(BOOL)unloaded atTarget:(BOOL)atTarget
{
    switch (DecideTabClose(true, ParsePinnedClose(_profile.tabPreferences.pinnedClose), unloaded, atTarget)) {
    case CloseAction::Reset: return SummitPinActionReset;
    case CloseAction::Unload: return SummitPinActionUnload;
    case CloseAction::Close: return SummitPinActionClose;
    }
}

- (BOOL)savePinPage:(SummitPage *)page customName:(NSString *)name
{
    if (!_writable || !page.pinID.length) return NO;
    auto found = _profile.pins.find(Native(page.pinID));
    if (found == _profile.pins.end() || found->second.folder) return NO;
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    auto container = ContainerLabel(spaces, page.container);
    if ((page.container && container.empty()) || container != found->second.container) return NO;
    // Validate a copy so a rejected address cannot delete the saved pin.
    PinMap change { *found };
    auto& pin = change.begin()->second;
    auto address = Native(page.address);
    if (name) {
        pin.title = CleanTabName(Native(name));
        if (pin.url != address) pin.pageTitle.clear();
    } else pin.pageTitle = Native(page.title);
    pin.url = address;
    if (pin.url.empty() || SyncAuthorizationURL(pin.url) || !PinTravels(pin)) return NO;
    NormalizePins(change);
    if (change.empty()) return NO;
    found->second = std::move(pin);
    [self save];
    return YES;
}

- (BOOL)updatePin:(SummitPage *)page privateMode:(BOOL)hidden
{
    return !hidden && [self savePinPage:page customName:nil];
}

- (BOOL)editPin:(SummitPin *)pin name:(NSString *)name address:(NSString *)address
{
    auto found = _profile.pins.find(Native(pin.page.pinID));
    if (!pin.available || found == _profile.pins.end() || found->second.url != Native(pin.page.address)
        || found->second.title != Native(pin.customName)) return NO;
    auto page = [[SummitPage alloc] initWithAddress:String(WebActionURL(Native(address))) title:@""];
    page.pinID = pin.page.pinID;
    page.container = pin.page.container;
    return [self savePinPage:page customName:name];
}
#endif

- (BOOL)addPinFolder:(NSString *)title space:(NSString *)space favorite:(BOOL)favorite
{
    Pin pin;
    pin.folder = true;
    pin.title = CleanTabName(Native(title));
    pin.space = favorite ? kFavorites : Native(space);
    if (!_writable || pin.title.empty() || AddPin(_profile.pins,
        OrderedSpaces(_profile.spaces, _profile.spaceContainers), std::move(pin)).empty()) return NO;
    [self save];
    return YES;
}

- (BOOL)renamePin:(NSString *)identifier title:(NSString *)title
{
    auto found = _profile.pins.find(Native(identifier));
    auto name = CleanTabName(Native(title));
    if (!_writable || found == _profile.pins.end() || (found->second.folder && name.empty())) return NO;
    found->second.title = name;
    [self save];
    return YES;
}

- (BOOL)movePin:(NSString *)identifier space:(NSString *)space favorite:(BOOL)favorite parent:(NSString *)parent
{
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    if (!_writable || !MovePin(_profile.pins, spaces, Native(identifier),
        favorite ? kFavorites : Native(space), Native(parent))) return NO;
    [self save];
    return YES;
}

- (BOOL)unpin:(NSString *)identifier
{
    auto key = Native(identifier);
    auto found = _profile.pins.find(key);
    if (!_writable || found == _profile.pins.end()) return NO;
    auto spaces = OrderedSpaces(_profile.spaces, _profile.spaceContainers);
    if (found->second.folder) UngroupPin(_profile.pins, spaces, key);
    else RemovePin(_profile.pins, spaces, key);
    [self save];
    return YES;
}

- (NSArray<SummitWindow *> *)windows
{
    if (!_profile.restoreSession) return @[];
    auto result = [NSMutableArray<SummitWindow *> array];
    for (auto& window : _profile.windows) {
        auto pages = Rows(window.tabs);
        for (NSUInteger index = 0; index < pages.count; ++index) {
            auto space = index < window.tabSpaces.size() ? String(window.tabSpaces[index]) : @"";
            if (index < window.pinned && index < window.pinIDs.size() && _profile.pins.contains(window.pinIDs[index]))
                pages[index].pinID = String(window.pinIDs[index]);
            pages[index].space = [self resolvedSpace:space];
            pages[index].tabName = String(window.tabs[index].tabName);
            pages[index].tabIcon = String(window.tabs[index].tabIcon);
            pages[index].container = index < window.containers.size() ? window.containers[index] : 0;
            pages[index].temporary = std::find(_profile.temporaryContainers.begin(), _profile.temporaryContainers.end(),
                pages[index].container) != _profile.temporaryContainers.end();
        }
        auto snapshot = [[SummitWindow alloc] initWithTabs:pages selected:window.selected];
        snapshot.compact = window.compact;
        snapshot.focus = window.focus;
        std::vector<int64_t> ids;
        for (NSNumber *number in snapshot.numbers) ids.push_back(number.longLongValue);
        [snapshot.layout model].Load(window, ids);
        [result addObject:snapshot];
    }
    return result;
}

- (void)saveWindows:(NSArray<SummitWindow *> *)windows
{
    _profile.windows.clear();
    std::set<uint32_t> temporary;
    _syncTabs.clear();
    for (SummitWindow *snapshot in windows) {
        WindowSession window;
        window.compact = snapshot.compact;
        window.focus = snapshot.focus;
        // Session format places pinned tabs before ordinary ones. Preserve
        // the selection while reordering and keep only one tab per pin.
        std::vector<int64_t> ids;
        std::vector<NSUInteger> order, ordinary;
        std::set<std::string> seen;
        for (NSUInteger index = 0; index < snapshot.tabs.count; ++index) {
            auto id = Native(snapshot.tabs[index].pinID);
            if (_profile.pins.contains(id) && seen.insert(id).second) order.push_back(index);
            else ordinary.push_back(index);
        }
        const auto count = order.size();
        order.insert(order.end(), ordinary.begin(), ordinary.end());
        for (size_t i = 0; i < order.size(); ++i) {
            auto index = order[i];
            SummitPage *entry = snapshot.tabs[index];
            auto page = Record(entry);
            if (WebActionURL(page.url).empty() || SyncAuthorizationURL(page.url)) continue;
            if (_sync) _syncTabs.push_back({ entry.container, { page.url, page.title } });
            if (!_profile.restoreSession) continue;
            if (i < count) {
                auto id = Native(entry.pinID);
                ++window.pinned;
                window.pinIDs.push_back(id);
                window.pinTargets.push_back(_profile.pins.at(id).url);
            }
            if (snapshot.selected == index) {
                window.selected = window.tabs.size();
                window.space = Native(entry.space);
            }
            page.tabName = CleanTabName(Native(entry.tabName));
            page.tabIcon = CleanTabIcon(Native(entry.tabIcon));
            ids.push_back(snapshot.numbers[index].longLongValue);
            window.tabs.push_back(std::move(page));
            window.tabSpaces.push_back(Native(entry.space));
            window.containers.push_back(entry.container);
            if (entry.temporary && entry.container) temporary.insert(entry.container);
        }
        if (!window.tabs.empty()) {
            [snapshot.layout model].Save(window, ids);
            _profile.windows.push_back(std::move(window));
        }
    }
    _profile.temporaryContainers.assign(temporary.begin(), temporary.end());
    [self save];
}

- (NSArray<SummitPage *> *)bookmarks { return Rows(_profile.bookmarks.Pages()); }
- (NSArray<SummitPage *> *)history { return Rows(_profile.history); }
- (NSArray<SummitPage *> *)reading { return Rows(_profile.readingList); }
- (BOOL)hasOwnHistory:(uint32_t)container { return _histories->Has(container); }

- (NSString *)beginOwnHistory:(uint32_t)container
{
    if (!_writable || !container || !KnownContainer(_profile, container)) return @"Choose a permanent container in a writable profile.";
    // Commit its owner first so a restart can discover this store.
    if (auto error = _writer.Flush(); !error.empty()) return String(error);
    return String(_histories->TurnOn(container));
}

- (NSString *)endOwnHistory:(uint32_t)container merge:(BOOL)merge
{
    if (!_writable || !_histories->Has(container)) return @"This history is unavailable.";
    if (merge) {
        auto history = _profile.history;
        auto redirects = _profile.typedRedirects;
        // Merge commits form values first. If either write fails, restore
        // the shared values too, before Sync or another tab can read them.
        std::vector<FormHistoryEntry> before;
        if (!_forms->Snapshot(before)) return @"Could not read shared form values.";
        auto rollback = [&](NSString *message) {
            std::vector<FormHistoryEntry> current;
            if (!_forms->Snapshot(current) || !_forms->Replace(current, before))
                return @"The merge failed. Some form values may remain in shared history.";
            return message;
        };
        if (!_histories->Merge(container, _profile, _forms.get()))
            return rollback(@"Could not merge form values. The container still has its own history.");
        [self save];
        if (auto error = _writer.Flush(); !error.empty()) {
            _profile.history = std::move(history);
            _profile.typedRedirects = std::move(redirects);
            // Replace the writer's pending retry with the unmerged profile.
            [self save];
            return rollback(String(error));
        }
    }
    return String(_histories->TurnOff(container));
}

- (void)clearOwnHistory:(uint32_t)container
{
    _histories->Clear([](Profile& records) { records.ClearHistory(); }, container);
}

- (NSArray<SummitPage *> *)historyForContainer:(uint32_t)container { return Rows([self records:container].history); }
- (NSArray<SummitPage *> *)frequentForContainer:(uint32_t)container
{
    return Rows(FrequentSites([self records:container].history, time(nullptr), 8));
}

- (void)visit:(SummitPage *)page
{
    auto record = Record(page);
    if (auto item = FindReadingListURL(_profile.readingList, record.url))
        FindReadingListItem(_profile.readingList, item->id)->read = time(nullptr);
    if (_histories->Has(page.container))
        _histories->Change(page.container, [&](Profile& records) { return records.Visit(record); });
    else
        _profile.Visit(record);
    [self save];
}
+ (BOOL)leftPin:(NSString *)target page:(NSString *)page
{
    return LeftPin(Native(target), Native(page));
}

static std::map<std::string, std::vector<PageRecord>> OpenSpacePages(const Profile& profile, NSArray<SummitPage *> *pages)
{
    std::map<std::string, std::vector<PageRecord>> result;
    for (SummitPage *page in pages) {
        if (page.temporary || page.pinID.length || SyncAuthorizationURL(Native(page.address))) continue;
        auto id = Native(page.space);
        if (!spacelock::MayShow(profile, id)) continue;
        auto record = Record(page);
        if ([page.title isEqual:page.address]) record.title = record.url;
        record.tabName = Native(page.tabName);
        result[id].push_back(std::move(record));
    }
    return result;
}

- (NSString *)spaceLinks:(NSString *)space pages:(NSArray<SummitPage *> *)pages
{
    auto id = Native(space);
    if (!spacelock::MayShow(_profile, id)) return @"";
    auto links = PinLinks(_profile, id);
    for (auto& page : TabLinks(OpenSpacePages(_profile, pages)[id])) links.push_back(std::move(page));
    return String(LinksMarkdown(links));
}

- (NSData *)exportSpaces:(NSArray<SummitPage *> *)pages
{
    auto html = SpacesFile(_profile, OpenSpacePages(_profile, pages));
    return [NSData dataWithBytes:html.data() length:html.size()];
}

- (NSData *)exportBookmarks
{
    auto html = WriteNetscapeBookmarks(_profile.bookmarks);
    return [NSData dataWithBytes:html.data() length:html.size()];
}

- (NSString *)importBookmarks:(NSURL *)file
{
    if (!_writable) return @"This profile is read-only.";
    BookmarkImportOptions options;
    options.history = false;
    ImportedBookmarks imported;
    std::string error;
    if (!ReadImport(file.fileSystemRepresentation, options, imported, error)) return String(error);
    auto result = _profile.bookmarks.Import(imported.bookmarks, "Imported from " + imported.source, time(nullptr));
    if (result.Changed()) [self bookmarksChanged];
    return [NSString stringWithFormat:@"Added %zu bookmarks. Skipped %zu duplicates and %zu unsupported entries.",
        result.added, result.duplicates, result.unsupported + result.overLimit];
}

- (void)clearHistory
{
    _histories->Clear([](Profile& records) { records.ClearHistory(); });
    _profile.ClearHistory();
    [self save];
}
- (BOOL)bookmarked:(NSString *)url { return _profile.bookmarks.Contains(WithoutUserInfo(Native(url))); }
- (BOOL)showBookmarksBar { return _profile.showBookmarksBar; }
- (void)setShowBookmarksBar:(BOOL)value { _profile.showBookmarksBar = value; [self save]; }

- (NSArray<SummitBookmark *> *)bookmarkRoots
{
    if (!_bookmarkRoots) {
        const auto& tree = _profile.bookmarks;
        _bookmarkRoots = @[[[SummitBookmark alloc] initWithNode:tree.Bar() parent:0 position:0],
                           [[SummitBookmark alloc] initWithNode:tree.Other() parent:0 position:1]];
    }
    return _bookmarkRoots;
}

- (SummitBookmark *)bookmarkAtAddress:(NSString *)address
{
    const auto& tree = _profile.bookmarks;
    auto* item = tree.FindURL(WithoutUserInfo(Native(address)));
    size_t index = 0;
    auto* parent = item ? tree.Parent(item->id, &index) : nullptr;
    return parent ? [[SummitBookmark alloc] initWithNode:*item parent:parent->id position:index] : nil;
}

- (NSString *)bookmarkPath:(int64_t)number { return String(_profile.bookmarks.FolderPath(number)); }

- (NSArray<SummitBookmark *> *)smartResults:(int64_t)number container:(uint32_t)container
{
    const auto& tree = _profile.bookmarks;
    const auto* node = tree.Find(number);
    if (!node || !IsBookmarkQueryURL(node->url)) return @[];
    auto menu = BookmarkMenuFolder(*node, tree, [self records:container].history);
    return [[SummitBookmark alloc] initWithNode:menu parent:0 position:0].children;
}

- (void)bookmarksChanged
{
    _bookmarkRoots = nil;
    _beforeDeletion.reset();
    [self save];
}

- (int64_t)saveBookmark:(int64_t)number folder:(BOOL)folder parent:(int64_t)parent title:(NSString *)title
    address:(NSString *)address tags:(NSString *)tags keywords:(NSString *)keywords notes:(NSString *)notes
{
    if (!_writable) return 0;
    auto& tree = _profile.bookmarks;
    const auto* destination = tree.Find(parent);
    if (!destination || !destination->folder) return 0;
    const auto* item = number ? tree.Find(number) : nullptr;
    if (number && (!item || !tree.Parent(number) || item->folder != folder || item->separator)) return 0;
    auto name = Trim(Native(title));
    std::string url;
    if (folder) {
        if (name.empty()) name = "New Folder";
    } else {
        url = NormalizeBookmarkAddress(Native(address));
        // Keep imported entries editable, even if their scheme cannot
        // be opened by the Apple application.
        if (!item || url != item->url) {
            if (!IsBookmarkQueryURL(url)) url = WebActionURL(WithoutUserInfo(url));
            if (!IsBookmarkableURL(url) || SyncAuthorizationURL(url)) return 0;
        }
        if (!number && tree.Contains(url)) return 0;
    }
    BookmarkMetadata metadata;
    metadata.description = Native(notes);
    metadata.tags = ParseBookmarkTags(Native(tags));
    if (!folder) metadata.keywords = EditBookmarkKeywords(item ? item->metadata.keywords
        : std::vector<BookmarkKeyword>{}, Native(keywords));
    if (!number) {
        const auto now = time(nullptr);
        number = folder ? tree.AddFolder(parent, name, kBookmarkEnd, now)
                        : tree.Add({url, name}, parent, kBookmarkEnd, now);
        if (!number) return 0;
    } else {
        // Move first: a cycle or an overly deep destination must also
        // leave the title, URL, tags and keyword request data unchanged.
        if (tree.Parent(number)->id != parent && !tree.Move(number, parent, kBookmarkEnd)) return 0;
        tree.Edit(number, name, url);
    }
    tree.SetMetadata(number, std::move(metadata));
    [self bookmarksChanged];
    return number;
}

- (BOOL)moveBookmark:(int64_t)number parent:(int64_t)parent position:(NSInteger)position
{
    if (!_writable || !_profile.bookmarks.Move(number, parent, position < 0 ? kBookmarkEnd : size_t(position))) return NO;
    [self bookmarksChanged];
    return YES;
}

- (BOOL)placeBookmark:(SummitPage *)page parent:(int64_t)parent position:(NSInteger)position
{
    auto record = Record(page);
    if (!_writable || WebActionURL(record.url).empty() || SyncAuthorizationURL(record.url)) return NO;
    auto& tree = _profile.bookmarks;
    if (const auto* item = tree.FindURL(record.url))
        return [self moveBookmark:item->id parent:parent position:position];
    if (!tree.Add(record, parent, position < 0 ? kBookmarkEnd : size_t(position), time(nullptr))) return NO;
    [self bookmarksChanged];
    return YES;
}

- (NSUInteger)bookmarkTabs:(NSArray<SummitPage *> *)pages folder:(NSString *)name
{
    if (!_writable) return 0;
    auto& tree = _profile.bookmarks;
    const auto now = time(nullptr);
    int64_t folder = 0;
    NSUInteger added = 0;
    for (SummitPage *page in pages) {
        auto record = Record(page);
        if (WebActionURL(record.url).empty() || SyncAuthorizationURL(record.url)) continue;
        if (!folder) folder = tree.AddFolder(kOtherBookmarksFolder, Native(name), kBookmarkEnd, now);
        // Save one entry per tab. Existing bookmarks keep their locations.
        if (!folder || !tree.Add(record, folder, kBookmarkEnd, now)) break;
        ++added;
    }
    if (added) [self bookmarksChanged];
    else if (folder) tree.Remove(folder);
    return added;
}

- (BOOL)deleteBookmark:(int64_t)number
{
    if (!_writable || !_profile.bookmarks.Parent(number)) return NO;
    _beforeDeletion = _profile.bookmarks;
    if (!_profile.bookmarks.Remove(number)) { _beforeDeletion.reset(); return NO; }
    _bookmarkRoots = nil;
    [self save];
    return YES;
}

- (BOOL)canUndoBookmarkDeletion { return _beforeDeletion.has_value(); }
- (BOOL)undoBookmarkDeletion
{
    if (!_writable || !_beforeDeletion) return NO;
    _profile.bookmarks = std::move(*_beforeDeletion);
    [self bookmarksChanged];
    return YES;
}

- (void)toggleBookmark:(SummitPage *)page
{
    if (auto* item = _profile.bookmarks.FindURL(Record(page).url)) [self deleteBookmark:item->id];
    else [self placeBookmark:page parent:kBookmarksBarFolder position:-1];
}

- (NSURL *)copyPath:(NSString *)identifier
{
    if (!_copies || !IsReadingListID(Native(identifier))) return nil;
    return [_copies URLByAppendingPathComponent:[identifier stringByAppendingString:@".pdf"]];
}
- (void)discardCopy:(NSString *)identifier
{
    [_captures removeObjectForKey:identifier];
    auto file = [self copyPath:identifier];
    if (file && ReadingFolder(_copies)) unlink(file.fileSystemRepresentation);
}
- (NSString *)readLater:(SummitPage *)page
{
    auto record = Record(page);
    if (!_writable || SyncAuthorizationURL(record.url)) return nil;
    std::vector<std::string> dropped;
    auto identifier = AddToReadingList(_profile.readingList, record.url, record.title, time(nullptr), &dropped);
    for (auto& id : dropped) [self discardCopy:String(id)];
    if (identifier.empty()) return nil;
    [self save];
    return String(identifier);
}
- (SummitOfflineCapture *)beginCopy:(NSString *)identifier address:(NSString *)address privateMode:(BOOL)hidden
{
    if (!_writable || !ReadingListArchiveTarget(_profile.readingList, Native(identifier), Native(address), hidden))
        return nil;
    auto capture = [[SummitOfflineCapture alloc] initWithID:identifier address:address folder:_copies];
    [_captures setObject:capture forKey:identifier];
    return capture;
}
- (BOOL)finishCopy:(SummitOfflineCapture *)capture
{
    if ([_captures objectForKey:capture.identifier] != capture) return NO;
    [_captures removeObjectForKey:capture.identifier];
    auto* item = ReadingListArchiveTarget(_profile.readingList, Native(capture.identifier), Native(capture.address), false);
    if (!item || ![capture publish:[self copyPath:capture.identifier]]) return NO;
    item->archived = time(nullptr);
    [self save];
    return YES;
}
- (NSURL *)offlineFile:(NSString *)address
{
    const auto* item = FindReadingListURL(_profile.readingList, Native(address));
    if (!item || !item->archived || !ReadingFolder(_copies)) return nil;
    auto file = [self copyPath:String(item->id)];
    auto info = [file resourceValuesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey, NSURLFileSizeKey] error:nil];
    return [info[NSURLIsRegularFileKey] boolValue] && ![info[NSURLIsSymbolicLinkKey] boolValue]
        && [info[NSURLFileSizeKey] unsignedLongLongValue] <= 32 * 1024 * 1024 ? file : nil;
}
- (void)removeCopy:(NSString *)address
{
    if (auto* found = FindReadingListURL(_profile.readingList, Native(address))) {
        [self discardCopy:String(found->id)];
        FindReadingListItem(_profile.readingList, found->id)->archived = 0;
        [self save];
    }
}
- (BOOL)unread:(NSString *)address
{
    const auto* item = FindReadingListURL(_profile.readingList, Native(address));
    return item && !item->read;
}
- (void)markReading:(NSString *)address read:(BOOL)read
{
    if (auto* found = FindReadingListURL(_profile.readingList, Native(address))) {
        FindReadingListItem(_profile.readingList, found->id)->read = read ? time(nullptr) : 0;
        [self save];
    }
}
- (void)removeReading:(NSString *)url
{
    auto address = Native(url);
    std::erase_if(_profile.readingList, [&](const auto& item) {
        if (!SameReadingListPage(item.url, address)) return false;
        [self discardCopy:String(item.id)];
        return true;
    });
    [self save];
}
- (double)zoom:(NSString *)url
{
    auto it = _profile.siteZoom.find(ZoomKey(Native(url)));
    return it == _profile.siteZoom.end() ? 1 : it->second;
}
- (double)adjustZoom:(NSString *)url current:(double)value direction:(NSInteger)direction remember:(BOOL)remember
{
    auto zoom = direction ? NextZoomLevel(value, int(direction)) : 1.;
    auto key = ZoomKey(Native(url));
    if (remember && !key.empty()) {
        if (IsDefaultZoom(zoom)) _profile.siteZoom.erase(key);
        else _profile.siteZoom[key] = zoom;
        [self save];
    }
    return zoom;
}
- (NSDictionary<NSString *, NSString *> *)engines
{
    auto result = [NSMutableDictionary<NSString *, NSString *> dictionary];
    for (auto& engine : SearchEngines()) result[String(engine.id)] = String(engine.name);
    return result;
}
- (SummitTweak *)tweakForAddress:(NSString *)address
{
    auto url = Native(address);
    auto host = PageTweakHost(url);
    if (host.empty() || SyncAuthorizationURL(url)) return nil;
    auto found = _profile.pageTweaks.find(host);
    return [[SummitTweak alloc] initWithHost:String(host)
        value:found == _profile.pageTweaks.end() ? PageTweak{} : found->second];
}
- (NSString *)saveTweak:(SummitTweak *)value replacing:(SummitTweak *)original privateMode:(BOOL)hidden
{
    if (hidden || !_writable) return @"This tab cannot save site settings.";
    auto host = Native(original.host);
    if (host.empty() || ![value.host isEqual:original.host]) return @"Choose a web page first.";
    auto& tweaks = _profile.pageTweaks;
    auto found = tweaks.find(host);
    if (found == tweaks.end() ? !original.empty : found->second != [original value])
        return @"Site settings changed. Reopen Page Tweaks to see them.";
    if ([value value] == [original value]) return @"";
    if (value.empty) tweaks.erase(host);
    else {
        if (found == tweaks.end() && tweaks.size() >= kMaximumPageTweaks)
            return @"There are too many sites. Reset a site first.";
        tweaks[host] = [value value];
    }
    [self save];
    return @"";
}

- (NSArray<SummitEngine *> *)customEngines
{
    auto items = [NSMutableArray<SummitEngine *> array];
    for (const auto& [id, engine] : _profile.customEngines)
        [items addObject:[[SummitEngine alloc] initWithEngine:engine]];
    return [items sortedArrayUsingComparator:^NSComparisonResult(SummitEngine *a, SummitEngine *b) {
        return [a.name localizedStandardCompare:b.name];
    }];
}
- (NSString *)saveEngine:(SummitEngine *)original name:(NSString *)name keyword:(NSString *)keyword
    address:(NSString *)address suggestions:(NSString *)suggestions
{
    // Other windows or sync may have changed the record while the editor was open.
    if (original && ![original matches:_profile.customEngines])
        return @"This search engine has changed or was removed. Reopen it in Settings.";
    auto problem = _profile.SaveCustomEngine({ Native(original.identifier), Native(name), Native(keyword),
        Native(address), Native(suggestions) });
    if (problem.empty()) [self save];
    return String(problem);
}
- (BOOL)removeEngine:(SummitEngine *)original
{
    if (![original matches:_profile.customEngines] || !_profile.RemoveCustomEngine(Native(original.identifier))) return NO;
    [self save];
    return YES;
}
- (SummitSiteSearch *)siteSearch:(NSString *)typed privateMode:(BOOL)hidden
{
    return [[SummitSiteSearch alloc] initWithText:typed hidden:hidden profile:_profile];
}
- (NSString *)searchEngine { return String(_profile.searchEngine); }
- (void)setSearchEngine:(NSString *)value
{
    _profile.ChooseSearchEngine(Native(value));
    _profile.ApplySearchSettings();
    [self save];
}
- (NSString *)privateEngine { return String(_profile.privateSearchEngine); }
- (void)setPrivateEngine:(NSString *)value
{
    _profile.privateSearchEngine = Native(value);
    _profile.ApplySearchSettings();
    [self save];
}
- (NSString *)memorySaver { return String(_profile.memorySaver); }
- (void)setMemorySaver:(NSString *)mode
{
    _pressure = memory::Pressure::None;
    _profile.memorySaver = memory::ModeName(memory::ParseMode(Native(mode)));
    [self save];
}

- (NSString *)memorySummary
{
    auto budget = DeviceBudget(_profile);
    if (!budget.awake) return @"Summit will not unload tabs automatically.";
    return String("Above " + std::to_string(budget.awake) + " loaded tabs, Summit can unload background pages after "
        + energy::UnloadLabel(int(budget.idle / 60000)) + ". When memory is low it can act sooner.");
}

- (NSArray<NSString *> *)keepAwakeSites
{
    auto sites = [NSMutableArray array];
    for (const auto& site : _profile.keepAwakeSites) [sites addObject:String(site)];
    return sites;
}

- (BOOL)saveKeepAwakeSites:(NSString *)sites
{
    std::string invalid;
    auto list = energy::SiteList(Native(sites), &invalid);
    if (!invalid.empty()) return NO;
    _profile.keepAwakeSites = std::move(list);
    [self save];
    return YES;
}

- (BOOL)keepAwake:(NSString *)address { return energy::KeepAwake(_profile.keepAwakeSites, Native(address)); }
+ (NSString *)editedFormScript { return String(energy::kEditedFormScript); }

#if TARGET_OS_OSX
- (BOOL)busyTabWarnings { return _profile.busyTabWarnings; }
- (void)setBusyTabWarnings:(BOOL)value { _profile.busyTabWarnings = value; [self save]; }

+ (uint64_t)footprint:(int32_t)process
{
    rusage_info_v2 info { };
    if (process <= 0 || proc_pid_rusage(process, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t *>(&info))) return 0;
    return info.ri_phys_footprint;
}
#endif

- (NSArray<NSNumber *> *)idlePages:(NSArray<SummitMemoryTab *> *)pages now:(int64_t)now
    used:(uint64_t)used warning:(NSInteger)warning
{
    std::vector<memory::Tab> tabs;
    for (SummitMemoryTab *page in pages) {
        memory::Tab item;
        item.tab.id = tabs.size();
        item.tab.url = Native(page.address);
        item.tab.lastUsed = page.lastUsed;
        item.tab.busy = page.busy;
        item.tab.offTheRecord = page.privateMode;
        item.pinned = page.pinned;
        item.memory = page.bytes;
        item.audibleUntil = page.audibleUntil;
        item.reopened = page.reopened;
        item.switches = page.switches;
        tabs.push_back(std::move(item));
    }
    const auto budget = DeviceBudget(_profile);
    _pressure = memory::PressureOf(used, budget, _pressure);
    auto pressure = _pressure;
    if (warning) {
        pressure = warning >= 2 || pressure == memory::Pressure::Hard ? memory::Pressure::Hard : memory::Pressure::Soft;
        used = 0; // The OS reports severity without a shortage in bytes.
    }
    auto result = [NSMutableArray array];
    for (auto index : memory::TabsToUnload(tabs, now, used, budget, pressure, _profile.keepAwakeSites))
        [result addObject:@(index)];
    return result;
}

- (BOOL)recentTabOrder { return _profile.recentTabOrder; }
- (BOOL)pullToReload { return _profile.pullToReload; }
- (void)setPullToReload:(BOOL)value { _profile.pullToReload = value; [self save]; }
- (BOOL)mayPullInFullScreen:(BOOL)fullScreen selecting:(BOOL)selecting loading:(BOOL)loading
{
    return MayPullToReload({ _profile.pullToReload, bool(fullScreen), bool(selecting), bool(loading) });
}
+ (double)pullSign:(double)distance { return PullSign(distance); }
+ (BOOL)pullReloads:(double)distance { return PullReloads(distance); }
- (BOOL)newTabsNextToCurrent { return _profile.tabPreferences.newTabsNextToCurrent; }
- (BOOL)smallWindowsAbove { return _profile.smallWindowsAbove; }
- (void)setSmallWindowsAbove:(BOOL)value { _profile.smallWindowsAbove = value; [self save]; }
- (void)setNewTabsNextToCurrent:(BOOL)value { _profile.tabPreferences.newTabsNextToCurrent = value; [self save]; }
- (BOOL)returnToOpener { return _profile.tabPreferences.returnToOpener; }
- (void)setReturnToOpener:(BOOL)value { _profile.tabPreferences.returnToOpener = value; [self save]; }
- (NSString *)switchToOpen { return String(SwitchToOpenName(ParseSwitchToOpen(_profile.tabPreferences.switchToOpen))); }
- (void)setSwitchToOpen:(NSString *)value
{
    _profile.tabPreferences.switchToOpen = SwitchToOpenName(ParseSwitchToOpen(Native(value)));
    [self save];
}
- (void)setRecentTabOrder:(BOOL)value { _profile.recentTabOrder = value; [self save]; }
- (BOOL)hoverCards { return _profile.tabPreferences.hoverCards; }
- (void)setHoverCards:(BOOL)value { _profile.tabPreferences.hoverCards = value; [self save]; }
- (BOOL)switcherCards { return _profile.tabPreferences.switcherCards; }
- (void)setSwitcherCards:(BOOL)value { _profile.tabPreferences.switcherCards = value; [self save]; }
- (BOOL)addressInSidebar { return _profile.addressInSidebar; }
- (void)setAddressInSidebar:(BOOL)value { _profile.addressInSidebar = value; [self save]; }
- (BOOL)sidebarRight { return _profile.sidebarSide == "right"; }
- (void)setSidebarRight:(BOOL)value { _profile.sidebarSide = value ? "right" : "left"; [self save]; }
- (BOOL)verticalTabs { return _profile.verticalTabs; }
- (BOOL)compactMode { return _profile.compactMode; }
- (void)setCompactMode:(BOOL)value { _profile.compactMode = value; [self save]; }
- (void)setVerticalTabs:(BOOL)value { _profile.verticalTabs = value; [self save]; }
- (BOOL)verticalTabsCollapsed { return _profile.verticalTabsCollapsed; }
- (void)setVerticalTabsCollapsed:(BOOL)value { _profile.verticalTabsCollapsed = value; [self save]; }
- (NSInteger)verticalTabsWidth { return _profile.verticalTabsWidth; }
- (void)setVerticalTabsWidth:(NSInteger)value { _profile.verticalTabsWidth = int(value); [self save]; }
- (BOOL)restoreSession { return _profile.restoreSession; }
- (void)setRestoreSession:(BOOL)value
{
    _profile.restoreSession = value;
    if (!value) _profile.windows.clear();
    [self save];
}
- (BOOL)removeTracking { return _profile.removeTrackingParameters; }
- (void)setRemoveTracking:(BOOL)value { _profile.removeTrackingParameters = value; [self save]; }
- (BOOL)skipRedirects { return _profile.skipTrackingRedirects; }
- (void)setSkipRedirects:(BOOL)value { _profile.skipTrackingRedirects = value; [self save]; }
- (BOOL)httpsOnly { return _profile.httpsOnly; }
- (void)setHttpsOnly:(BOOL)value { _profile.httpsOnly = value; [self save]; }
- (BOOL)blockTrackers { return _profile.contentBlocking != "off"; }
- (void)setBlockTrackers:(BOOL)value { _profile.contentBlocking = value ? "standard" : "off"; [self save]; }
- (BOOL)allowAutoplay { return _profile.autoplay == "allow"; }
- (void)setAllowAutoplay:(BOOL)value { _profile.autoplay = value ? "allow" : "block-audio"; [self save]; }
@end

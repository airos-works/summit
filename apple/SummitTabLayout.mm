#import "SummitTabLayout.h"
#include "core/WindowTabs.h"
#include "core/ChangeStack.h"
#include "core/TabSelection.h"
#include "core/TabHygiene.h"
#include "core/Spaces.h"
#include "core/SpaceSwipe.h"
#include <chrono>

using namespace summit;

namespace {
struct Arrangement {
    WindowTabs tabs;
    NSDictionary<NSNumber *, SummitTabAttributes *> *attributes;
};

std::vector<int64_t> Numbers(NSArray<NSNumber *> *values)
{
    std::vector<int64_t> result;
    for (NSNumber *value in values) result.push_back(value.longLongValue);
    return result;
}

NSArray<NSNumber *> *Array(const std::vector<int64_t>& ids)
{
    auto result = [NSMutableArray<NSNumber *> array];
    for (auto id : ids) [result addObject:@(id)];
    return result;
}

TileRect Area(CGSize size) { return { 0, 0, float(size.width) - 1, float(size.height) - 1 }; }
CGRect Bounds(TileRect r) { return CGRectMake(r.left, r.top, r.Width(), r.Height()); }
}

@implementation SummitSpaceSwipe {
    SpaceSwipe _swipe;
}
- (NSInteger)moveX:(double)x y:(double)y precise:(BOOL)precise milliseconds:(int64_t)milliseconds
{
    return _swipe.Moved(x, y, precise, milliseconds);
}
- (BOOL)sideways { return _swipe.Sideways(); }
- (void)end { _swipe.Ended(); }
@end

@implementation SummitTabRow
@end
@implementation SummitTileDrop
- (instancetype)initAtPoint:(CGPoint)point size:(CGSize)size
{
    if (!(self = [super init])) return nil;
    auto area = Area(size);
    auto side = TileDropSide(area, point.x, point.y);
    switch (side) {
    case TileSide::Left: _edge = @"left"; break;
    case TileSide::Right: _edge = @"right"; break;
    case TileSide::Top: _edge = @"top"; break;
    case TileSide::Bottom: _edge = @"bottom"; break;
    }
    _frame = Bounds(TileDropRect(area, side));
    return self;
}
@end

@implementation SummitPane
@end

@implementation SummitTabAttributes
- (instancetype)initWithSpace:(NSString *)space name:(NSString *)name icon:(NSString *)icon
{
    if ((self = [super init])) {
        _space = [space copy];
        _name = [name copy];
        _icon = [icon copy];
    }
    return self;
}
@end

@implementation SummitTabLayout {
    WindowTabs _model;
    uint64_t _arrangementVersion;
    ChangeStack<Arrangement> _changes;
    std::map<int64_t, uint64_t> _selected;
    uint64_t _selectionOrder;
    RecentTabCycle<int64_t> _cycle;
    OpenerReturn _opener;
}

- (WindowTabs&)model { return _model; }
- (uint64_t)arrangementVersion { return _arrangementVersion; }
- (SummitTabLayout *)arrangementSnapshot
{
    auto snapshot = [SummitTabLayout new];
    snapshot->_model = _model;
    return snapshot;
}
- (void)restoreArrangement:(SummitTabLayout *)snapshot
{
    ++_arrangementVersion;
    _model.RestoreArrangement(snapshot->_model);
}
+ (int64_t)nextID { return TabStrip::NewGroupID(); }
+ (NSArray<NSNumber *> *)highlight:(NSArray<NSNumber *> *)members active:(int64_t)active
    target:(int64_t)target selected:(BOOL)selected
{
    return Array(UpdateTabHighlight(Numbers(members), active, target, bool(selected), false, true));
}
+ (NSString *)addressLines:(NSArray<NSString *> *)addresses
{
    std::vector<std::string> urls;
    for (NSString *address in addresses) urls.emplace_back(address.UTF8String);
    return @(AddressLines(urls).c_str());
}

- (void)sync:(NSArray<NSNumber *> *)tabs pins:(NSArray<NSNumber *> *)pins
{
    auto& strip = _model.strip;
    const auto pinned = Numbers(pins);
    std::map<int64_t, TabStrip::Tab> old;
    for (auto item : strip.tabs) old.emplace(item.id, item);
    strip.tabs.clear();
    for (auto id : Numbers(tabs)) {
        auto item = old[id];
        item.id = id;
        item.pinned = std::find(pinned.begin(), pinned.end(), id) != pinned.end();
        strip.tabs.push_back(item);
        old.erase(id);
    }
    for (auto& [id, unused] : old) {
        _model.Untile(id);
        _opener.Forget(id);
        _selected.erase(id);
    }
    std::stable_partition(strip.tabs.begin(), strip.tabs.end(), [](const auto& item) { return item.pinned; });
    strip.Normalize();
}

- (void)opened:(int64_t)child from:(int64_t)opener { _opener.Opened(child, opener); }
- (void)selected:(int64_t)tab
{
    _opener.Selected(tab);
    _selected[tab] = ++_selectionOrder;
}
- (int64_t)preferredTab:(NSArray<NSNumber *> *)candidates favorites:(NSArray<NSNumber *> *)favorites
{
    std::vector<SpaceCandidate> choices;
    for (NSNumber *number in candidates) {
        auto it = _selected.find(number.longLongValue);
        choices.push_back({number.longLongValue, it == _selected.end() ? 0 : it->second, bool([favorites containsObject:number])});
    }
    return PreferredSpaceTab(choices);
}
- (int64_t)openerAfterClosing:(int64_t)tab enabled:(BOOL)enabled { return _opener.AfterClose(tab, enabled); }

- (NSString *)undoName { return @(_changes.UndoName().c_str()); }
- (NSString *)redoName { return @(_changes.RedoName().c_str()); }
- (void)noteChange:(NSString *)name
{
    ++_arrangementVersion;
    using namespace std::chrono;
    _changes.Changed({_model, _tabAttributes}, name.UTF8String, duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
- (NSDictionary<NSNumber *, SummitTabAttributes *> *)restoreChange:(BOOL)redo
{
    auto target = redo ? _changes.Redo({_model, _tabAttributes}) : _changes.Undo({_model, _tabAttributes});
    if (!target) return @{};
    ++_arrangementVersion;
    _model.RestoreArrangement(std::move(target->tabs));
    // Do not resurrect closed tabs or roll profile-owned pins back to
    // their former spaces. The window resolves deleted destinations.
    auto changes = [NSMutableDictionary<NSNumber *, SummitTabAttributes *> dictionary];
    for (NSNumber *number in target->attributes) {
        auto* tab = _model.strip.Find(number.longLongValue);
        auto current = _tabAttributes[number];
        if (!tab || !current) continue;
        auto saved = target->attributes[number];
        auto space = tab->pinned ? current.space : saved.space;
        if ([space isEqual:current.space] && [saved.name isEqual:current.name] && [saved.icon isEqual:current.icon]) continue;
        changes[number] = [[SummitTabAttributes alloc] initWithSpace:space name:saved.name icon:saved.icon];
    }
    return changes;
}
- (void)leaveSplitForSpace:(int64_t)tab
{
    [self noteChange:@"Move Tab to Space"];
    _model.Untile(tab);
}
- (void)clearChanges { ++_arrangementVersion; _changes.Clear(); }
- (BOOL)moveGroup:(SummitGroupMove)move
{
    auto next = _model;
    if (!next.DropGroup(move.group, { move.tab, move.after, move.into })) return NO;
    [self noteChange:@"Move Group"];
    _model = std::move(next);
    return YES;
}
- (void)didTransfer:(NSArray<NSNumber *> *)numbers to:(SummitTabLayout *)destination
{
    ++_arrangementVersion;
    ++destination->_arrangementVersion;
    for (NSNumber *number in numbers) {
        _opener.Forget(number.longLongValue);
        _selected.erase(number.longLongValue);
    }
    _cycle.Cancel();
    destination->_cycle.Cancel();
}
- (BOOL)transferGroup:(SummitGroupMove)move tabs:(NSArray<NSNumber *> *)numbers to:(SummitTabLayout *)destination
{
    if (!_model.TransferGroupTo(destination->_model, move.group, Numbers(numbers), { move.tab, move.after, move.into })) return NO;
    [self didTransfer:numbers to:destination];
    return YES;
}
- (BOOL)transfer:(NSArray<NSNumber *> *)numbers to:(SummitTabLayout *)destination
    unpin:(NSArray<NSNumber *> *)unpin keepGroups:(BOOL)keepGroups
{
    if (!_model.TransferTo(destination->_model, Numbers(numbers), Numbers(unpin), keepGroups)) return NO;
    [self didTransfer:numbers to:destination];
    return YES;
}

- (NSArray<NSNumber *> *)cycleOrder { return Array(_cycle.Order()); }
- (int64_t)cycleCurrent { return _cycle.Current(); }
- (void)stepCycle:(NSArray<NSNumber *> *)eligible reverse:(BOOL)reverse { _cycle.Step(Numbers(eligible), reverse); }
- (int64_t)finishCycle:(NSArray<NSNumber *> *)eligible { return _cycle.Finish(Numbers(eligible)); }
- (void)cancelCycle { _cycle.Cancel(); }

+ (NSArray<NSNumber *> *)duplicateTabs:(NSArray<NSNumber *> *)tabs addresses:(NSArray<NSString *> *)addresses
    fixed:(NSArray<NSNumber *> *)fixed recent:(NSArray<NSNumber *> *)recent
{
    if (tabs.count != addresses.count || tabs.count != fixed.count) return @[];
    std::vector<HygieneTab> items;
    for (NSUInteger i = 0; i < tabs.count; ++i) {
        HygieneTab item;
        item.id = tabs[i].longLongValue;
        item.url = addresses[i].UTF8String;
        item.shown = fixed[i].boolValue;
        auto position = [recent indexOfObject:tabs[i]];
        if (position != NSNotFound) item.lastUsed = recent.count - position;
        items.push_back(std::move(item));
    }
    return Array(DuplicateTabs(items));
}

- (BOOL)tidy:(NSArray<NSNumber *> *)tabs addresses:(NSArray<NSString *> *)addresses
    titles:(NSArray<NSString *> *)titles fixed:(NSArray<NSNumber *> *)fixed
{
    if (tabs.count != addresses.count || tabs.count != titles.count || tabs.count != fixed.count) return NO;
    std::vector<TidyTab> items;
    for (NSUInteger i = 0; i < tabs.count; ++i) {
        items.push_back({ tabs[i].longLongValue, addresses[i].UTF8String, titles[i].UTF8String, 0, bool(fixed[i].boolValue) });
    }
    auto next = _model;
    if (!next.Tidy(std::move(items))) return NO;
    [self noteChange:@"Tidy Tabs"];
    _model = std::move(next);
    return YES;
}

- (NSArray<NSNumber *> *)order
{
    auto result = [NSMutableArray<NSNumber *> array];
    for (auto& tab : _model.strip.tabs) [result addObject:@(tab.id)];
    return result;
}

- (SummitTabRow *)row:(int64_t)number header:(BOOL)header
{
    auto row = [SummitTabRow new];
    row.header = header;
    row.number = number;
    auto& strip = _model.strip;
    if (header) {
        if (auto* group = strip.FindGroup(number)) {
            row.title = @(group->title.c_str());
            row.path = @(strip.FullTitle(number).c_str());
            row.color = @(group->color.c_str());
            row.rgb = FindGroupColor(group->color).rgb;
            row.collapsed = group->collapsed;
            row.parent = group->parent;
            row.count = strip.Members(number).size();
            row.depth = NSInteger(strip.Path(number).size()) - 1;
        }
    }
    return row;
}

- (NSArray<SummitTabRow *> *)rows:(NSArray<NSNumber *> *)visible selected:(int64_t)selected
{
    auto ids = Numbers(visible);
    std::set<int64_t> kept(ids.begin(), ids.end());
    auto strip = _model.strip;
    std::erase_if(strip.tabs, [&](auto& item) { return !kept.contains(item.id); });
    auto result = [NSMutableArray<SummitTabRow *> array];
    for (auto& tab : strip.tabs) if (tab.pinned) [result addObject:[self row:tab.id header:NO]];
    for (auto& item : strip.Rows(selected)) {
        auto row = [self row:item.id header:item.header];
        row.depth = item.depth;
        row.count = item.tabs;
        [result addObject:row];
    }
    return result;
}

- (NSArray<SummitTabRow *> *)groups:(NSArray<NSNumber *> *)visible
{
    auto ids = Numbers(visible);
    std::set<int64_t> kept(ids.begin(), ids.end());
    auto result = [NSMutableArray<SummitTabRow *> array];
    for (auto& group : _model.strip.groups) {
        auto members = _model.strip.Members(group.id);
        auto count = std::count_if(members.begin(), members.end(), [&](auto id) { return kept.contains(id); });
        if (count) {
            auto row = [self row:group.id header:YES];
            row.count = count;
            [result addObject:row];
        }
    }
    return result;
}
- (int64_t)groupOf:(int64_t)tab
{
    auto* item = _model.strip.Find(tab);
    return item ? item->group : 0;
}
- (NSArray<NSNumber *> *)members:(int64_t)group { return Array(_model.strip.Members(group)); }
- (int64_t)groupTabs:(NSArray<NSNumber *> *)tabs into:(int64_t)group title:(NSString *)title parent:(int64_t)parent
{
    [self noteChange:@"Group Tabs"];
    return _model.strip.AddToGroup(Numbers(tabs), group, title.UTF8String, {}, parent);
}
- (void)ungroup:(int64_t)tab { [self noteChange:@"Remove from Group"]; _model.strip.Ungroup({tab}); }
- (void)dissolve:(int64_t)group { [self noteChange:@"Ungroup"]; _model.strip.Dissolve(group); }
- (void)rename:(int64_t)group title:(NSString *)title { [self noteChange:@"Rename Group"]; _model.strip.SetTitle(group, title.UTF8String); }
- (void)color:(int64_t)group name:(NSString *)color { [self noteChange:@"Group Color"]; _model.strip.SetColor(group, color.UTF8String); }
- (void)collapse:(int64_t)group state:(BOOL)state { [self noteChange:@"Collapse Group"]; _model.strip.SetCollapsed(group, state); }
- (BOOL)canNest:(int64_t)group inside:(int64_t)parent { return _model.strip.CanPutGroup(group, parent); }
- (void)nest:(int64_t)group inside:(int64_t)parent { [self noteChange:@"Move Group"]; _model.strip.PutGroup(group, parent); }
- (void)move:(int64_t)tab relativeTo:(int64_t)other after:(BOOL)after
{
    if (tab == other || !_model.strip.Find(other)) return;
    [self noteChange:@"Move Tab"];
    if (_model.strip.Drop(tab, _model.strip.Index(other) + (after ? 1 : 0), [self groupOf:other])) _model.Untile(tab);
}

- (BOOL)tile:(NSArray<NSNumber *> *)tabs arrangement:(NSString *)arrangement
{
    auto style = ParseTileArrangement(arrangement.UTF8String);
    auto next = _model;
    if (!style || !next.Tile(Numbers(tabs), *style)) return NO;
    [self noteChange:@"Tile Tabs"];
    _model = std::move(next);
    return YES;
}
- (BOOL)join:(int64_t)tab anchor:(int64_t)anchor edge:(NSString *)edge
{
    std::optional<TileSide> side;
    if ([edge isEqual:@"left"]) side = TileSide::Left;
    if ([edge isEqual:@"right"]) side = TileSide::Right;
    if ([edge isEqual:@"top"]) side = TileSide::Top;
    if ([edge isEqual:@"bottom"]) side = TileSide::Bottom;
    auto next = _model;
    if (!next.Join(tab, anchor, side)) return NO;
    [self noteChange:@"Tile Tabs"];
    _model = std::move(next);
    return YES;
}
- (void)untile:(int64_t)number all:(BOOL)all { [self noteChange:@"Untile"]; _model.Untile(number, all); }
- (NSArray<NSNumber *> *)tiles:(int64_t)number
{
    auto* layout = _model.TilingOf(number);
    return layout ? Array(layout->Tabs()) : @[];
}
- (int64_t)neighbor:(int64_t)tab previous:(BOOL)previous
{
    auto* layout = _model.TilingOf(tab);
    return layout ? NextTile(*layout, tab, previous ? -1 : 1) : 0;
}
- (int64_t)pane:(int64_t)tab towards:(NSString *)command
{
    auto* layout = _model.TilingOf(tab);
    if (!layout) return 0;
    if ([command isEqual:@"pane-left"]) return TileTowards(*layout, tab, TileSide::Left);
    if ([command isEqual:@"pane-right"]) return TileTowards(*layout, tab, TileSide::Right);
    if ([command isEqual:@"pane-up"]) return TileTowards(*layout, tab, TileSide::Top);
    if ([command isEqual:@"pane-down"]) return TileTowards(*layout, tab, TileSide::Bottom);
    return 0;
}
- (BOOL)equalize:(int64_t)tab splitter:(int64_t)number size:(CGSize)size
{
    auto* layout = _model.TilingOf(tab);
    if (!layout) return NO;
    auto gaps = TileSplitters(*layout, Area(size), kTileGap);
    if (number >= 0 || number < -int64_t(gaps.size())) return NO;
    auto adjusted = *layout;
    if (!EqualizeTiles(adjusted, gaps[size_t(-number - 1)])) return NO;
    [self noteChange:@"Equalize Tiles"];
    *layout = std::move(adjusted);
    return YES;
}
- (int64_t)follower:(int64_t)tab
{
    auto* layout = _model.TilingOf(tab);
    return layout ? FollowerOf(*layout, tab) : 0;
}
- (void)follow:(int64_t)tab
{
    if (auto* layout = _model.TilingOf(tab)) {
        [self noteChange:@"Follower Mode"];
        layout->leader = layout->leader == tab ? 0 : tab;
        layout->follower = layout->leader ? NextTile(*layout, tab) : 0;
    }
}
- (void)follow:(int64_t)tab withPage:(int64_t)page
{
    auto* layout = _model.TilingOf(tab);
    if (!layout || tab == page || !layout->Contains(page)) return;
    [self noteChange:@"Follower Mode"];
    layout->leader = tab;
    layout->follower = page;
    NormalizeTiling(*layout);
}
- (NSArray<SummitPane *> *)cells:(int64_t)tab
{
    auto* layout = _model.TilingOf(tab);
    if (!layout) return @[];
    auto result = [NSMutableArray<SummitPane *> array];
    for (auto cell : StripCells(*layout).cells) {
        auto item = [SummitPane new];
        item.number = cell.tab;
        item.frame = CGRectMake(cell.left, cell.top, cell.right - cell.left, cell.bottom - cell.top);
        [result addObject:item];
    }
    return result;
}

- (NSArray<SummitPane *> *)panes:(int64_t)tab size:(CGSize)size
{
    auto* layout = _model.TilingOf(tab);
    if (!layout) return @[];
    auto result = [NSMutableArray<SummitPane *> array];
    auto ids = layout->Tabs();
    for (auto frame : TileFrames(*layout, Area(size), kTileGap)) {
        auto item = [SummitPane new];
        item.number = ids[result.count];
        item.frame = Bounds(frame);
        [result addObject:item];
    }
    int64_t number = 0;
    for (auto gap : TileSplitters(*layout, Area(size), kTileGap)) {
        auto item = [SummitPane new];
        item.number = --number;
        item.frame = Bounds(gap.rect);
        item.splitter = YES;
        item.horizontal = gap.Horizontal();
        [result addObject:item];
    }
    return result;
}
- (void)resize:(int64_t)tab splitter:(int64_t)number position:(CGFloat)position size:(CGSize)size
{
    if (auto* layout = _model.TilingOf(tab)) {
        auto gaps = TileSplitters(*layout, Area(size), kTileGap);
        if (number < 0 && number >= -int64_t(gaps.size())) {
            ++_arrangementVersion;
            MoveTileSplitter(*layout, gaps[size_t(-number - 1)], float(position), Area(size), kTileGap, kTileMinimum);
        }
    }
}
@end

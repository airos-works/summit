#import "../apple/SummitCore.h"
#include "TestPosix.h"
#include <filesystem>

#define CHECK(test) do { if (!(test)) { NSLog(@"Failed at line %d: %s", __LINE__, #test); return 1; } } while (0)

int main()
{
    @autoreleasepool {
        auto path = summit::MakeTestFolder("summit-apple");
        CHECK(!path.empty());
        NSURL *folder = [NSURL fileURLWithPath:@(path.c_str()) isDirectory:YES];
#if TARGET_OS_OSX
        @autoreleasepool {
            auto phone = [SummitViewport new];
            CHECK(phone.width == 393 && phone.height == 852 && [phone.userAgent containsString:@"iPhone"]);
            auto rotated = [phone sized:852 height:393];
            CHECK(rotated.device == phone.device && [rotated.userAgent isEqual:phone.userAgent]);
            auto custom = [rotated sized:20 height:9999];
            CHECK(custom.device == -1 && custom.width == 50 && custom.height == 8192 && !custom.userAgent);
            auto tablet = [custom choosingDevice:1];
            CHECK(tablet.width == 820 && tablet.height == 1180 && [tablet.userAgent containsString:@"Macintosh"]);
            CHECK(![tablet choosingAgent:1].userAgent);
            CHECK([[[phone choosingDevice:2] userAgent] containsString:@"Android"]);
            CHECK(phone.width == 393 && rotated.width == 852 && custom.device == -1);
        }
#endif
        @autoreleasepool {
            auto swipe = [SummitSpaceSwipe new];
            CHECK(![swipe moveX:25 y:0 precise:YES milliseconds:1000] && swipe.sideways);
            CHECK([swipe moveX:20 y:1 precise:YES milliseconds:1020] == 1);
            CHECK(![swipe moveX:60 y:0 precise:YES milliseconds:1050]);
            [swipe end];
            CHECK(![swipe moveX:2 y:25 precise:YES milliseconds:1090] && !swipe.sideways);
            CHECK(![swipe moveX:80 y:2 precise:YES milliseconds:1100] && !swipe.sideways);
            [swipe end];
            CHECK([swipe moveX:-1 y:0 precise:NO milliseconds:1600] == -1);
            auto layout = [SummitTabLayout new];
            NSArray *ids = @[@7, @8, @9];
            [layout sync:ids pins:@[@7]];
            auto home = [[SummitTabAttributes alloc] initWithSpace:@"home" name:@"" icon:@""];
            auto work = [[SummitTabAttributes alloc] initWithSpace:@"work" name:@"" icon:@""];
            layout.tabAttributes = @{@7:home, @8:home, @9:home};
            [layout selected:9];
            [layout selected:7];
            CHECK([layout preferredTab:ids favorites:@[@7]] == 9);
            CHECK([layout preferredTab:@[] favorites:@[]] == 0);
            [layout groupTabs:@[@8, @9] into:0 title:@"Related" parent:0];
            CHECK([layout groups:@[@9]].firstObject.count == 1);
            CHECK(([layout tile:@[@8, @9] arrangement:@"side-by-side"]));
            [layout clearChanges];
            [layout leaveSplitForSpace:9];
            layout.tabAttributes = @{@7:home, @8:home, @9:work};
            CHECK(![layout tiles:8].count && [layout.undoName isEqual:@"Move Tab to Space"]);
            auto undo = [layout restoreChange:NO];
            CHECK(undo.count == 1 && [undo[@9].space isEqual:@"home"] && [layout tiles:8].count == 2);
            layout.tabAttributes = @{@7:home, @8:home, @9:home};
            auto redo = [layout restoreChange:YES];
            CHECK(redo.count == 1 && [redo[@9].space isEqual:@"work"] && ![layout tiles:8].count);
            [layout sync:@[@7, @8] pins:@[@7]];
            CHECK(![layout restoreChange:NO].count && ![layout tiles:8].count);
        }
        @autoreleasepool {
            auto layout = [SummitTabLayout new];
            auto original = [[SummitTabAttributes alloc] initWithSpace:@"home" name:@"Old" icon:@"A"];
            auto edited = [[SummitTabAttributes alloc] initWithSpace:@"work" name:@"New" icon:@"B"];
            auto plain = [[SummitTabAttributes alloc] initWithSpace:@"home" name:@"" icon:@""];
            [layout sync:@[@1, @2, @3] pins:@[@1]];
            layout.tabAttributes = @{@1:original, @2:plain, @3:original};
            [layout noteChange:@"Rename Tab"];
            [layout sync:@[@1, @2, @4] pins:@[@1]];
            layout.tabAttributes = @{@1:edited, @2:edited, @4:edited};
            auto undo = [layout restoreChange:NO];
            CHECK(undo.count == 2 && !undo[@3] && !undo[@4]);
            CHECK([undo[@1].space isEqual:@"work"] && [undo[@1].name isEqual:@"Old"] && [undo[@1].icon isEqual:@"A"]);
            CHECK([undo[@2].space isEqual:@"home"] && !undo[@2].name.length && !undo[@2].icon.length);
            if (undo.count != 2) return 1;
            layout.tabAttributes = @{@1:undo[@1], @2:undo[@2], @4:edited};
            auto redo = [layout restoreChange:YES];
            CHECK(redo.count == 2 && [redo[@1].name isEqual:@"New"] && [redo[@2].icon isEqual:@"B"]);
        }
        @autoreleasepool {
            auto layout = [SummitTabLayout new];
            NSArray *ids = @[@21, @22, @23, @24];
            [layout sync:ids pins:@[]];
            auto group = [layout groupTabs:@[@22, @23] into:0 title:@"Team" parent:0];
            CHECK(([layout tile:@[@22, @23] arrangement:@"side-by-side"]));
            [layout collapse:group state:YES];
            [layout clearChanges];
            const auto version = layout.arrangementVersion;
            CHECK((![layout moveGroup:SummitGroupMove { group, 23, true, 0 }]));
            CHECK(layout.arrangementVersion == version && !layout.undoName.length);
            CHECK(([layout moveGroup:SummitGroupMove { group, 21, false, 0 }]));
            CHECK(([layout.order isEqual:@[@22, @23, @21, @24]] && [layout.undoName isEqual:@"Move Group"]));
            [layout restoreChange:NO];
            CHECK([layout.order isEqual:ids] && [layout groups:ids].firstObject.collapsed);
            [layout restoreChange:YES];
            CHECK(([layout.order isEqual:@[@22, @23, @21, @24]] && [layout tiles:22].count == 2));
            auto destination = [SummitTabLayout new];
            [destination sync:@[@25] pins:@[]];
            auto move = SummitGroupMove { group, 25, true, 0 };
            CHECK(![layout transferGroup:move tabs:@[@22] to:destination]);
            CHECK(([layout transferGroup:move tabs:@[@22, @23] to:destination]));
            CHECK(([destination.order isEqual:@[@25, @22, @23]] && [layout.order isEqual:@[@21, @24]]));
            CHECK([destination groups:destination.order].firstObject.collapsed && [destination tiles:23].count == 2);
        }
        @autoreleasepool {
            auto selection = [SummitTabLayout highlight:@[@2] active:2 target:1 selected:YES];
            CHECK([selection isEqualToArray:(@[@2, @1])]);
            selection = [SummitTabLayout highlight:selection active:2 target:2 selected:NO];
            CHECK([selection isEqualToArray:@[@1]]);
            CHECK([[SummitTabLayout highlight:selection active:1 target:1 selected:NO] isEqualToArray:@[@1]]);
            CHECK(([[SummitTabLayout addressLines:@[@"one", @"", @"two"]] isEqualToString:@"one\ntwo"]));
        }
        @autoreleasepool {
            auto address = @"https://user:secret@example.org:8443/order?amount=10";
            auto question = [[SummitResend alloc] initWithAddress:address start:SummitLoadStartPerson visible:NO busy:NO refused:YES];
            CHECK(question.showTab && [question.message containsString:@"example.org:8443"]);
            CHECK(![question.message containsString:@"secret"] && ![question.message containsString:@"amount"]);
            CHECK(![[SummitResend alloc] initWithAddress:address start:SummitLoadStartPage visible:NO busy:NO refused:NO]);
            CHECK(![[SummitResend alloc] initWithAddress:address start:SummitLoadStartPage visible:YES busy:NO refused:YES]);
            CHECK(![[SummitResend alloc] initWithAddress:address start:SummitLoadStartPerson visible:YES busy:YES refused:NO]);
            CHECK(![[SummitResend alloc] initWithAddress:address start:SummitLoadStartAutomatic visible:YES busy:NO refused:NO]);
        }
        @autoreleasepool {
            auto tabsFolder = [folder URLByAppendingPathComponent:@"TabWindows"];
            SummitCore *core = [[SummitCore alloc] initWithFolder:tabsFolder];
            CHECK(core.pullToReload && [core mayPullInFullScreen:NO selecting:NO loading:NO]);
            CHECK(![core mayPullInFullScreen:NO selecting:YES loading:NO]);
            CHECK(![core mayPullInFullScreen:YES selecting:NO loading:NO]);
            CHECK(![core mayPullInFullScreen:NO selecting:NO loading:YES]);
            CHECK([SummitCore pullSign:120] == 64 && ![SummitCore pullReloads:119] && [SummitCore pullReloads:120]);
            core.pullToReload = NO;
            CHECK(![core mayPullInFullScreen:NO selecting:NO loading:NO]);
            core.hoverCards = NO;
            core.switcherCards = NO;
            core.recentTabOrder = YES;
            CHECK(!core.newTabsNextToCurrent && !core.returnToOpener);
            CHECK(!core.smallWindowsAbove);
            core.smallWindowsAbove = YES;
#if TARGET_OS_OSX
            CHECK([SummitCore soundSite:@"file:///tmp/file"].length == 0);
            CHECK(![core muteSite:@"data:text/plain,x" muted:YES privateMode:NO]);
            CHECK(![core muteSite:@"https://example.org" muted:YES privateMode:YES]);
            CHECK(!core.mutedSites.count);
            CHECK([core muteSite:@"https://www.example.org:8443/path" muted:YES privateMode:NO]);
            CHECK([core siteMuted:@"http://example.org/other"]);
            CHECK(![core siteMuted:@"https://video.example.org/"]);
            CHECK([core.mutedSites isEqual:@[@"example.org"]]);
#endif
            CHECK([core.switchToOpen isEqual:@"off"]);
            core.switchToOpen = @"unknown";
            CHECK([core.switchToOpen isEqual:@"off"]);
            core.switchToOpen = @"all";
            auto opened = [SummitOpenTabs new];
            auto link = @"https://example.org/guide#bottom";
            [opened addAddress:link container:7 local:NO lastUsed:4];
            CHECK(![opened findAddress:link container:7 scope:@"window"]);
            CHECK([opened findAddress:link container:7 scope:core.switchToOpen] == 1);
            [opened addAddress:@"https://example.org/guide" container:7 local:YES lastUsed:1];
            CHECK([opened findAddress:link container:7 scope:core.switchToOpen] == 2);
            CHECK(![opened findAddress:link container:8 scope:core.switchToOpen]);
            CHECK(![opened findAddress:@"https://example.org/guide#/page" container:7 scope:core.switchToOpen]);
            core.newTabsNextToCurrent = YES;
            core.returnToOpener = YES;
            CHECK(!core.sidebarRight);
            core.sidebarRight = YES;
            core.verticalTabs = YES;
            core.compactMode = YES;
            core.verticalTabsWidth = 228;
            core.verticalTabsCollapsed = YES;
            auto tabs = [NSMutableArray<SummitPage *> array];
            for (int i = 0; i < 4; ++i) {
                auto url = [NSString stringWithFormat:@"https://example.org/%d", i];
                auto tab = [[SummitPage alloc] initWithAddress:url title:@"Example"];
                tab.space = @"home";
                [tabs addObject:tab];
            }
            tabs[1].tabName = @"  Ideas  ";
            tabs[1].tabIcon = @"🍎";
            auto snapshot = [[SummitWindow alloc] initWithTabs:tabs selected:1];
            snapshot.focus = YES;
            auto secondWindow = [[SummitWindow alloc] initWithTabs:@[tabs.firstObject] selected:0];
            secondWindow.compact = YES;
            auto layout = snapshot.layout;
            // The nearest edge is measured relative to the size of the page.
            // On a wide page the left edge can win even when the top is closer in points.
            auto left = [[SummitTileDrop alloc] initAtPoint:CGPointMake(120, 90) size:CGSizeMake(1000, 300)];
            CHECK([left.edge isEqual:@"left"] && CGRectEqualToRect(left.frame, CGRectMake(0, 0, 500, 300)));
            auto bottom = [[SummitTileDrop alloc] initAtPoint:CGPointMake(600, 280) size:CGSizeMake(1000, 300)];
            CHECK([bottom.edge isEqual:@"bottom"] && CGRectEqualToRect(bottom.frame, CGRectMake(0, 150, 1000, 150)));
            auto ids = snapshot.numbers;
            [layout sync:ids pins:@[]];
            int64_t parent = ids[0].longLongValue, child = ids[1].longLongValue;
            [layout opened:child from:parent];
            [layout selected:child];
            CHECK([layout openerAfterClosing:child enabled:YES] == parent);
            CHECK([layout openerAfterClosing:child enabled:NO] == 0);
            [layout selected:ids[2].longLongValue];
            CHECK([layout openerAfterClosing:child enabled:YES] == 0);
            [layout opened:child from:parent];
            [layout sync:@[ids[1], ids[2]] pins:@[]];
            [layout sync:ids pins:@[]];
            CHECK([layout openerAfterClosing:child enabled:YES] == 0);
            [layout stepCycle:ids reverse:NO];
            CHECK(layout.cycleCurrent == ids[1].longLongValue && [layout.cycleOrder isEqual:ids]);
            [layout stepCycle:ids reverse:YES];
            CHECK([layout finishCycle:ids] == ids[0].longLongValue && layout.cycleCurrent == 0);
            [layout stepCycle:ids reverse:YES];
            CHECK([layout finishCycle:@[ids[0]]] == 0);
            [layout stepCycle:ids reverse:YES];
            [layout cancelCycle];
            CHECK(layout.cycleOrder.count == 0);
            [layout move:ids[0].longLongValue relativeTo:ids[3].longLongValue after:YES];
            CHECK(([layout.order isEqual:@[ids[1], ids[2], ids[3], ids[0]]]));
            [layout move:ids[0].longLongValue relativeTo:ids[1].longLongValue after:NO];
            CHECK([layout.order isEqual:ids]);
            // Tidy is a separate user action. ChangeStack joins events within 100 ms.
            [layout clearChanges];
            CHECK(([layout tidy:ids addresses:@[@"https://site.org/a", @"https://site.org/b", @"", @""]
                titles:@[@"A", @"B", @"C", @"D"] fixed:@[@NO, @NO, @NO, @NO]]));
            CHECK([layout groups:ids].count == 1 && [layout.undoName isEqual:@"Tidy Tabs"]);
            [layout restoreChange:NO];
            CHECK(![layout groups:ids].count);
            [layout restoreChange:YES];
            CHECK([layout groups:ids].count == 1);
            [layout restoreChange:NO];
            auto group = [layout groupTabs:ids into:0 title:@"Work" parent:0];
            auto inner = [layout groupTabs:@[ids[3]] into:0 title:@"Notes" parent:group];
            [layout collapse:inner state:YES];
            CHECK([layout rows:ids selected:ids[1].longLongValue].count == 5);
            CHECK(([[SummitCore openTabs:tabs matching:@"Ideas" limit:3] isEqual:@[@1]]));
            CHECK(([[SummitCore openTabs:tabs matching:@"EXAMPLE" limit:3] isEqual:@[@0, @1, @2]]));
            CHECK(([[SummitCore openTabs:tabs matching:@"example" limit:tabs.count] isEqual:@[@0, @1, @2, @3]]));
            CHECK(([[SummitCore openTabs:tabs matching:@"IDEAS org/1" limit:tabs.count] isEqual:@[@1]]));
            CHECK([[SummitCore speechLanguage:@" fr_CA " text:@"Hello"] isEqual:@"fr-CA"]);
            CHECK(![SummitCore speechLanguage:@"und" text:@""].length);
            CHECK(![SummitCore speechLanguage:@"invalid!" text:@""].length);
            NSString *french = @"La maison se trouve dans la ville de Paris. Le soleil brille sur les arbres du jardin et les enfants jouent dans la rue. Les habitants du village se promènent autour du marché tous les samedis matins.";
            CHECK([[SummitCore speechLanguage:@"mis" text:french] isEqual:@"fr"]);
            auto commands = [core commands:@"split view" available:@[@"split-view"] page:YES privateMode:NO];
            CHECK(commands.count == 1 && [commands[0].identifier isEqual:@"split-view"]);
            CHECK(![core commands:@"next pane" available:@[] page:YES privateMode:NO].count);
            auto calculation = [core commands:@"42 * 3" available:@[] page:NO privateMode:YES].firstObject;
            CHECK([calculation.calculation isEqual:@"126"] && !calculation.preferred && !calculation.createAddress);
            auto quick = [core commands:@"new doc" available:@[] page:NO privateMode:NO].firstObject;
            CHECK([quick.createAddress isEqual:@"https://doc.new"] && !quick.preferred && !quick.calculation);
            auto captureIDs = @[@"capture-visible", @"capture-page"];
            CHECK(![core commands:@"capture" available:captureIDs page:NO privateMode:NO].count);
            CHECK([core commands:@"capture" available:captureIDs page:YES privateMode:YES].count == 2);
            [core pickCommand:@"capture-page" typed:@"capture"];
            CHECK([core commands:@"capture" available:captureIDs page:YES privateMode:NO].firstObject.preferred);
            CHECK(![core commands:@"capture" available:captureIDs page:YES privateMode:YES].firstObject.preferred);
#if TARGET_OS_IOS
            auto privateCommand = [core commands:@"private" available:@[@"new-private-window"] page:NO privateMode:NO].firstObject;
            CHECK([privateCommand.title isEqual:@"New Private Tab"]);
#endif
            CHECK([layout tile:ids arrangement:@"grid"]);
            [layout follow:ids[0].longLongValue withPage:ids[3].longLongValue];
            [layout follow:ids[0].longLongValue withPage:ids[0].longLongValue];
            [layout follow:ids[0].longLongValue withPage:0];
            CHECK([layout follower:ids[0].longLongValue] == ids[3].longLongValue);
            [layout follow:ids[1].longLongValue];
            [layout resize:ids[0].longLongValue splitter:-1 position:260 size:CGSizeMake(1000, 750)];
            [core saveWindows:@[snapshot, secondWindow]];
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            SummitCore *core = [[SummitCore alloc] initWithFolder:[folder URLByAppendingPathComponent:@"TabWindows"]];
            CHECK(!core.pullToReload);
            CHECK(!core.hoverCards && !core.switcherCards && core.recentTabOrder);
            CHECK(core.newTabsNextToCurrent && core.returnToOpener);
            CHECK(core.smallWindowsAbove);
#if TARGET_OS_OSX
            CHECK([core siteMuted:@"https://www.example.org/"]);
            CHECK(![core unmuteHost:@"example.org" privateMode:YES]);
            CHECK([core unmuteHost:@"example.org" privateMode:NO]);
            CHECK(![core siteMuted:@"https://example.org/"]);
            CHECK([core muteSite:@"https://a.example.org" muted:YES privateMode:NO]);
            CHECK([core muteSite:@"https://a.example.org" muted:NO privateMode:NO]);
            CHECK(!core.mutedSites.count);
#endif
            CHECK([core.switchToOpen isEqual:@"all"]);
            CHECK(core.sidebarRight && core.verticalTabs && core.verticalTabsCollapsed && core.verticalTabsWidth == 228);
            auto restored = core.windows.firstObject;
            CHECK(core.compactMode && core.windows.count == 2);
            CHECK(restored.focus && !restored.compact);
            CHECK(!core.windows.lastObject.focus && core.windows.lastObject.compact);
            auto ids = restored.numbers;
            CHECK(ids.count == 4 && restored.selected == 1);
            CHECK([restored.tabs[1].tabName isEqual:@"Ideas"] && [restored.tabs[1].tabIcon isEqual:@"🍎"]);
            auto layout = restored.layout;
            CHECK([layout groups:ids].count == 2);
            CHECK([[layout groups:ids].lastObject.path isEqual:@"Work / Notes"]);
            CHECK([layout groups:ids].lastObject.collapsed);
            CHECK([[layout tiles:ids[2].longLongValue] isEqual:ids]);
            CHECK([layout follower:ids[1].longLongValue] == ids[2].longLongValue);
            auto frames = [layout panes:ids[1].longLongValue size:CGSizeMake(1000, 750)];
            CHECK(frames.count == 7 && frames[4].splitter);
            CHECK((frames[4].horizontal ? frames[4].frame.origin.y : frames[4].frame.origin.x) == 260);
            auto first = ids[0].longLongValue;
            CHECK([layout pane:first towards:@"pane-right"] == ids[1].longLongValue);
            CHECK([layout pane:first towards:@"pane-down"] == ids[2].longLongValue);
            CHECK([layout pane:ids[3].longLongValue towards:@"pane-up"] == ids[1].longLongValue);
            CHECK([layout pane:ids[3].longLongValue towards:@"pane-left"] == ids[2].longLongValue);
            CHECK(![layout pane:first towards:@"pane-left"] && ![layout pane:first towards:@"unknown"]);
            const auto size = CGSizeMake(1000, 750);
            CHECK(![layout equalize:first splitter:0 size:size] && ![layout equalize:first splitter:-4 size:size]);
            CHECK([layout equalize:first splitter:-1 size:size]);
            auto equal = [layout panes:first size:size];
            CHECK(!CGRectEqualToRect(equal[4].frame, frames[4].frame) && [layout.undoName isEqual:@"Equalize Tiles"]);
            auto version = layout.arrangementVersion;
            CHECK(![layout equalize:first splitter:-1 size:size] && version == layout.arrangementVersion);
            [layout restoreChange:NO];
            CHECK(CGRectEqualToRect([layout panes:first size:size][4].frame, frames[4].frame));
            [layout restoreChange:YES];
            CHECK(CGRectEqualToRect([layout panes:first size:size][4].frame, equal[4].frame));
            CHECK([layout follower:ids[1].longLongValue] == ids[2].longLongValue);
        }
        // Imported copies of a URL may have distinct identities and metadata.
        NSURL *library = [folder URLByAppendingPathComponent:@"BookmarkTree"];
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:library];
            auto roots = core.bookmarkRoots;
            CHECK(roots.count == 2 && roots[0].number == 1 && roots[1].number == 2 && core.showBookmarksBar);
            core.showBookmarksBar = NO;
            auto addFolder = [&](int64_t parent, NSString *title) {
                return [core saveBookmark:0 folder:YES parent:parent title:title address:@"" tags:@"" keywords:@"" notes:@""];
            };
            auto work = addFolder(1, @"Work");
            auto maps = addFolder(work, @"Maps");
            CHECK(work && maps && core.bookmarkRoots != roots && roots[0].children.count == 0);
            CHECK(![core saveBookmark:work folder:YES parent:maps title:@"Wrong" address:@"" tags:@"" keywords:@"" notes:@""]);
            CHECK([core.bookmarkRoots[0].children[0].title isEqual:@"Work"]);
            CHECK(![core deleteBookmark:1] && ![core moveBookmark:2 parent:work position:0]);
            NSString *address = @"https://example.org/river";
            auto entry = [core saveBookmark:0 folder:NO parent:maps title:@"River" address:@"example.org/river"
                tags:@"\"red, blue\", hill" keywords:@"ridge" notes:@"Two crossings"];
            CHECK(entry && [[core bookmarkPath:entry] containsString:@"Maps"]);
            CHECK([[[core resolve:@"ridge" privateMode:NO] URL].absoluteString isEqual:address]);
            auto item = [core bookmarkAtAddress:address];
            CHECK(item.number == entry && item.parent == maps && item.web && [item.tags containsString:@"red, blue"]);
            CHECK([item.keywords isEqual:@"ridge"] && [item.notes isEqual:@"Two crossings"]);
            CHECK(![core saveBookmark:entry folder:NO parent:1 title:@"Wrong" address:@"http://127.0.0.1:53682/auth?state=fixture"
                tags:@"" keywords:@"" notes:@""]);
            CHECK([core bookmarkAtAddress:address].parent == maps);
            auto copy = [core saveBookmark:0 folder:NO parent:2 title:@"Copy" address:@"example.org/second" tags:@"" keywords:@"" notes:@""];
            CHECK([core saveBookmark:copy folder:NO parent:2 title:@"Copy" address:address tags:@"" keywords:@"" notes:@""] == copy);
            CHECK(core.bookmarks.count == 2);
            auto page = [[SummitPage alloc] initWithAddress:address title:@"River"];
            [core toggleBookmark:page];
            CHECK(core.bookmarks.count == 1 && [core bookmarkAtAddress:address].number == copy);
            CHECK([core undoBookmarkDeletion] && [core bookmarkAtAddress:address].number == entry);
            CHECK([core deleteBookmark:copy] && core.canUndoBookmarkDeletion);
            CHECK([core placeBookmark:page parent:1 position:0] && ![core undoBookmarkDeletion]);
            CHECK(core.bookmarks.count == 1 && core.bookmarkRoots[0].children[0].number == entry);
            CHECK([core moveBookmark:entry parent:1 position:2] && core.bookmarkRoots[0].children[1].number == entry);
            CHECK([core moveBookmark:entry parent:maps position:-1]);
            CHECK([core deleteBookmark:work] && !core.bookmarks.count && [core undoBookmarkDeletion]);
            CHECK(![core saveBookmark:entry folder:NO parent:2 title:@"Invalid" address:@"javascript:void(0)" tags:@"" keywords:@"" notes:@""]);
            auto smart = [core saveBookmark:0 folder:NO parent:2 title:@"On the river" address:@"place:queryType=1&terms=River"
                tags:@"" keywords:@"" notes:@""];
            CHECK(smart && core.bookmarkRoots[1].children[0].smart);
            CHECK([[core smartResults:smart container:0].firstObject.address isEqual:address]);
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:library];
            auto entry = core.bookmarkRoots[0].children[0].children[0].children.firstObject;
            CHECK(!core.showBookmarksBar && [entry.title isEqual:@"River"] && [entry.notes isEqual:@"Two crossings"]);
            CHECK(!core.canUndoBookmarkDeletion && core.bookmarks.count == 2);
            auto saved = [[SummitPage alloc] initWithAddress:entry.address title:@"Saved again"];
            auto auth = [[SummitPage alloc] initWithAddress:@"http://127.0.0.1:53682/auth?state=fixture" title:@"Auth"];
            CHECK(![core bookmarkTabs:@[auth] folder:@"No pages"]);
            CHECK(core.bookmarkRoots[1].children.count == 1);
            CHECK(([core bookmarkTabs:@[saved, auth, saved] folder:@"Tabs"] == 2));
            auto group = core.bookmarkRoots[1].children.lastObject;
            CHECK([group.title isEqual:@"Tabs"] && group.children.count == 2);
            CHECK([group.children[1].address isEqual:entry.address] && [core bookmarkAtAddress:entry.address].number == entry.number);
            auto ids = @[@1, @2, @3, @4];
            auto urls = @[@"https://example.com/", @"https://example.com", @"https://example.org/", @"https://example.org/"];
            CHECK(([[SummitTabLayout duplicateTabs:ids addresses:urls fixed:@[@NO, @YES, @NO, @NO]
                recent:@[@1, @4, @3]] isEqual:@[@1, @3]]));
        }
        auto liveFolder = [folder URLByAppendingPathComponent:@"LiveFolders"];
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:liveFolder];
            CHECK(core.canEditLiveFolders && core.refreshLiveFolders && core.refreshFeeds && core.connectionsEnabled);
            CHECK(!core.liveFolders.count);
            auto other = [[SummitCore alloc] initWithFolder:liveFolder];
            auto review = [[SummitLiveFolder alloc] initWithOriginal:nil name:@"" gitLab:NO host:@""
                issues:NO filter:SummitLiveFilterReviews query:@"" space:@"home"];
            CHECK(!other.canEditLiveFolders && [other saveLiveFolder:review replacing:nil].length);
            CHECK([review.title isEqual:@"Reviews for Me"] && [review matchesSpace:@""] && ![review matchesSpace:@"another"]);
            CHECK([review.requestAddress hasPrefix:@"https://github.com/search?"] && [review.requestAddress containsString:@"review-requested"]);
            CHECK(![core saveLiveFolder:review replacing:nil].length && core.liveFolders.count == 1);
            CHECK([core saveLiveFolder:review replacing:nil].length && ![core saveLiveFolder:review replacing:review].length);
            auto bad = [[SummitLiveFolder alloc] initWithOriginal:review name:@"" gitLab:YES host:@"bad host"
                issues:YES filter:SummitLiveFilterQuery query:@"group/project" space:@""];
            CHECK(bad.problem.length && !bad.requestAddress.length && [core saveLiveFolder:bad replacing:review].length);
            auto first = [[SummitLiveList alloc] initWithFolder:review];
            CHECK(![first due:100 visible:NO manual:NO] && [first due:100 visible:YES manual:NO]);
            auto answer = [@"{\"payload\":{\"logged_in\":true,\"result_count\":3,\"results\":[{\"number\":42,"
                "\"repo\":{\"repository\":{\"owner_login\":\"example\",\"name\":\"browser\"}},\"state\":\"draft\","
                "\"author_name\":\"Ari\",\"hl_title\":\"Sample <em>item</em>\",\"num_comments\":2}]}}" dataUsingEncoding:NSUTF8StringEncoding];
            auto list = [first reading:200 data:answer at:100];
            CHECK(list.items.count == 1 && list.more == 2 && !first.items.count && !list.message.length);
            auto item = list.items.firstObject;
            CHECK([item.address isEqual:@"https://github.com/example/browser/pull/42"] && [item.title isEqual:@"Sample item"]);
            CHECK([item.state isEqual:@"Draft"] && [item.place isEqual:@"example/browser #42"] && item.comments == 2);
            CHECK(![list due:109 visible:YES manual:YES] && [list due:110 visible:YES manual:YES]);
            CHECK(![list due:399 visible:YES manual:NO] && [list due:400 visible:YES manual:NO]);
            auto retry = [list reading:429 data:NSData.data at:400];
            CHECK(retry.items.count && retry.message.length && ![retry due:700 visible:YES manual:NO]);
            auto signedOut = [retry reading:401 data:NSData.data at:1000];
            CHECK(!signedOut.items.count && !signedOut.more && [signedOut.message containsString:@"Sign in"]);
            CHECK([core collapseLiveFolder:review collapsed:YES] && ![core removeLiveFolder:review]);
            auto saved = core.liveFolders.firstObject;
            CHECK(saved.collapsed && [saved sameListing:review]);
            auto work = [core addSpace:@"Work" container:0];
            auto project = [[SummitLiveFolder alloc] initWithOriginal:saved name:@"  My work  " gitLab:YES
                host:@"https://Forge.Example.com/" issues:YES filter:SummitLiveFilterQuery query:@"team/library/" space:work];
            CHECK(![project sameListing:saved] && [project.title isEqual:@"My work"] && project.collapsed);
            CHECK([project.pageAddress isEqual:@"https://forge.example.com/team/library/-/issues"]);
            CHECK([core saveLiveFolder:project replacing:review].length && ![core saveLiveFolder:project replacing:saved].length);
            CHECK([core removeSpace:work] && [core.liveFolders.firstObject.space isEqual:@"home"]);
            core.refreshLiveFolders = NO;
            core.refreshFeeds = NO;
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:liveFolder];
            CHECK(!core.refreshLiveFolders && !core.refreshFeeds);
            auto saved = core.liveFolders.firstObject;
            CHECK(saved.gitLab && saved.issues && saved.collapsed && [saved.query isEqual:@"team/library"]);
            CHECK([saved matchesSpace:@"home"] && ![saved matchesSpace:@"other"]);
            CHECK(![[SummitLiveList alloc] initWithFolder:saved].items.count);
            CHECK([core removeLiveFolder:saved] && !core.liveFolders.count);
            core.refreshLiveFolders = YES;
            CHECK(core.refreshLiveFolders && !core.refreshFeeds);
        }
        auto feedFolder = [folder URLByAppendingPathComponent:@"FeedReader"];
        auto feedURL = @"https://news.trail.test/rss";
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:feedFolder];
            auto store = core.feeds;
            CHECK(store && ![[SummitCore alloc] initWithFolder:feedFolder].feeds);
            CHECK(![SummitFeedRequest preview:@"file:///report"]);
            CHECK(![SummitFeedRequest preview:@"https://user@news.trail.test/"]);
            CHECK(![SummitFeedRequest preview:@"http://127.0.0.1:53682/auth?state=test"]);
            CHECK([SummitFeedRequest preview:feedURL]);
            CHECK([store importList:NSData.data] == -1);
            auto list = [@"<opml><body><outline text='Outdoors'><outline text='Trails' xmlUrl='https://news.trail.test/rss'/>"
                "<outline xmlUrl='https://user@news.trail.test/rss'/></outline></body></opml>" dataUsingEncoding:NSUTF8StringEncoding];
            CHECK([store importList:list] == 1 && [store importList:list] == 0 && [store follows:feedURL]);
            auto page = [[SummitFeedPage alloc] initWithFeeds:store preview:nil];
            auto html = [page render];
            CHECK([html containsString:@"Trails"] && [html containsString:@"Outdoors"]);
            CHECK(![page performLink:@"summit-feeds:refresh?token=123"]);
            auto action = [](NSString *text, NSString *prefix) -> NSString * {
                for (NSString *link in [text componentsSeparatedByString:@"href=\""])
                    if ([link hasPrefix:prefix])
                        return [[link componentsSeparatedByString:@"\""].firstObject
                            stringByReplacingOccurrencesOfString:@"&amp;" withString:@"&"];
                return @"";
            };
            auto refresh = action(html, @"summit-feeds:refresh?");
            CHECK([[[page performLink:refresh] objectForKey:@"action"] isEqual:@"refresh"]);
            [page render];
            CHECK(![page performLink:refresh]);
            auto request = [store requests:@"" dueOnly:YES].firstObject;
            CHECK(request && [request.address isEqual:feedURL] && ![page unfollow:request.identifier]);
            CHECK(![store requests:@"" dueOnly:NO].count);
            auto preview = [[SummitFeedPage alloc] initWithFeeds:store preview:[SummitFeedRequest preview:feedURL]];
            CHECK([[preview render] containsString:@"No feed to show"]);
            CHECK(![preview performLink:refresh]);
            auto xml = [store exportList];
            auto show = [action([page render], @"summit-feeds:refresh?") stringByReplacingOccurrencesOfString:
                @"summit-feeds:refresh?" withString:@"summit-feeds:view?"];
            auto target = [show stringByAppendingFormat:@"&view=feed:%@", request.identifier];
            CHECK([page performLink:target]);
            auto remove = action([page render], @"summit-feeds:unfollow?");
            auto prompt = [page performLink:remove];
            CHECK([prompt[@"id"] isEqual:request.identifier] && ![page unfollow:@"another"]);
            CHECK([page unfollow:request.identifier] && ![store follows:feedURL]);
            CHECK([store importList:xml] == 1 && [store follows:feedURL]);
            auto replacement = [store requests:@"" dueOnly:YES].firstObject;
            CHECK(replacement && ![store finish:request]);
            CHECK(![store requests:@"" dueOnly:NO].count);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:feedFolder];
            CHECK([core.feeds follows:feedURL] && [core.feeds requests:@"" dueOnly:YES].count == 1);
        }
        auto tweaksFolder = [folder URLByAppendingPathComponent:@"PageTweaks"];
        auto site = @"https://news.trail.test/edition";
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:tweaksFolder];
            CHECK(![core tweakForAddress:@"about:blank"] && ![core tweakForAddress:@"file:///report"]);
            CHECK(![core tweakForAddress:@"http://127.0.0.1:53682/auth?state=test"]);
            auto initial = [core tweakForAddress:site];
            CHECK(initial.empty && [initial.host isEqual:@"news.trail.test"]);
            CHECK([initial.pattern isEqual:@"*://news.trail.test/*"]);
            auto changed = [initial appearance:YES font:@"Georgia" textSize:135 hideSticky:YES allowCopy:YES
                css:@"p { color: red; background-image: url(https://example.org/bg); }"];
            CHECK(changed.dark && changed.textSize == 135 && [changed.style containsString:@"Georgia"]);
            CHECK(![changed.css containsString:@"example.org"] && [changed.style containsString:@"color: red"]);
            CHECK(changed.stickyScript.length && changed.copyScript.length);
            auto tooBig = [@"a" stringByPaddingToLength:32769 withString:@"a" startingAtIndex:0];
            CHECK(![changed changingScript:tooBig approved:YES inPrivate:NO]);
            CHECK(![changed appearance:NO font:@"" textSize:100 hideSticky:NO allowCopy:NO css:tooBig]);
            CHECK([core saveTweak:changed replacing:initial privateMode:YES].length);
            CHECK([core tweakForAddress:site].empty);
            auto saved = [changed changingScript:@"document.title='test'" approved:YES inPrivate:NO];
            CHECK([saved program:NO restricted:NO].length && ![saved program:YES restricted:NO].length);
            CHECK(![saved program:NO restricted:YES].length);
            CHECK(![core saveTweak:saved replacing:initial privateMode:NO].length);
            CHECK([core saveTweak:changed replacing:initial privateMode:NO].length);
            CHECK([core saveTweak:saved replacing:[core tweakForAddress:@"https://trail.test"] privateMode:NO].length);
            auto filters = @"other.test##.first\ntrail.test##.second";
            auto rules = [saved hiddenRules:filters];
            CHECK(rules.count == 1 && [rules.firstObject.selectorText isEqual:@".second"]);
            CHECK([[SummitTweak countsScript:rules] containsString:@".second"]);
            CHECK(![rules.firstObject removingFrom:@"other.test##.first\ntrail.test##.third"]);
            CHECK(![[rules.firstObject removingFrom:filters] containsString:@"second"]);
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:tweaksFolder];
            auto saved = [core tweakForAddress:@"http://NEWS.trail.test:8080/other"];
            CHECK(saved.textSize == 135 && saved.runScript && !saved.runInPrivate);
            CHECK([core tweakForAddress:@"https://trail.test"].empty);
            auto privateOK = [saved changingScript:saved.script approved:YES inPrivate:YES];
            CHECK([privateOK program:YES restricted:NO].length && ![privateOK program:YES restricted:YES].length);
            auto off = [saved changingScript:@"other()" approved:NO inPrivate:YES];
            CHECK(!off.runScript && !off.runInPrivate && ![off program:NO restricted:NO].length);
            CHECK(![core saveTweak:[saved reset] replacing:saved privateMode:NO].length);
            CHECK([core tweakForAddress:site].empty);
            CHECK(![core saveTweak:saved replacing:[saved reset] privateMode:NO].length);
            CHECK([core tweakForAddress:site].runScript && ![core flush].length);
        }
        auto enginesFolder = [folder URLByAppendingPathComponent:@"Engines"];
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:enginesFolder];
            auto link = @"[{\"url\":\"http://maps.test/open.xml\"}]";
            CHECK(![SummitEngine firstLink:link page:@"https://maps.test"]);
            CHECK([[SummitEngine firstLink:link page:@"http://maps.test"] isEqual:@"http://maps.test/open.xml"]);
            CHECK(![SummitEngine fromXML:@"<html/>"]);
            CHECK([core saveEngine:nil name:@"Atlas" keyword:@"a" address:@"maps.test" suggestions:@""].length);
            CHECK([core saveEngine:nil name:@"Atlas" keyword:@"a" address:@"maps.test/%s" suggestions:@"https://maps.test/missing"].length);
            CHECK(!core.customEngines.count);
            CHECK(![core saveEngine:nil name:@"Atlas" keyword:@" A " address:@"maps.test/{searchTerms}" suggestions:@"https://maps.test/s?q=%s"].length);
            CHECK([core saveEngine:nil name:@"Other" keyword:@"a" address:@"other.test/%s" suggestions:@""].length);
            auto item = core.customEngines.firstObject;
            CHECK([item.keyword isEqual:@"a"] && [item.address isEqual:@"https://maps.test/%s"]);
            CHECK([[[core resolve:@"a north east" privateMode:NO] URL].absoluteString isEqual:@"https://maps.test/north%20east"]);
            auto site = [core siteSearch:@"A" privateMode:YES];
            CHECK([site.label isEqual:@"Search Atlas"] && [site.host isEqual:@"maps.test"] && [site.typed isEqual:@"A"]);
            CHECK([[site destination:@""] isEqual:@"https://maps.test/"]);
            CHECK([[site destination:@"!g a/b"] isEqual:@"https://maps.test/%21g%20a%2Fb"]);
            CHECK(![core siteSearch:@"a north" privateMode:NO]);
            CHECK([[core siteSearch:@"www.maps.test/" privateMode:NO].label isEqual:site.label]);
            core.privateEngine = item.identifier;
            CHECK([[[core resolve:@"north east" privateMode:YES] URL].host isEqual:@"maps.test"]);
            CHECK(![[[core resolve:@"north east" privateMode:NO] URL].host isEqual:@"maps.test"]);
            core.searchEngine = item.identifier;
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:enginesFolder];
            auto item = core.customEngines.firstObject;
            CHECK([core.searchEngine isEqual:item.identifier] && [core.privateEngine isEqual:item.identifier]);
            CHECK([item.suggestions isEqual:@"https://maps.test/s?q=%s"]);
            CHECK(![core saveEngine:item name:@"New" keyword:@"n" address:@"new.test/%s" suggestions:@""].length);
            CHECK(![core removeEngine:item]);
            CHECK([core saveEngine:item name:@"Old" keyword:@"o" address:item.address suggestions:@""].length);
            CHECK([core.engines[item.identifier] isEqual:@"New"]);
            CHECK([[[core resolve:@"north east" privateMode:NO] URL].host isEqual:@"new.test"]);
            auto current = core.customEngines.firstObject;
            CHECK([core removeEngine:current]);
            CHECK([core saveEngine:current name:@"Old" keyword:@"o" address:item.address suggestions:@""].length);
            CHECK(!core.customEngines.count && !core.privateEngine.length && ![core.searchEngine isEqual:item.identifier]);
            CHECK(![core siteSearch:@"n" privateMode:YES] && ![core flush].length);
        }
        auto memoryFolder = [folder URLByAppendingPathComponent:@"Memory"];
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:memoryFolder];
            CHECK([core.memorySaver isEqual:@"balanced"]);
            CHECK([core saveKeepAwakeSites:@"*.example.org, Mail.Test"]);
            CHECK(![core saveKeepAwakeSites:@"oops*"]);
#if TARGET_OS_OSX
            CHECK(core.busyTabWarnings);
            core.busyTabWarnings = NO;
#endif
            core.memorySaver = @"maximum";
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:memoryFolder];
            CHECK([core.memorySaver isEqual:@"maximum"] && core.memorySummary.length);
            CHECK([core keepAwake:@"https://inbox.mail.test/"] && core.keepAwakeSites.count == 2);
            auto live = [NSMutableArray<SummitMemoryTab *> array];
            for (int i = 0; i < 4; ++i) {
                auto item = [SummitMemoryTab new];
                item.address = i ? @"https://example.com/" : @"https://www.example.org/";
                item.busy = i == 1;
                item.privateMode = i == 2;
                [live addObject:item];
            }
            CHECK(![core idlePages:live now:59000 used:0 warning:2].count);
            CHECK([[core idlePages:live now:61000 used:0 warning:2] isEqual:@[@3]]);
            core.memorySaver = @"off";
            CHECK(![core idlePages:live now:61000 used:0 warning:2].count);
#if TARGET_OS_OSX
            CHECK(!core.busyTabWarnings);
            CHECK([SummitCore footprint:NSProcessInfo.processInfo.processIdentifier] > 0);
#endif
        }
        CHECK([SummitExtension isStorePage:@"https://addons.mozilla.org/firefox/addon/test/"]);
        CHECK(![SummitExtension isStorePage:@"https://example.org/firefox/addon/test/"]);
        NSError *storeError = nil;
        CHECK(![SummitExtension reviewStore:@"https://example.org/" root:folder replacing:nil error:&storeError]);
        CHECK(storeError && [SummitExtension installed:folder error:nil].count == 0);
        SummitPage *page = [[SummitPage alloc] initWithAddress:@"https://example.org/ridge" title:@"Summit Ridge"];
        SummitPage *second = [[SummitPage alloc] initWithAddress:@"https://example.com/" title:@"Two"];
        @autoreleasepool {
            SummitCore *core = [[SummitCore alloc] initWithFolder:folder];
            CHECK(!core.warning.length);
            auto metrics = @"{\"width\":600,\"height\":5000,\"viewWidth\":400,\"viewHeight\":300,\"left\":25,\"top\":100}";
            auto picture = [[SummitCapture alloc] initWithMetrics:metrics zoom:1.5 scale:2 full:YES area:nil];
            CHECK(picture.width == 1800 && picture.height == 15000 && !picture.question.length);
            CHECK(picture.tileCount == 4 && CGRectGetMaxY([picture rectangleAtIndex:3]) == 7500);
            CHECK(CGRectIsNull([picture rectangleAtIndex:4]));
            auto wide = [[SummitCapture alloc] initWithMetrics:
                @"{\"width\":18000,\"height\":400,\"viewWidth\":400,\"viewHeight\":300,\"left\":0,\"top\":0}"
                zoom:1 scale:2 full:YES area:nil];
            CHECK(wide.question.length && wide.width == 32000);
#if TARGET_OS_IOS
            auto limited = [[SummitCapture alloc] initWithMetrics:metrics zoom:1 scale:4 full:YES area:nil];
            CHECK(limited.question.length && limited.width * limited.height <= 40000000);
#endif
            auto partial = [[SummitCapture alloc] initWithMetrics:metrics zoom:4 scale:2 full:YES area:nil];
            CHECK(partial.question.length && partial.height < 40000);
            auto picked = @"{\"state\":\"taken\",\"x\":50,\"y\":125,\"width\":75,\"height\":40}";
            auto area = [[SummitCapture alloc] initWithMetrics:metrics zoom:2 scale:2 full:NO area:picked];
            CHECK(CGRectEqualToRect([area rectangleAtIndex:0], CGRectMake(50, 50, 150, 80)));
            CHECK(area.width == 300 && area.height == 160);
            CHECK([SummitCapture picking:@"{\"state\":\"picking\"}"]);
            CHECK(![[SummitCapture alloc] initWithMetrics:metrics zoom:1 scale:1 full:NO area:@"{}"]);
            CHECK(![[SummitCapture alloc] initWithMetrics:@"{}" zoom:1 scale:1 full:YES area:nil]);
#if TARGET_OS_OSX
            CHECK([[SummitPageEdit findText:@"  \r\n Ridge   \n next"] isEqual:@"Ridge"]);
            CHECK(![[SummitPageEdit alloc] initWithResult:@"{}"]);
            auto edit = [[SummitPageEdit alloc] initWithResult:
                @"{\"state\":\"ok\",\"count\":5,\"current\":3,\"next\":\"ask\",\"seconds\":7,\"replaced\":2}"];
            CHECK(edit.ready && [edit.status isEqual:@"3 of 5"] && edit.askBeforeContinuing
                && !edit.moreSteps && edit.seconds == 7 && edit.replaced == 2);
#endif
            BOOL previous = core.removeTracking;
            core.removeTracking = NO;
            NSString *address = @"https://example.org/ridge?utm_source=test&id=1#trail";
            auto link = [[SummitPage alloc] initWithAddress:address title:address];
            CHECK([[core share:address privateMode:NO] isEqual:address]);
            CHECK([[core markdown:link privateMode:YES] isEqual:
                @"[https://example.org/ridge?id=1#trail](https://example.org/ridge?id=1#trail)"]);
            link.tabName = @"The [summit]";
            core.removeTracking = YES;
            CHECK([[core markdown:link privateMode:NO] isEqual:@"[The \\[summit\\]](https://example.org/ridge?id=1#trail)"]);
            core.removeTracking = previous;
            CHECK([[core highlight:address directive:@"text=The%20ridge"] isEqual:
                @"https://example.org/ridge?id=1#trail:~:text=The%20ridge"]);
            CHECK(![core highlight:address directive:@"text=one&other=two"]);
            NSArray *pair = @[page, second];
            CHECK(([[SummitCore tabOrder:pair byTitle:NO] isEqual:@[@1, @0]]));
            CHECK(([[SummitCore tabOrder:pair byTitle:YES] isEqual:@[@0, @1]]));
            [core startSync:@"ios" name:@"Test phone"];
            SummitSyncPanel *panel = core.syncPanel;
            CHECK([panel.refresh.firstObject.kind isEqual:@"heading"]);
            CHECK(panel.refresh == nil && core.nextSyncMilliseconds < 0);
            [panel press:@"provider" values:@{@"provider": @"webdav"}];
            CHECK(panel.refresh.count);
            [panel press:@"create" values:@{}];
            NSArray<SummitSyncField *> *fields = panel.refresh;
            CHECK([[fields valueForKey:@"identifier"] containsObject:@"data-256"]);
            CHECK([[fields valueForKey:@"identifier"] containsObject:@"confirmation"]);
            CHECK(![[fields valueForKey:@"identifier"] containsObject:@"data-16"]);
            CHECK([panel changesCategories:@{}]);
            CHECK(!core.syncDevices.count && !core.takeAuthorizationURL);
            CHECK([SummitCore isSyncAuthorization:@"http://127.0.0.1:53682/auth?state=fixture"]);
            CHECK(![SummitCore isSyncAuthorization:page.address]);
            CHECK([core.filterDirectory.path isEqual:[folder.path stringByAppendingPathComponent:@"ContentBlocker"]]);
            CHECK([SummitCore isAttachment:@"Attachment; filename=test.html"]);
            CHECK(![SummitCore isAttachment:@"inline; filename=attachment.html"]);
            CHECK([[[core resolve:@"example.org" privateMode:NO] URL].scheme isEqual:@"https"]);
            CHECK(![core resolve:@"file:///etc/hosts" privateMode:NO]);
            CHECK(![core resolve:@"javascript:alert(1)" privateMode:NO]);
            NSString *origin = [SummitCore permissionOrigin:@"https://EXAMPLE.org:443/ridge"];
            CHECK([origin isEqual:@"https://example.org"]);
            CHECK(![core answer:@"camera" origin:origin privateMode:NO]);
            [core remember:@"camera" origin:origin answer:@YES];
            [core remember:@"microphone" origin:origin answer:@NO];
            CHECK(![core answer:@"camera" origin:origin privateMode:YES]);
            CHECK([[core answer:@"microphone" origin:origin privateMode:YES] isEqual:@NO]);
            CHECK(![core answer:@"camera" origin:@"https://example.org:8443" privateMode:NO]);
            [core remember:@"camera" origin:@"http://example.org" answer:@YES];
            CHECK(![core answer:@"camera" origin:@"http://example.org" privateMode:NO]);
            NSURL *file = [folder URLByAppendingPathComponent:@"example.pdf"];
            CHECK(![core recordDownload:file privateMode:YES]);
            CHECK(!core.downloadNames.count);
            CHECK([core recordDownload:file privateMode:NO]);
            CHECK([core recordDownload:file privateMode:NO]);
            [core visit:page];
            CHECK([core suggest:@"ridge" privateMode:NO container:0].count == 1);
            CHECK([core suggest:@"ridge" privateMode:YES container:0].count == 0);
            [core toggleBookmark:page];
            NSString *readingID = [core readLater:page];
            CHECK(readingID.length && [core unread:page.address]);
            CHECK(![core beginCopy:readingID address:page.address privateMode:YES]);
            CHECK(![core beginCopy:readingID address:second.address privateMode:NO]);
            CHECK(![core beginCopy:@"../outside" address:page.address privateMode:NO]);
            CHECK(![core offlineFile:page.address]);
            NSData *sample = [@"Local document" dataUsingEncoding:NSUTF8StringEncoding];
            auto older = [core beginCopy:readingID address:page.address privateMode:NO];
            CHECK([older stage:sample]);
            auto newer = [core beginCopy:readingID address:page.address privateMode:NO];
            CHECK(![core finishCopy:older]);
            CHECK(![newer stage:NSData.data] && [newer stage:sample]);
            CHECK([core finishCopy:newer] && ![core finishCopy:newer]);
            CHECK([[NSData dataWithContentsOfURL:[core offlineFile:page.address]] isEqual:sample]);
            [core markReading:page.address read:YES];
            CHECK(![core unread:page.address]);
            CHECK([core adjustZoom:page.address current:1 direction:1 remember:NO] > 1);
            CHECK([core zoom:page.address] == 1);
            CHECK([core adjustZoom:page.address current:1 direction:1 remember:YES] > 1);
            CHECK(core.spaces.count == 1);
            CHECK(![core addSpace:@"  " container:0]);
            CHECK(![core editSpace:@"" name:@"  " icon:@"H"] && !core.spaces[0].identifier.length);
            CHECK([core editSpace:@"" name:@"Home" icon:@"🏠"]);
            CHECK([core.spaces[0].identifier isEqual:@"home"] && [core.spaces[0].mark isEqual:@"🏠"]);
            CHECK([core changeSpaceColor:@"home" color:@"blue"] && ![core changeSpaceColor:@"home" color:@"unknown"]);
            second.space = [core addSpace:@"Work" container:123];
            CHECK([core.spaces[1].color isEqual:@"green"] && [core.spaces[1].mark isEqual:@"W"]);
            CHECK([core moveSpace:second.space earlier:YES] && [core.spaces[0].identifier isEqual:second.space]);
            CHECK([[core neighborSpace:second.space previous:YES] isEqual:@"home"] && [[core resolvedSpace:@""] isEqual:@"home"]);
            CHECK([core moveSpace:second.space earlier:NO]);
            CHECK(![core editSpace:@"missing" name:@"Home" icon:@""] && [core.spaces[0].mark isEqual:@"🏠"]);
            auto theme = [[SummitSpaceTheme alloc] initWithColors:@[@0, @0xffffff, @0x2474ba, @0xdeadbe]
                angle:450 strength:150 grain:75];
            CHECK(theme.angle == 90 && theme.colors.count == 3 && theme.strength == 100 && theme.grain == 75);
            auto light = [theme paintDark:NO accent:0x357ace];
            auto dark = [theme paintDark:YES accent:0x357ace];
            CHECK(light.stops.count == 3 && dark.stops.count == 3 && ![light.stops isEqual:dark.stops]);
            CHECK(light.grain > 0 && light.grain <= 0.09 && light.secondary >= 0.67 && dark.lowered);
            CHECK(SummitSidebarPaint.grainTile.length == 2 * SummitSidebarPaint.grainSize * SummitSidebarPaint.grainSize);
            auto line = [light lineInSize:CGSizeMake(200, 300)];
            CHECK(line[0].integerValue == 0 && line[2].integerValue == 200);
            CHECK([core changeSpaceTheme:second.space theme:theme] && ![core changeSpaceTheme:@"missing" theme:theme]);
            CHECK([[core ruleSite:@"https://www.example.com/news"] isEqual:@"example.com"]);
            CHECK(![core assignSite:@"file:///test" container:123]);
            CHECK(![core assignSite:second.address container:999]);
            CHECK(core.containers.count == 1 && [core.containers[0].identifier isEqual:second.space]);
            CHECK(![core useContainer:99 space:@"home"] && ![core useContainer:123 space:@"missing"]);
            CHECK([core useContainer:123 space:@"home"] && [core useContainer:0 space:second.space]);
            CHECK(core.spaces[0].container == 123 && !core.spaces[1].container);
            CHECK(core.containers[0].container == 123);
            core.newTabContainer = -1;
            core.newTabContainer = 999;
            CHECK(core.newTabContainer == -1 && [SummitCore temporaryName:87].length);
            CHECK([core assignSite:second.address container:123]);
            [core setBlockingOff:YES address:page.address];
            CHECK([core blockingOff:@"https://mail.example.org/"]);
            CHECK(![core blockingOff:@"https://fakeexample.org/"]);
            CHECK([core route:second.address current:123 privateMode:NO routed:NO form:NO] == 0);
            CHECK([core route:second.address current:0 privateMode:YES routed:NO form:NO] == 0);
            CHECK([core route:second.address current:0 privateMode:NO routed:YES form:NO] == 0);
            CHECK([core renameSpace:second.space name:@"Office"]);
            CHECK([[core resolvedSpace:@""] isEqual:@"home"]);
            second.container = 123;
            page.container = 87;
            page.temporary = YES;
            NSArray *entries = @[page, second];
            [core saveWindows:@[[[SummitWindow alloc] initWithTabs:entries selected:1],
                                [[SummitWindow alloc] initWithTabs:@[page] selected:0]]];
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            SummitCore *core = [[SummitCore alloc] initWithFolder:folder];
            CHECK(!core.warning.length);
            NSString *origin = [SummitCore permissionOrigin:page.address];
            CHECK(core.windows[0].tabs[0].temporary && core.windows[0].tabs[0].container == 87);
            CHECK(!core.windows[0].tabs[1].temporary && core.newTabContainer == -1);
            page.temporary = NO;
            page.container = 0;
            CHECK(core.spaces[0].container == 123 && !core.spaces[1].container);
            CHECK([core useContainer:123 space:second.space]);
            core.newTabContainer = 123;
            CHECK(core.spaces[1].theme.colors.count == 3 && core.spaces[1].theme.angle == 90);
            CHECK([core changeSpaceTheme:second.space theme:nil] && !core.spaces[1].theme);
            CHECK([[core answer:@"camera" origin:origin privateMode:NO] isEqual:@YES]);
            [core remember:@"camera" origin:origin answer:nil];
            CHECK(![core answer:@"camera" origin:origin privateMode:NO]);
            CHECK(core.downloadNames.count == 1 && [core.downloadNames[0] isEqual:@"example.pdf"]);
            CHECK([core clearDownloads] && !core.downloadNames.count);
            CHECK(core.history.count == 1);
            CHECK(core.reading.count == 1 && ![core unread:page.address]);
            NSURL *copy = [core offlineFile:page.address];
            CHECK(copy && [NSFileManager.defaultManager fileExistsAtPath:copy.path]);
            // An offline folder replaced by a link must not expose or delete
            // the target, even if it contains a matching filename.
            auto pages = std::filesystem::path(path) / "OfflinePages";
            auto moved = std::filesystem::path(path) / "MovedPages";
            std::filesystem::rename(pages, moved);
            std::filesystem::create_directory_symlink(moved, pages);
            CHECK(![core offlineFile:page.address]);
            [core removeCopy:page.address];
            CHECK([NSFileManager.defaultManager fileExistsAtPath:copy.path]);
            std::filesystem::remove(pages);
            std::filesystem::rename(moved, pages);
            [core removeCopy:page.address];
            CHECK(![core offlineFile:page.address] && ![NSFileManager.defaultManager fileExistsAtPath:copy.path]);
            CHECK(core.reading.count == 1);
            NSString *readingID = [core readLater:page];
            auto capture = [core beginCopy:readingID address:page.address privateMode:NO];
            NSData *sample = [@"Replacement" dataUsingEncoding:NSUTF8StringEncoding];
            CHECK([capture stage:sample] && [core finishCopy:capture]);
            auto cancelled = [core beginCopy:readingID address:page.address privateMode:NO];
            CHECK([cancelled stage:sample]);
            CHECK([core bookmarked:page.address]);
            CHECK([core zoom:page.address] > 1);
            CHECK(core.windows.count == 2);
            CHECK(core.windows[0].tabs.count == 2 && core.windows[0].selected == 1);
            CHECK(core.windows[1].tabs.count == 1 && core.windows[1].selected == 0);
            CHECK([core.windows[1].tabs[0].address isEqual:page.address]);
            CHECK([core.windows[0].tabs[1].address isEqual:second.address]);
            CHECK(core.spaces.count == 2 && [core.spaces[1].name isEqual:@"Office"]);
            CHECK(core.spaces[1].container == 123 && core.windows[0].tabs[1].container == 123);
            CHECK([core.windows[0].tabs[1].space isEqual:second.space]);
            CHECK([core.windows[0].tabs[0].space isEqual:@"home"]);
            CHECK([core blockingOff:page.address]);
            [core setBlockingOff:NO address:page.address];
            CHECK(![core blockingOff:page.address]);
            CHECK([core route:@"https://mail.example.com/" current:0 privateMode:NO routed:NO form:NO] == 123);
            CHECK([core route:second.address current:0 privateMode:NO routed:NO form:YES] == 123);
            CHECK([core removeSpace:second.space]);
            CHECK(!core.containers.count && !core.spaces[0].container && !core.newTabContainer);
            CHECK([core route:second.address current:0 privateMode:NO routed:NO form:NO] == 0);
            CHECK([[core resolvedSpace:second.space] isEqual:@"home"]);
            CHECK(![core removeSpace:@"home"]);
            NSURL *exported = [folder URLByAppendingPathComponent:@"bookmarks.html"];
            CHECK([[core exportBookmarks] writeToURL:exported atomically:YES]);
            [core toggleBookmark:page];
            CHECK(![core bookmarked:page.address]);
            [core importBookmarks:exported];
            CHECK([core bookmarked:page.address]);
            [core clearHistory];
            [core removeReading:page.address];
            CHECK(![core finishCopy:cancelled] && ![NSFileManager.defaultManager fileExistsAtPath:copy.path]);
            [core toggleBookmark:page];
            core.restoreSession = NO;
            CHECK(!core.history.count && !core.reading.count && !core.bookmarks.count && !core.windows.count);
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            SummitCore *core = [[SummitCore alloc] initWithFolder:folder];
            core.restoreSession = YES;
            second.space = [core addSpace:@"Pinned" container:123];
            CHECK(![core pinPage:second favorite:YES privateMode:YES]);
            auto auth = [[SummitPage alloc] initWithAddress:@"http://127.0.0.1:53682/auth?state=fixture" title:@""];
            CHECK(![core pinPage:auth favorite:NO privateMode:NO]);
            CHECK(![core addPinFolder:@"  " space:second.space favorite:YES]);
            CHECK([core addPinFolder:@"Research" space:second.space favorite:YES]);
            second.pinID = [core pinPage:second favorite:NO privateMode:NO];
            CHECK(second.pinID.length == 32 && core.pins.count == 2);
            auto visible = [[SummitPage alloc] initWithAddress:@"https://handle:example@work.test/a" title:@"Report"];
            visible.tabName = @"Project";
            auto temp = [[SummitPage alloc] initWithAddress:@"https://temporary.test/" title:@"Temp"];
            temp.temporary = YES;
            auto rows = @[visible, temp, auth, second];
            for (SummitPage *page in rows) page.space = second.space;
            NSString *markdown = [core spaceLinks:second.space pages:rows];
            CHECK([markdown containsString:@"[Project](https://work.test/a)"] && ![markdown containsString:@"handle"]
                && ![markdown containsString:@"temporary.test"] && ![markdown containsString:@"53682"]);
            CHECK(![[core spaceLinks:@"home" pages:rows] containsString:@"Project"]);
            NSString *html = [[NSString alloc] initWithData:[core exportSpaces:rows] encoding:NSUTF8StringEncoding];
            CHECK([html containsString:@"Research"] && [html containsString:@"Project"] && ![html containsString:@"handle"]
                && ![html containsString:@"temporary.test"] && ![html containsString:@"53682"]);
            CHECK([SummitCore leftPin:@"https://work.test/a" page:@"https://work.test/b"]);
            CHECK(![SummitCore leftPin:@"https://work.test/a" page:@"https://work.test/a#section"]);
            auto folderID = core.pins[0].page.pinID;
            CHECK([core movePin:second.pinID space:@"" favorite:YES parent:folderID]);
            CHECK([core renamePin:second.pinID title:@"Reading"]);
            CHECK(![core movePin:folderID space:@"" favorite:YES parent:folderID]);
            CHECK([core renameSpace:second.space name:@"Study"]);
            CHECK(core.pins[1].available && core.pins[1].page.container == 123);
            CHECK(![core changePinContainer:second.pinID from:0 to:123]);
            CHECK(![core changePinContainer:second.pinID from:123 to:999]);
            CHECK([core changePinContainer:second.pinID from:123 to:0] && !core.pins[1].page.container);
            CHECK([core changePinContainer:second.pinID from:0 to:123] && core.pins[1].page.container == 123);
#if TARGET_OS_OSX
            CHECK([core.pinnedClose isEqual:@"reset"]);
            CHECK([core pinActionWhenUnloaded:NO atTarget:NO] == SummitPinActionReset);
            CHECK([core pinActionWhenUnloaded:YES atTarget:NO] == SummitPinActionReset);
            CHECK([core pinActionWhenUnloaded:YES atTarget:YES] == SummitPinActionClose);
            core.pinnedClose = @"close";
            CHECK([core pinActionWhenUnloaded:NO atTarget:YES] == SummitPinActionClose);
            core.pinnedClose = @"unload";
            CHECK([core pinActionWhenUnloaded:NO atTarget:NO] == SummitPinActionUnload);
            CHECK([core pinActionWhenUnloaded:YES atTarget:NO] == SummitPinActionClose);
            auto moved = [[SummitPage alloc] initWithAddress:@"https://example.org/chapter" title:@"Chapter"];
            moved.pinID = second.pinID;
            CHECK(![core updatePin:moved privateMode:NO]);
            moved.container = 123;
            CHECK(![core updatePin:moved privateMode:YES]);
            CHECK([core updatePin:moved privateMode:NO]);
            auto beforeEdit = core.pins[1];
            CHECK(![core editPin:beforeEdit name:@"No" address:@"file:///tmp"]);
            CHECK(![core editPin:beforeEdit name:@"No" address:auth.address]);
            CHECK([core editPin:beforeEdit name:@"Next" address:@"https://example.org/next"]);
            CHECK(![core editPin:beforeEdit name:@"Stale" address:moved.address]);
            CHECK([core.pins[1].customName isEqual:@"Next"]);
            CHECK([core editPin:core.pins[1] name:@"Reading" address:moved.address]);
            CHECK([SummitCore leavesPinnedSite:moved.address destination:@"https://example.net/"]);
            CHECK(![SummitCore leavesPinnedSite:moved.address destination:@"https://news.example.org/"]);
            CHECK(core.unreadBadges && [core showsUnreadForPin:second.pinID]);
            auto label = [core pinLabel:second.pinID title:@"(107) Inbox"];
            CHECK(label.count == 107 && [label.badge isEqual:@"99+"] && [label.title isEqual:@"Reading"]);
            CHECK([core pinLabel:second.pinID title:@"• Chat"].count < 0);
            CHECK(![core pinLabel:folderID title:@"(3) Folder"]);
            core.unreadBadges = NO;
            CHECK(![core pinLabel:second.pinID title:@"(7) Inbox"].count);
            core.unreadBadges = YES;
            [core showUnread:NO forPin:second.pinID];
            CHECK(![core showsUnreadForPin:second.pinID]);
            auth.pinID = second.pinID;
            auth.container = 123;
            CHECK(![core updatePin:auth privateMode:NO]);
            moved.pinID = folderID;
            CHECK(![core updatePin:moved privateMode:NO]);
#endif
            NSArray *entries = @[page, second];
            [core saveWindows:@[[[SummitWindow alloc] initWithTabs:entries selected:1]]];
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            SummitCore *core = [[SummitCore alloc] initWithFolder:folder];
            CHECK(core.pins.count == 2 && core.pins[0].folder);
            CHECK(core.pins[1].favorite && core.pins[1].depth == 1 && core.pins[1].available);
            CHECK([core.pins[1].page.title isEqual:@"Reading"]);
#if TARGET_OS_OSX
            CHECK([core.pinnedClose isEqual:@"unload"]);
            CHECK(![core showsUnreadForPin:second.pinID]);
            [core showUnread:YES forPin:second.pinID];
            CHECK([core showsUnreadForPin:second.pinID]);
            CHECK([core.pins[1].page.address isEqual:@"https://example.org/chapter"]);
            CHECK(core.pins[1].page.container == 123);
#endif
            CHECK(core.windows.count == 1 && core.windows[0].selected == 0);
            CHECK([core.windows[0].tabs[0].pinID isEqual:second.pinID]);
            CHECK([core.windows[0].tabs[1].address isEqual:page.address]);
            CHECK([core unpin:core.pins[0].page.pinID]);
            CHECK(core.pins.count == 1 && !core.pins[0].depth);
            CHECK([core removeSpace:second.space] && !core.pins[0].available);
            CHECK([core unpin:second.pinID] && !core.pins.count);
            CHECK(![core unpin:second.pinID]);
        }
        NSURL *histories = [folder URLByAppendingPathComponent:@"Histories"];
        auto local = [[SummitPage alloc] initWithAddress:@"https://local.example.org/valley" title:@"Valley"];
        local.container = 71;
        auto shared = [[SummitPage alloc] initWithAddress:@"https://shared.example.org/hill" title:@"Hill"];
        auto start = [](SummitCore *core) {
            [core prepareDetails:^NSData *(BOOL, NSData *) { return nil; }];
            [core startSync:@"ios" name:@"Test"];
        };
        auto form = [](SummitCore *core, uint32_t container, bool submit) {
            NSString *message = submit
                ? @"{\"type\":\"submit\",\"topFrame\":true,\"frameOrigin\":\"https://example.org\",\"history\":[[\"q\",\"valley\"]]}"
                : @"{\"type\":\"field\",\"topFrame\":true,\"frameOrigin\":\"https://example.org\",\"kind\":\"history\",\"history\":\"q\"}";
            return [core offer:message address:@"https://example.org/" secure:YES privateMode:NO passwords:NO container:container];
        };
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:histories];
            start(core);
            [core visit:shared];
            CHECK([core beginOwnHistory:0].length && [core beginOwnHistory:71].length);
            local.space = [core addSpace:@"Local" container:71];
            CHECK([core useContainer:71 space:@"home"] && [core useContainer:0 space:local.space]);
            CHECK(![core beginOwnHistory:71].length && ![core historyForContainer:71].count);
            CHECK(![core removeSpace:local.space]);
            [core visit:local];
            auto next = [[SummitPage alloc] initWithAddress:@"https://local.example.org/lake" title:@"Lake"];
            next.container = 71;
            next.space = @"home";
            [core visit:next];
            CHECK([core frequentForContainer:71].count == 1 && ![core frequentForContainer:0].count);
            CHECK([core suggest:@"valley" privateMode:NO container:71].count == 1);
            CHECK(![core suggest:@"valley" privateMode:YES container:71].count);
            CHECK(![core suggest:@"hill" privateMode:NO container:71].count);
            CHECK(![core suggest:@"valley" privateMode:NO container:0].count);
            CHECK([core historyForContainer:72].count == 1 && core.history.count == 1);
            form(core, 71, true);
            CHECK(form(core, 71, false) && !form(core, 0, false));
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:histories];
            start(core);
            CHECK([core hasOwnHistory:71] && [core historyForContainer:71].count == 2);
            CHECK(form(core, 71, false) && !form(core, 0, false));
            [core clearOwnHistory:71];
            CHECK(![core historyForContainer:71].count && core.history.count == 1 && form(core, 71, false));
            [core visit:local];
            CHECK(![core flush].length);
            // Make only the profile write fail, after form values have been merged.
            auto file = std::filesystem::path(path) / "Histories" / "profile.json";
            auto savedFile = file.parent_path() / "saved.json";
            std::filesystem::rename(file, savedFile);
            CHECK(std::filesystem::create_directory(file));
            CHECK([core endOwnHistory:71 merge:YES].length);
            CHECK(std::filesystem::remove(file));
            std::filesystem::rename(savedFile, file);
            CHECK(![core flush].length && [core hasOwnHistory:71] && core.history.count == 1);
            CHECK(form(core, 71, false) && !form(core, 0, false));
            CHECK(![core endOwnHistory:71 merge:YES].length);
            CHECK(![core hasOwnHistory:71] && core.history.count == 2 && form(core, 0, false));
            CHECK(![core beginOwnHistory:71].length && !form(core, 71, false));
            [core visit:local];
            form(core, 71, true);
            [core clearForms];
            CHECK(!form(core, 0, false) && !form(core, 71, false) && [core historyForContainer:71].count == 1);
            [core clearHistory];
            CHECK(!core.history.count && ![core historyForContainer:71].count && [core hasOwnHistory:71]);
            [core visit:local];
            CHECK(![core endOwnHistory:71 merge:NO].length && !core.history.count);
            CHECK([core removeSpace:local.space]);
            CHECK(![core flush].length);
        }
        @autoreleasepool {
            auto core = [[SummitCore alloc] initWithFolder:histories];
            CHECK(![core hasOwnHistory:71] && !core.history.count && !core.containers.count);
        }
        std::filesystem::remove_all(path);
    }
    return 0;
}

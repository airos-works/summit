#if SUMMIT_MODERN_WEBKIT
// The browser window's part of the MCP server (McpService.h): its tabs, their
// pages and input, answered with the window locked.
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FrameHistory.h"
#include "McpService.h"
#include "Messages.h"
#include "NoticeBar.h"
#include "core/Address.h"
#include <WebKit/WebKitView.h>
#include <InterfaceDefs.h>
#include <MessageRunner.h>
#include <WindowScreen.h>
#include <Screen.h>
#include <StringView.h>
#include <TextControl.h>
#include <app/AppMisc.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>

namespace summit {
namespace {
using nlohmann::json;

double Milliseconds(bigtime_t micros)
{
    return std::round(double(micros) / 100.0) / 10.0;
}

json Rect(const BRect& rect)
{
    return {{"left", rect.left}, {"top", rect.top}, {"width", rect.Width() + 1}, {"height", rect.Height() + 1}};
}

// What the frame history says about the last `seconds`.
json FrameReport(const FrameHistory* frames, double seconds)
{
    json report = json::object();
    if (!frames) return report;
    const bigtime_t now = system_time();
    const auto times = frames->Times();
    const auto delays = frames->QueueDelays();
    report["total"] = frames->Total();
    report["direct"] = frames->Direct();
    if (times.empty()) return report;
    report["lastFrameAgoMs"] = Milliseconds(now - times.back());
    const bigtime_t window = bigtime_t(seconds * 1000000);
    std::vector<bigtime_t> recent, gaps;
    bigtime_t queueMax = 0;
    for (size_t i = 0; i < times.size(); ++i) {
        if (now - times[i] > window) continue;
        recent.push_back(times[i]);
        if (delays[i] > queueMax) queueMax = delays[i];
    }
    for (size_t i = 1; i < recent.size(); ++i) gaps.push_back(recent[i] - recent[i - 1]);
    report["windowSeconds"] = seconds;
    report["frames"] = recent.size();
    report["fps"] = recent.size() / seconds;
    if (!gaps.empty()) {
        std::vector<bigtime_t> sorted = gaps;
        std::sort(sorted.begin(), sorted.end());
        report["gapMedianMs"] = Milliseconds(sorted[sorted.size() / 2]);
        report["gapP95Ms"] = Milliseconds(sorted[std::min(sorted.size() - 1, sorted.size() * 95 / 100)]);
        report["gapMaxMs"] = Milliseconds(sorted.back());
        report["gapsOver33Ms"] = std::count_if(gaps.begin(), gaps.end(), [](bigtime_t gap) { return gap > 33333; });
        report["gapsOver50Ms"] = std::count_if(gaps.begin(), gaps.end(), [](bigtime_t gap) { return gap > 50000; });
        report["gapsOver100Ms"] = std::count_if(gaps.begin(), gaps.end(), [](bigtime_t gap) { return gap > 100000; });
        // The longest gaps, with how long ago they ended.
        std::vector<size_t> order(gaps.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return gaps[a] > gaps[b]; });
        json longest = json::array();
        for (size_t i = 0; i < order.size() && i < 5; ++i)
            longest.push_back({{"gapMs", Milliseconds(gaps[order[i]])}, {"endedAgoMs", Milliseconds(now - recent[order[i] + 1])}});
        report["longestGaps"] = longest;
    }
    if (queueMax > 0) report["windowQueueMaxMs"] = Milliseconds(queueMax);
    return report;
}

// Named keys: Haiku key code and the byte a B_KEY_DOWN carries.
struct NamedKey {
    const char* name;
    int32 code;
    char byte;
};
const NamedKey kKeys[] = {
    {"enter", 0x47, B_ENTER}, {"return", 0x47, B_ENTER}, {"tab", 0x26, B_TAB}, {"escape", 0x01, B_ESCAPE},
    {"backspace", 0x1e, B_BACKSPACE}, {"delete", 0x34, B_DELETE}, {"space", 0x5e, ' '},
    {"left", 0x61, B_LEFT_ARROW}, {"right", 0x63, B_RIGHT_ARROW}, {"up", 0x57, B_UP_ARROW}, {"down", 0x62, B_DOWN_ARROW},
    {"home", 0x20, B_HOME}, {"end", 0x35, B_END}, {"pageup", 0x21, B_PAGE_UP}, {"pagedown", 0x36, B_PAGE_DOWN},
    {"f1", 0x02, B_FUNCTION_KEY}, {"f2", 0x03, B_FUNCTION_KEY}, {"f3", 0x04, B_FUNCTION_KEY}, {"f4", 0x05, B_FUNCTION_KEY},
    {"f5", 0x06, B_FUNCTION_KEY}, {"f6", 0x07, B_FUNCTION_KEY}, {"f7", 0x08, B_FUNCTION_KEY}, {"f8", 0x09, B_FUNCTION_KEY},
    {"f9", 0x0a, B_FUNCTION_KEY}, {"f10", 0x0b, B_FUNCTION_KEY}, {"f11", 0x0c, B_FUNCTION_KEY}, {"f12", 0x0d, B_FUNCTION_KEY},
};

uint32 Modifiers(const json& request)
{
    uint32 modifiers = 0;
    for (const auto& name : request.value("modifiers", json::array())) {
        if (!name.is_string()) continue;
        const std::string text = name;
        if (text == "shift") modifiers |= B_SHIFT_KEY | B_LEFT_SHIFT_KEY;
        else if (text == "control" || text == "ctrl") modifiers |= B_CONTROL_KEY | B_LEFT_CONTROL_KEY;
        else if (text == "command" || text == "alt") modifiers |= B_COMMAND_KEY | B_LEFT_COMMAND_KEY;
        else if (text == "option" || text == "meta") modifiers |= B_OPTION_KEY | B_LEFT_OPTION_KEY;
    }
    return modifiers;
}
}

std::string BrowserWindow::McpRequest(const std::string& text)
{
    const json request = json::parse(text, nullptr, false);
    auto fail = [](const std::string& error) { return json{{"error", error}}.dump(); };
    if (!request.is_object()) return fail("not a request");
    // Private and Tor windows only with Preferences › Developer's "Also in
    // private and Tor windows" (#488).
    if (fPrivate && !McpPrivateWindowsAllowed())
        return fail("private and Tor windows are not open to MCP clients (Settings › Developer)");
    const std::string action = request.value("action", "");
    const int64 tabID = request.value("tab", int64(0));
    if (tabID) UsePin(tabID);
    Tab* tab = tabID ? FindTabByID(tabID) : ActiveTab();
    auto tabName = [this](const Tab& tab) { return std::to_string(fKey) + "." + std::to_string(tab.id); };
    // An off-the-record visit's tab (#345) is a private window's for MCP.
    const bool hideOffTheRecord = !McpPrivateWindowsAllowed();
    if (tab && tab->offTheRecord && hideOffTheRecord && action != "summary" && action != "tabs")
        return fail("off-the-record tabs are not open to MCP clients (Settings › Developer)");
    if (tab && !MayShow(*tab)) return fail("the tab's space is locked");
    if (action == "summary") {
        json ids = json::array();
        for (const auto* item : ListedTabs(false)) ids.push_back(item->id);
        return json{{"key", fKey}, {"private", fPrivate}, {"tor", fTor}, {"active", IsActive()}, {"activatedAt", fActivatedAt},
            {"selected", fSelected}, {"tabIds", ids}, {"frame", Rect(Frame())}}.dump();
    }
    if (action == "new_tor_circuit") {
        // File › New Tor Connection for This Site, for the given tab.
        if (!fTor || !tab) return json{{"error", "not a Tor window's tab"}}.dump();
        SelectTab(tab->id);
        PostMessage(kNewTorCircuit);
        return json{{"ok", true}}.dump();
    }
    if (action == "tabs") {
        json tabs = json::array();
        const bigtime_t now = system_time();
        for (const auto* listed : ListedTabs(false)) {
            const auto& item = *listed;
            if (item.offTheRecord && hideOffTheRecord) {
                tabs.push_back({{"id", tabName(item)}, {"offTheRecord", true}, {"selected", item.id == SelectedTabID()}});
                continue;
            }
            json entry = {{"id", tabName(item)}, {"url", item.url}, {"title", item.title}, {"selected", item.id == SelectedTabID()},
                {"loading", item.loading}, {"progress", item.progress}, {"canGoBack", item.back}, {"canGoForward", item.forward},
                {"pageZoom", item.pageZoom}, {"loadOutcome", item.loadOutcome}, {"webProcess", item.processID},
                {"pageIdentifier", item.pageIdentifier}, {"softwareRendering", item.softwareRendering}};
            // Its own name and icon (#712).
            if (!item.name.empty()) entry["name"] = item.name;
            if (!item.icon.empty()) entry["icon"] = item.icon;
            if (item.pinned) entry["pinned"] = true;
            if (const auto* group = FindTabGroup(item.group)) entry["group"] = {{"id", group->id}, {"title", group->title}, {"color", group->color}};
            if (!item.deferredURL.empty()) entry["notLoadedYet"] = item.deferredURL;
            if (!item.loadError.empty())
                entry["loadError"] = {{"text", item.loadError}, {"description", item.loadErrorDescription},
                    {"domain", item.loadErrorDomain}, {"code", item.loadErrorCode}, {"url", item.loadErrorURL}};
            if (item.processExited) entry["processExited"] = item.processError;
            if (item.loadStartedAt) {
                entry["loadStartedAgoMs"] = Milliseconds(now - item.loadStartedAt);
                if (item.loadFinishedAt >= item.loadStartedAt)
                    entry["loadDurationMs"] = Milliseconds(item.loadFinishedAt - item.loadStartedAt);
            }
            if (item.capturingCamera || item.capturingMicrophone || item.capturingScreen)
                entry["capturing"] = {{"camera", item.capturingCamera}, {"microphone", item.capturingMicrophone},
                    {"screen", item.capturingScreen}};
            if (item.dialogWaiting) entry["dialogWaiting"] = true;
            if (item.devTools.IsValid()) entry["developerToolsOpen"] = true;
            if (item.readerActive) entry["readerMode"] = true;
            if (item.container) entry["container"] = item.container;
            // Spaces (#629): its space and whether the strip shows it.
            if (SpacesOn()) {
                entry["space"] = fSpaceList.empty() ? item.space : ResolveSpace(fSpaceList, item.space).id;
                entry["inStrip"] = InStrip(item);
            }
            if (item.offTheRecord) entry["offTheRecord"] = {{"site", item.offTheRecord->site}};
            if (!item.offTheRecordPending.empty()) entry["offTheRecordPending"] = true;
            if (item.safetyView) entry["interstitial"] = {{"reason", item.safetyReason}, {"url", item.safetyURL}};
            if (!item.translation.phase.empty()) entry["translation"] = {
                {"phase", item.translation.phase}, {"from", item.translation.from}, {"to", item.translation.to},
                {"active", item.translation.active}, {"dismissed", item.translation.dismissed},
                {"partial", item.translation.truncated}, {"message", item.translation.message}};
            if (!item.notice.empty() && item.noticeUntil > now) entry["notice"] = item.notice;
            if (item.view) {
                entry["view"] = {{"hidden", item.view->IsHidden()}, {"width", item.view->Bounds().Width() + 1},
                    {"height", item.view->Bounds().Height() + 1}};
            }
            entry["frames"] = FrameReport(item.frames, 1.0);
            if (const auto* tiling = TilingOf(item.id)) {
                json tiles = json::array();
                for (const auto tile : tiling->Tabs()) tiles.push_back(std::to_string(fKey) + "." + std::to_string(tile));
                entry["tiling"] = {{"id", tiling->id}, {"tabs", tiles}, {"arrangement", TileArrangementName(tiling->arrangement)},
                    {"columns", tiling->columns}, {"lines", tiling->lines}, {"onScreen", TabOnScreen(item.id)}};
                if (tiling->leader) entry["tiling"]["follower"] = {{"leader", tiling->leader}, {"follower", tiling->follower}};
                if (item.view) {
                    const BRect frame = item.view->Frame();
                    entry["tiling"]["frame"] = {frame.left, frame.top, frame.Width() + 1, frame.Height() + 1};
                }
            }
            tabs.push_back(entry);
        }
        json window = {{"key", fKey}, {"private", fPrivate}, {"active", IsActive()}, {"minimized", IsMinimized()},
            {"hidden", IsHidden()}, {"frame", Rect(Frame())}, {"title", ActiveTab() && ActiveTab()->offTheRecord && hideOffTheRecord ? "" : Title()}, {"fullscreen", fFullScreenTab != 0},
            {"workspaces", Workspaces()}, {"address", ActiveTab() && ActiveTab()->offTheRecord && hideOffTheRecord ? "" : fAddress->Text()},
            {"status", fStatus->Text()},
            {"downloads", fDownloads.size()}, {"closing", fClosingWindow}, {"tabs", tabs},
            {"softwareRenderingNoticePending", fSoftwareRenderingNoticePending}};
        if (fPreviewPage) window["preview"] = tabName(*fPreviewPage);
        // Spaces (#629) and Compact and Focus Mode (#630).
        if (SpacesOn()) {
            json spaces = json::array();
            for (const auto& entry : fSpaceList)
                spaces.push_back({{"id", entry.id}, {"name", entry.space.name}, {"color", entry.space.color},
                    {"container", entry.container}, {"active", entry.id == ActiveSpace().id}, {"locked", SpaceShut(entry.id)}});
            window["spaces"] = std::move(spaces);
        }
        window["chrome"] = {{"compact", fCompact}, {"focus", fFocus}, {"revealedTop", fRevealTop}, {"revealedSide", fRevealSide},
            {"hiddenViews", fConcealed.size()}, {"pages", Rect(fPages->ConvertToScreen(fPages->Bounds()))},
            {"addressFocused", fAddress->TextView()->IsFocus()}};
        // Tor windows (#330): tor's state as the window last heard it.
        if (fTor) {
            window["tor"] = true;
            window["torState"] = fTorState;
        }
        // The bar above the page (save a password or an AutoFill entry, a
        // blocked pop-up...), when it shows.
        if (fNoticeBar && !fNoticeBar->IsHidden(fNoticeBar) && !fNoticeBar->Text().empty()) window["noticeBar"] = fNoticeBar->Text();
        // The AutoFill list under a field (#149): its kind and the rows it
        // shows (cards masked), or none while typing has filtered them all.
        if (fAutoFill) {
            json rows = json::array();
            if (fAutoFill->list.IsValid())
                for (size_t index : fAutoFill->shown) rows.push_back(fAutoFill->entries[index].label);
            window["autoFill"] = {{"kind", fAutoFill->kind}, {"rows", rows}, {"selected", fAutoFill->selected},
                {"typed", fAutoFill->text}, {"shown", fAutoFill->list.IsValid()}};
        }
        return window.dump();
    }
    if (action == "open") {
        if (SpacesKept() && SpaceShut(ActiveSpace().id)) return fail("the window's space is locked");
        const std::string url = request.value("url", "");
        CreateTab(url.empty() ? NewTabAddress() : url, request.value("select", true), nullptr, -1, 0, 0, 0,
            request.value("container", uint32(0)));
        json opened = {{"opened", std::to_string(fKey) + "." + std::to_string(fNextID - 1)}};
        if (request.value("lean", false)) {
            auto* made = FindTabByID(fNextID - 1);
            if (made) MakeTabLean(*made);
            opened["lean"] = made != nullptr;
        }
        return opened.dump();
    }
    if (!tab) return fail(tabID ? "This window has no tab " + std::to_string(tabID) : "This window has no tab");
    if (action == "allowed") return json{{"ok", true}}.dump();
    if (action == "frames") return json{{"tab", tabName(*tab)}, {"frames", FrameReport(tab->frames,
        std::clamp(request.value("seconds", 5.0), 0.1, 60.0))}}.dump();
    if (action == "protections") {
        // What the shield panel shows for the page (#319).
        json report = json::parse(ProtectionsJSON(*tab), nullptr, false);
        report["tab"] = tabName(*tab);
        return report.dump();
    }
    if (action == "geometry") {
        BRect bounds = tab->view->Bounds();
        BRect screen = tab->view->ConvertToScreen(bounds);
        return json{{"tab", tabName(*tab)}, {"view", Rect(screen)}, {"window", Rect(Frame())}, {"hidden", tab->view->IsHidden()},
            {"selected", tab->id == fSelected}, {"displayScale", BWebKitDisplayScale()}}.dump();
    }
    if (action == "tile") {
        static const std::map<std::string, TileSide> sides = {{"left", TileSide::Left}, {"right", TileSide::Right},
            {"top", TileSide::Top}, {"bottom", TileSide::Bottom}};
        const auto side = sides.find(request.value("side", "right"));
        if (side == sides.end()) return fail("side is left, right, top or bottom");
        if (const auto error = TileTab(tab->id, request.value("with", int64(0)), side->second); !error.empty()) return fail(error);
        return json{{"tiled", tabName(*tab)}}.dump();
    }
    if (action == "join") {
        // As a tab dropped onto another in the strip (Split View).
        if (const auto error = JoinTab(tab->id, request.value("with", int64(0))); !error.empty()) return fail(error);
        return json{{"joined", tabName(*tab)}}.dump();
    }
    if (action == "untile") {
        if (!TilingOf(tab->id)) return fail("the tab is not tiled");
        if (const int64 next = UntileTab(tab->id); next && tab->id == fSelected) SelectTab(next);
        return json{{"untiled", tabName(*tab)}}.dump();
    }
    if (action == "arrange" || action == "follower" || action == "splitter") {
        auto* tiling = TilingOf(tab->id);
        if (!tiling) return fail("the tab is not tiled");
        if (action == "arrange") {
            const auto arrangement = ParseTileArrangement(request.value("arrangement", ""));
            if (!arrangement) return fail("arrangement is side-by-side, stacked or grid");
            SetTilingArrangement(tab->id, *arrangement);
        } else if (action == "follower") SetTilingFollower(tab->id, request.value("on", true));
        else {
            const BRect area = TileArea();
            const TileRect tileArea { area.left, area.top, area.right, area.bottom };
            const auto splitters = TileSplitters(*tiling, tileArea, kTileGap);
            const size_t index = request.value("splitter", size_t(0));
            if (index >= splitters.size() || !TabOnScreen(tab->id)) return fail("no such splitter on screen");
            MoveTileSplitter(*tiling, splitters[index], request.value("position", 0.0f), tileArea, kTileGap, kTileMinimum);
            ApplyTiling();
            SaveSession();
        }
        return json{{"tiling", tiling->id}, {"arrangement", TileArrangementName(tiling->arrangement)}, {"leader", tiling->leader}, {"follower", tiling->follower}}.dump();
    }
    if (action == "select") {
        SelectTab(tab->id);
        if (request.value("activate", false)) Activate(true);
        return json{{"selected", tabName(*tab)}}.dump();
    }
    if (action == "close") {
        const std::string name = tabName(*tab);
        CloseTab(tab->id);
        return json{{"closing", name}}.dump();
    }
    if (action == "navigate") {
        const std::string url = request.value("url", "");
        if (url.empty()) return fail("no address");
        if (tab->id != fSelected) SelectTab(tab->id);
        Navigate(url);
        return json{{"navigating", tabName(*tab)}, {"url", url}}.dump();
    }
    // As the toolbar's buttons do on an error page (#89): Reload tries the
    // address again, Back shows the page before it.
    if (action == "reload") {
        if (tab->errorView && !tab->loading) RetryFailedLoad(*tab); else ReloadPage(*tab, LoadStart::Page);
        return json{{"reloading", tabName(*tab)}}.dump();
    }
    if (action == "stop") { tab->view->Stop(); return json{{"stopped", tabName(*tab)}}.dump(); }
    if (action == "back") {
        if (!LeaveLoadErrorView(*tab)) {
            LoadStarts(*tab, LoadStart::Page);
            tab->view->GoBack();
        }
        return json{{"back", tabName(*tab)}}.dump();
    }
    if (action == "forward") { LoadStarts(*tab, LoadStart::Page); tab->view->GoForward(); return json{{"forward", tabName(*tab)}}.dump(); }
    if (action == "zoom") {
        const double factor = request.value("factor", 1.0);
        if (!(factor >= 0.25 && factor <= 5)) return fail("zoom factor must be between 0.25 and 5");
        tab->view->SetZoomFactor(factor);
        tab->pageZoom = factor;
        return json{{"tab", tabName(*tab)}, {"pageZoom", factor}}.dump();
    }
    if (action == "devtools") {
        if (tab->id != fSelected) SelectTab(tab->id);
        ShowDeveloperTools(request.value("panel", "").empty() ? nullptr : request.value("panel", "").c_str());
        return json{{"tab", tabName(*tab)}, {"developerTools", "open"}}.dump();
    }
    if (action == "splitter_drag") {
        // Testing Split View: a splitter grabbed in the middle of its gap
        // and dragged to position (as splitter takes it), through the page
        // area's own mouse handling.
        const auto splitters = TileSplittersOnScreen();
        const size_t index = request.value("splitter", size_t(0));
        if (index >= splitters.size() || !TabOnScreen(tab->id)) return fail("no such splitter on screen");
        const auto& splitter = splitters[index];
        const BPoint start((splitter.rect.left + splitter.rect.right) / 2, (splitter.rect.top + splitter.rect.bottom) / 2);
        const float position = request.value("position", 0.0f);
        const BPoint end = splitter.Horizontal() ? BPoint(start.x, position + (start.y - splitter.rect.top))
            : BPoint(position + (start.x - splitter.rect.left), start.y);
        auto post = [this](uint32 what, BPoint at, int32 buttons) {
            BMessage event(what);
            event.AddInt64("when", system_time());
            const BPoint screen = fPages->ConvertToScreen(at);
            event.AddPoint("screen_where", screen);
            event.AddPoint("where", ConvertFromScreen(screen));
            event.AddPoint("be:view_where", at);
            event.AddInt32("buttons", buttons);
            event.AddInt32("modifiers", 0);
            if (what == B_MOUSE_DOWN) event.AddInt32("clicks", 1);
            if (what == B_MOUSE_MOVED) event.AddInt32("be:transit", B_INSIDE_VIEW);
            event.AddInt32("_view_token", _get_object_token_(fPages));
            PostMessage(&event, fPages);
        };
        post(B_MOUSE_MOVED, start, 0);
        post(B_MOUSE_DOWN, start, B_PRIMARY_MOUSE_BUTTON);
        for (int step = 1; step <= 10; ++step)
            post(B_MOUSE_MOVED, start + BPoint((end.x - start.x) * step / 10, (end.y - start.y) * step / 10), B_PRIMARY_MOUSE_BUTTON);
        post(B_MOUSE_UP, end, 0);
        return json{{"from", {start.x, start.y}}, {"to", {end.x, end.y}}}.dump();
    }
    if (action == "pointer") {
        // Testing Compact and Focus Mode (#630): the real pointer to x, y in
        // the window (as input_server moves it), so the edges see it.
        const BPoint screen = ConvertToScreen(BPoint(request.value("x", 0.0f), request.value("y", 0.0f)));
        set_mouse_position(int32(screen.x), int32(screen.y));
        return json{{"screen", {screen.x, screen.y}}}.dump();
    }
    if (action == "strip_click") {
        // Testing the tab strip and the sidebar's foot (#629): a click at x,
        // y in the strip (y negative: from its bottom), button 1 or 2.
        const BRect bounds = fTabStrip->Bounds();
        float y = request.value("y", 0.0f);
        if (y < 0) y = bounds.bottom + 1 + y;
        const BPoint at(request.value("x", 0.0f), y);
        const int32 buttons = request.value("button", 1) == 2 ? B_SECONDARY_MOUSE_BUTTON : B_PRIMARY_MOUSE_BUTTON;
        for (uint32 what : {uint32(B_MOUSE_DOWN), uint32(B_MOUSE_UP)}) {
            BMessage event(what);
            event.AddInt64("when", system_time());
            const BPoint screen = fTabStrip->ConvertToScreen(at);
            event.AddPoint("screen_where", screen);
            event.AddPoint("where", ConvertFromScreen(screen));
            event.AddPoint("be:view_where", at);
            event.AddInt32("buttons", what == B_MOUSE_DOWN ? buttons : 0);
            event.AddInt32("modifiers", 0);
            if (what == B_MOUSE_DOWN) event.AddInt32("clicks", 1);
            event.AddInt32("_view_token", _get_object_token_(fTabStrip));
            PostMessage(&event, fTabStrip);
        }
        return json{{"at", {at.x, at.y}}, {"strip", Rect(fTabStrip->ConvertToScreen(bounds))}}.dump();
    }
    if (action == "sidebar_drag") {
        // Testing the tab sidebar: its edge pressed and dragged across by
        // position pixels, synthesized as app_server delivers it.
        if (!fTabStrip->Vertical()) return fail("the tabs are not in the sidebar (View › Vertical tabs)");
        const BRect bounds = fTabStrip->Bounds();
        const BPoint start(bounds.right - 1, std::floor((bounds.top + bounds.bottom) / 2));
        const BPoint end = start + BPoint(request.value("position", 0.0f), 0);
        auto post = [this](uint32 what, BPoint at, int32 buttons) {
            BMessage event(what);
            event.AddInt64("when", system_time());
            const BPoint screen = fTabStrip->ConvertToScreen(at);
            event.AddPoint("screen_where", screen);
            event.AddPoint("where", ConvertFromScreen(screen));
            event.AddPoint("be:view_where", at);
            event.AddInt32("buttons", buttons);
            event.AddInt32("modifiers", 0);
            if (what == B_MOUSE_DOWN) event.AddInt32("clicks", 1);
            if (what == B_MOUSE_MOVED) event.AddInt32("be:transit", B_INSIDE_VIEW);
            event.AddInt32("_view_token", _get_object_token_(fTabStrip));
            PostMessage(&event, fTabStrip);
        };
        post(B_MOUSE_MOVED, start, 0);
        post(B_MOUSE_DOWN, start, B_PRIMARY_MOUSE_BUTTON);
        for (int step = 1; step <= 12; ++step)
            post(B_MOUSE_MOVED, start + BPoint((end.x - start.x) * step / 12, 0), B_PRIMARY_MOUSE_BUTTON);
        post(B_MOUSE_UP, end, 0);
        return json{{"from", start.x}, {"to", end.x}, {"width", bounds.Width() + 1}}.dump();
    }
    if (action == "strip_drag" || action == "strip_release") {
        // Testing Split View: a drag along the tab strip, synthesized as
        // app_server delivers it (the pointer does not move): from the
        // middle of the tab to the point share of the way along tab with
        // (in its middle across the strip), the button held down until
        // strip_release when hold is set.
        static BPoint held;
        auto post = [this](uint32 what, BPoint at, int32 buttons) {
            BMessage event(what);
            event.AddInt64("when", system_time());
            const BPoint screen = fTabStrip->ConvertToScreen(at);
            event.AddPoint("screen_where", screen);
            event.AddPoint("where", ConvertFromScreen(screen));
            event.AddPoint("be:view_where", at);
            event.AddInt32("buttons", buttons);
            event.AddInt32("modifiers", 0);
            if (what == B_MOUSE_DOWN) event.AddInt32("clicks", 1);
            if (what == B_MOUSE_MOVED) event.AddInt32("be:transit", B_INSIDE_VIEW);
            event.AddInt32("_view_token", _get_object_token_(fTabStrip));
            PostMessage(&event, fTabStrip);
        };
        if (action == "strip_release") {
            post(B_MOUSE_UP, held, 0);
            return json{{"released", {held.x, held.y}}}.dump();
        }
        const BRect from = fTabStrip->TabFrame(tab->id);
        const BRect to = fTabStrip->TabFrame(request.value("with", int64(0)));
        if (!from.IsValid() || !to.IsValid()) return fail("both tabs must be in sight in the tab strip");
        const float share = std::clamp(request.value("share", 0.5f), -0.5f, 1.5f);
        const BPoint start((from.left + from.right) / 2, (from.top + from.bottom) / 2);
        const BPoint end = fTabStrip->Vertical() ? BPoint((to.left + to.right) / 2, to.top + share * to.Height())
            : BPoint(to.left + share * to.Width(), (to.top + to.bottom) / 2);
        post(B_MOUSE_MOVED, start, 0);
        post(B_MOUSE_DOWN, start, B_PRIMARY_MOUSE_BUTTON);
        for (int step = 1; step <= 12; ++step)
            post(B_MOUSE_MOVED, start + BPoint((end.x - start.x) * step / 12, (end.y - start.y) * step / 12), B_PRIMARY_MOUSE_BUTTON);
        held = end;
        if (!request.value("hold", false)) post(B_MOUSE_UP, end, 0);
        return json{{"from", {start.x, start.y}}, {"to", {end.x, end.y}}, {"held", request.value("hold", false)}}.dump();
    }
    if (action == "input") {
        // Synthesized input, posted to the page view as app_server would
        // deliver it (no input_server, the pointer does not move).
        const std::string kind = request.value("kind", "");
        BWebKitView* view = tab->view;
        if (request.value("activate", false)) {
            if (tab->id != fSelected) SelectTab(tab->id);
            Activate(true);
        }
        if (tab->id != fSelected) return fail("the tab is not selected: input goes to the page on screen (pass activate)");
        if (const std::string extension = request.value("extension", ""); !extension.empty()) {
            // An extension's toolbar button instead of the page: move (the
            // pointer reaching it, which pre-loads its popup) or click
            // (reaching it, then pressing it), without moving the pointer.
            const std::string name = "extension-action-" + extension;
            auto found = std::find_if(fExtensionActionButtons.begin(), fExtensionActionButtons.end(),
                [&](ExtensionActionButton* button) { return name == button->Name(); });
            if (found == fExtensionActionButtons.end()) return fail("no toolbar button for extension " + extension);
            ExtensionActionButton* button = *found;
            if (kind != "move" && kind != "click") return fail("an extension's button takes kind move or click");
            BMessage moved(B_MOUSE_MOVED);
            moved.AddInt64("when", system_time());
            const BPoint screen = button->ConvertToScreen(BPoint(4, 4));
            moved.AddPoint("screen_where", screen);
            moved.AddPoint("where", ConvertFromScreen(screen));
            moved.AddPoint("be:view_where", BPoint(4, 4));
            moved.AddInt32("buttons", 0);
            moved.AddInt32("be:transit", B_ENTERED_VIEW);
            moved.AddInt32("_view_token", _get_object_token_(button));
            PostMessage(&moved, button);
            if (kind == "click") button->Invoke();
            return json{{"tab", tabName(*tab)}, {"sent", kind}, {"extension", extension}}.dump();
        }
        const BRect bounds = view->Bounds();
        BPoint at(request.value("x", bounds.Width() / 2), request.value("y", bounds.Height() / 2));
        if (!bounds.Contains(at)) return fail("the point is outside the page view (" + std::to_string(int(bounds.Width() + 1))
            + "×" + std::to_string(int(bounds.Height() + 1)) + ")");
        const BPoint screen = view->ConvertToScreen(at);
        const BPoint inWindow = ConvertFromScreen(screen);
        const uint32 modifiers = Modifiers(request);
        auto mouse = [&](uint32 what, int32 buttons, int32 clicks) {
            BMessage event(what);
            event.AddInt64("when", system_time());
            event.AddPoint("screen_where", screen);
            event.AddPoint("where", inWindow);
            event.AddPoint("be:view_where", at);
            event.AddInt32("buttons", buttons);
            event.AddInt32("modifiers", modifiers);
            if (what == B_MOUSE_DOWN) event.AddInt32("clicks", clicks);
            if (what == B_MOUSE_MOVED) event.AddInt32("be:transit", B_INSIDE_VIEW);
            event.AddInt32("_view_token", _get_object_token_(view));
            PostMessage(&event, view);
        };
        if (kind == "move") mouse(B_MOUSE_MOVED, 0, 0);
        else if (kind == "click" || kind == "down" || kind == "up") {
            const std::string button = request.value("button", "left");
            const int32 buttons = button == "right" ? B_SECONDARY_MOUSE_BUTTON : button == "middle" ? B_TERTIARY_MOUSE_BUTTON
                : B_PRIMARY_MOUSE_BUTTON;
            const int32 clicks = std::clamp(request.value("clicks", 1), 1, 3);
            if (kind == "click") mouse(B_MOUSE_MOVED, 0, 0);
            for (int32 click = 1; click <= (kind == "click" ? clicks : 1); ++click) {
                if (kind != "up") mouse(B_MOUSE_DOWN, buttons, kind == "click" ? click : clicks);
                if (kind != "down") mouse(B_MOUSE_UP, 0, 0);
            }
        } else if (kind == "scroll") {
            // One wheel message per notch, as a mouse sends them; a burst
            // paced in time goes through the scroll tool's burst instead.
            const double dx = request.value("dx", 0.0), dy = request.value("dy", 3.0);
            const int phase = request.value("phase", 0);
            BMessage event(B_MOUSE_WHEEL_CHANGED);
            event.AddInt64("when", system_time());
            if (phase) {
                // As air/OS's input server sends a touchpad's scroll gesture:
                // whole steps (none here) and the movement in fractions.
                event.AddFloat("be:wheel_delta_x", 0);
                event.AddFloat("be:wheel_delta_y", 0);
                event.AddFloat("be:wheel_precise_delta_x", phase == 3 ? 0 : float(dx));
                event.AddFloat("be:wheel_precise_delta_y", phase == 3 ? 0 : float(dy));
                event.AddInt32("be:wheel_phase", phase);
            } else {
                event.AddFloat("be:wheel_delta_x", float(dx));
                event.AddFloat("be:wheel_delta_y", float(dy));
            }
            event.AddPoint("summit:view_where", at);
            event.AddInt32("_view_token", _get_object_token_(view));
            PostMessage(&event, view);
        } else if (kind == "text" || kind == "key") {
            // Its keys reach the page below; the user's go to what is shown.
            if (TabCard(*tab) == view) view->MakeFocus(true);
            auto key = [&](const std::string& bytes, int32 code, char raw) {
                for (uint32 what : { uint32(B_KEY_DOWN), uint32(B_KEY_UP) }) {
                    BMessage event(what);
                    event.AddInt64("when", system_time());
                    event.AddInt32("modifiers", int32(modifiers));
                    event.AddInt32("key", code);
                    event.AddInt32("raw_char", raw);
                    event.AddString("bytes", bytes.c_str());
                    for (char byte : bytes) event.AddInt8("byte", byte);
                    PostMessage(&event, view);
                }
            };
            if (kind == "text") {
                const std::string typed = request.value("text", "");
                for (size_t i = 0; i < typed.size();) {
                    size_t length = 1;
                    const unsigned char lead = typed[i];
                    if (lead >= 0xF0) length = 4; else if (lead >= 0xE0) length = 3; else if (lead >= 0xC0) length = 2;
                    const std::string character = typed.substr(i, length);
                    key(character, 0, length == 1 ? character[0] : 0);
                    i += length;
                }
            } else {
                std::string name = request.value("key", "");
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
                const NamedKey* named = nullptr;
                for (const auto& candidate : kKeys) if (name == candidate.name) named = &candidate;
                if (name == "escape" && fPageMenu.IsValid()) {
                    // The page's context menu has the keyboard, as it would
                    // for a real Escape.
                    fPageMenu.SendMessage(CancellableMenu::kMenuCancel);
                    return json{{"tab", tabName(*tab)}, {"sent", "escape to the context menu"}}.dump();
                }
                if (named) {
                    const std::string bytes(1, named->byte);
                    key(bytes, named->code, named->byte);
                } else if (name.size() == 1) key(name, 0, name[0]);
                else return fail("unknown key \"" + name + "\" (enter, tab, escape, backspace, delete, space, arrows, "
                    "home, end, pageup, pagedown, f1-f12, or one character)");
            }
        } else return fail("unknown input kind \"" + kind + "\"");
        return json{{"tab", tabName(*tab)}, {"sent", kind}, {"x", at.x}, {"y", at.y}}.dump();
    }
    if (action == "burst") {
        BMessage burst(kSimulateScroll), reply;
        burst.AddBool("mcp", true);
        burst.AddInt32("count", std::clamp(request.value("count", 30), 1, 10000));
        burst.AddInt32("interval_ms", std::clamp(request.value("interval_ms", 16), 0, 1000));
        burst.AddFloat("delta", float(request.value("delta", 3.0)));
        burst.AddFloat("delta_x", float(request.value("delta_x", 0.0)));
        if (request.contains("gesture")) {
            for (const auto& step : request["gesture"]) {
                burst.AddFloat("gesture_delay_ms", step.at(0).get<float>());
                burst.AddFloat("gesture_dx", step.at(1).get<float>());
                burst.AddFloat("gesture_dy", step.at(2).get<float>());
            }
        }
        if (request.contains("x") || request.contains("y")) {
            const BRect bounds = tab->view->Bounds();
            burst.AddPoint("at", BPoint(request.value("x", bounds.Width() / 2), request.value("y", bounds.Height() / 2)));
        }
        if (request.value("activate", false)) {
            if (tab->id != fSelected) SelectTab(tab->id);
            Activate(true);
        }
        if (tab->id != fSelected) return fail("the tab is not selected");
        SimulateScroll(burst, reply);
        if (const char* error = nullptr; reply.FindString("error", &error) == B_OK) return fail(error);
        return json{{"tab", tabName(*tab)}, {"burst", "started"}}.dump();
    }
    return fail("unknown action \"" + action + "\"");
}

bool BrowserWindow::McpWithView(int64 id, const std::function<void(BWebKitView&)>& function)
{
    if (id) UsePin(id);
    Tab* tab = id ? FindTabByID(id) : ActiveTab();
    if (!tab || !tab->view || !MayShow(*tab)) return false;
    function(*tab->view);
    return true;
}

// Agent browsing (#648) -------------------------------------------------

namespace {
// Identifiers of McpAgent scripts' results, apart from the window's others.
constexpr uint64 kMcpIsolatedBase = 0x6d63700000000000ULL;
constexpr size_t kMcpIsolatedMost = 32;
bool AgentPage(const std::string& url)
{
    return url.starts_with("https://") || url.starts_with("http://") || url.starts_with("file://");
}
}

bool BrowserWindow::McpIsolated(BMessage* message)
{
    const json request = json::parse(message->GetString("request", "{}"), nullptr, false);
    if (!request.is_object() || request.value("action", "") != "isolated") return false;
    auto fail = [message](const std::string& error) { McpReply(message, json{{"error", error}}); return true; };
    if (fPrivate && !McpPrivateWindowsAllowed())
        return fail("private and Tor windows are not open to MCP clients (Settings › Developer)");
    const int64 tabID = request.value("tab", int64(0));
    if (tabID) UsePin(tabID);
    Tab* tab = tabID ? FindTabByID(tabID) : ActiveTab();
    if (!tab) return fail("This window has no tab " + std::to_string(tabID));
    if (tab->offTheRecord && !McpPrivateWindowsAllowed())
        return fail("off-the-record tabs are not open to MCP clients (Settings › Developer)");
    if (!tab->view || tab->errorView || tab->safetyView || !AgentPage(tab->url))
        return fail("The tab shows no web page (an error, a Summit page or an unloaded tab): open or reload one");
    if (fMcpIsolated.size() >= kMcpIsolatedMost) return fail("Too many page scripts are waiting in this window");
    const uint64 identifier = kMcpIsolatedBase + ++fMcpIsolatedNext;
    fMcpIsolated[identifier].reset(DetachCurrentMessage());
    tab->view->EvaluateJavaScriptIsolated(request.value("script", "").c_str(), BMessenger(this), identifier, tab->loadGeneration, true);
    return true;
}

bool BrowserWindow::McpIsolatedResult(const BMessage& result)
{
    const uint64 identifier = result.GetUInt64("identifier", 0);
    auto pending = fMcpIsolated.find(identifier);
    if (pending == fMcpIsolated.end()) return identifier > kMcpIsolatedBase && identifier <= kMcpIsolatedBase + fMcpIsolatedNext;
    std::unique_ptr<BMessage> request = std::move(pending->second);
    fMcpIsolated.erase(pending);
    if (const char* error = nullptr; result.FindString("error", &error) == B_OK) {
        McpReply(request.get(), json{{"error", std::string(error) == "The document changed"
            ? std::string("The page changed or is still loading: wait for it, then take a new snapshot") : std::string(error)}});
        return true;
    }
    McpReply(request.get(), json{{"result", result.GetString("result", "")}});
    return true;
}

void BrowserWindow::AgentTabsChanged()
{
    auto& clients = mcp::Clients::Shared();
    const int64_t now = mcp::SteadySeconds();
    const std::string prefix = std::to_string(fKey) + ".";
    auto idOf = [&prefix](const std::string& name) -> int64 {
        if (!name.starts_with(prefix)) return 0;
        return std::strtoll(name.c_str() + prefix.size(), nullptr, 10);
    };
    std::set<int64> agentTabs;
    std::string session, client;
    // Seconds until something shown here lapses; 0: nothing does.
    int64_t lapse = clients.Active(now).seconds;
    int64_t newest = 0;
    for (const auto& item : clients.DrivenTabs(now)) {
        const int64 id = idOf(item.tab);
        if (!id || !FindTabByID(id)) continue;
        agentTabs.insert(id);
        const int64_t left = item.when + mcp::Clients::kDrivingSeconds - now;
        lapse = lapse ? std::min(lapse, left) : left;
        if (id == fSelected && item.when >= newest) {
            // The tooltip names the client that acted last.
            newest = item.when;
            session = item.session;
            client = item.client.empty() ? "An MCP client" : item.client;
        }
    }
    for (const auto& tab : fTabs) {
        std::string owner;
        if (!clients.AgentTab(prefix + std::to_string(tab.id), &owner)) continue;
        agentTabs.insert(tab.id);
        if (tab.id == fSelected && session.empty()) {
            const auto caller = clients.Find(owner);
            session = owner;
            client = caller && !caller->client.empty() ? caller->client : "An MCP client";
        }
    }
    // The robot and the driven tabs lapse kDrivingSeconds after a client's
    // last action: look again then.
    fAgentRunner.reset();
    if (lapse > 0) {
        BMessage again(kAgentTabsChanged);
        fAgentRunner = std::make_unique<BMessageRunner>(BMessenger(this), &again,
            bigtime_t(lapse) * 1000000, 1);
    }
    const bool changed = agentTabs != fAgentTabs;
    fAgentTabs = std::move(agentTabs);
    fAgentSession = session;
    fAgentClient = client;
    ShowRemoteControl();
    if (changed) RefreshChrome();
}

void BrowserWindow::CloseAgentTabs(const BMessage& message)
{
    // A session ended (DELETE, idle, Stop): the tabs it opened close.
    const std::string prefix = std::to_string(fKey) + ".";
    std::vector<int64> ids;
    const char* name = nullptr;
    for (int32 i = 0; message.FindString("tab", i, &name) == B_OK; ++i)
        if (std::string_view(name).starts_with(prefix))
            if (const int64 id = std::strtoll(name + prefix.size(), nullptr, 10); id && FindTabByID(id)) ids.push_back(id);
    for (const int64 id : ids)
        if (FindTabByID(id)) CloseTab(id);
    AgentTabsChanged();
}
}
#endif

#include "LiveFolders.h"
#include "MainThread.h"
#include "Menu.h"
#include "Paint.h"
#include "PanelDialog.h"
#include "core/SpaceLock.h"
#include "core/EngineCookies.h"
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include "core/OwnConnections.h"
#include "core/SyncVault.h"
#include "core/TabOrganizer.h"
#include "core/UserAgent.h"
#include "Bookmarks.h"
#include "OwnPages.h"
#include "core/Feeds.h"
#include <WebKit/WKPage.h>
#include <objbase.h>
#include <thread>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr size_t kMostBytes = 2 * 1024 * 1024;

struct Answer {
    int status = 0; // 0: none
    std::string body;
};

// As the browser would ask, with the cookies it has for the site. Redirects
// are answers: the cookies reach no other address.
Answer ask(const fs::path& jar, const std::string& url, const std::string& agent)
{
    std::string cookies, error;
    // Without its cookies the site answers as to anyone: say "no answer".
    if (!CookieHeader(jar, url, {}, cookies, error)) return {};
    Answer answer;
    network::OwnRequest request(url);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr, "Accept: application/json"), curl_slist_free_all);
    if (auto* easy = request.Handle()) {
        curl_easy_setopt(easy, CURLOPT_USERAGENT, agent.c_str());
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers.get());
        if (!cookies.empty()) curl_easy_setopt(easy, CURLOPT_COOKIE, cookies.c_str());
        request.Protocols("http,https", "https", 0);
        request.TimeLimit(std::chrono::seconds(30));
        request.Body(+[](char* data, size_t size, size_t count, void* context) -> size_t {
            auto& body = *static_cast<std::string*>(context);
            if (body.size() + size * count > kMostBytes) return 0;
            body.append(data, size * count);
            return size * count;
        }, &answer.body);
        curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 15L);
        if (request.Perform() == CURLE_OK) answer.status = int(request.Status());
    }
    sync::Erase(cookies);
    return answer;
}

std::wstring plain(const std::string& text)
{
    auto wideText = wide(text);
    for (auto& c : wideText) if (c < 32) c = L' ';
    return wideText;
}
}

LiveFolders::LiveFolders(Application& app) : app(app) { schedule(); }

LiveFolders::~LiveFolders()
{
    if (timer) KillTimer(nullptr, timer);
}

const live::Folder* LiveFolders::find(const std::string& id) const
{
    const auto found = std::ranges::find(folders(), id, &live::Folder::id);
    return found == folders().end() ? nullptr : &*found;
}

std::vector<live::Folder> LiveFolders::foldersFor(const Window& window) const
{
    if (window.privateMode) return {};
    auto shown = folders();
    // Without its space it shows everywhere rather than nowhere.
    std::erase_if(shown, [&](const auto& folder) { return !folder.space.empty() && !spacelock::MayShow(app.profile, folder.space); });
    std::erase_if(shown, [&](const auto& folder) { return !folder.space.empty() && HasSpace(app.spaces(), folder.space) && folder.space != window.activeSpace().id; });
    return shown;
}

const live::State& LiveFolders::state(const std::string& id) const
{
    static const live::State never;
    const auto found = states.find(id);
    return found == states.end() ? never : found->second;
}

std::string LiveFolders::message(const live::Folder& folder) const
{
    if (folder.service != live::Service::Feed && !OwnConnectionAllowed("live-folders")) return "Live folders are off in Summit’s own connections.";
    const auto& now = state(folder.id);
    if (now.status == live::State::Status::Never) return "Loading…";
    if (auto text = live::Message(folder, now); !text.empty()) return text;
    return now.rows.empty() ? "Nothing here." : "";
}

std::string LiveFolders::save(live::Folder folder)
{
    const bool added = folder.id.empty();
    // Before Problem(): a folder without one is refused.
    if (added) {
        GUID id;
        if (FAILED(CoCreateGuid(&id))) return "The folder could not be made.";
        char text[33];
        std::snprintf(text, sizeof text, "%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x", id.Data1, id.Data2, id.Data3, id.Data4[0], id.Data4[1], id.Data4[2],
            id.Data4[3], id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7]);
        folder.id = text;
    }
    folder = live::Cleaned(std::move(folder));
    if (auto wrong = live::Problem(folder); !wrong.empty()) return wrong;
    auto& all = app.profile.liveFolders;
    if (added) {
        if (all.size() >= live::kMaxFolders) return "There can be " + std::to_string(live::kMaxFolders) + " live folders.";
        all.push_back(folder);
    } else {
        const auto found = std::ranges::find(all, folder.id, &live::Folder::id);
        if (found == all.end()) return "This folder was removed.";
        // Another list: not the old rows under its name.
        if (live::RequestURL(*found) != live::RequestURL(folder) || found->query != folder.query || found->hideDrafts != folder.hideDrafts) {
            states.erase(folder.id);
            asking.erase(folder.id);
        }
        *found = folder;
    }
    app.schedule();
    changed();
    return {};
}

void LiveFolders::remove(const std::string& id)
{
    if (std::erase_if(app.profile.liveFolders, [&](const auto& folder) { return folder.id == id; })) app.schedule();
    changed();
}

void LiveFolders::setCollapsed(const std::string& id, bool collapsed)
{
    for (auto& folder : app.profile.liveFolders)
        if (folder.id == id && folder.collapsed != collapsed) {
            folder.collapsed = collapsed;
            app.schedule();
            tell();
            shown();
        }
}

void LiveFolders::refresh(const std::string& id)
{
    const auto* folder = find(id);
    if (folder && folder->service == live::Service::Feed) app.feeds->refresh(folder->query);
    else if (folder && live::Due(state(id), true, std::time(nullptr), true)) ask(*folder);
}

void LiveFolders::open(Window& window, const std::string& url, bool background)
{
    if (url == kFeedsPage) return BookmarkPages::show(window, kFeedsPage);
    const auto container = window.spaceContainer();
    if (!background) {
        std::vector<LoadedTab> open;
        for (const auto& each : app.windows)
            if (!each->privateMode && !each->closing)
                for (const auto& tab : each->tabs) if (!tab->lockedAway() && !tab->unrecorded()) open.push_back({ tab->id, tab->record.url, tab->container, each.get() == &window, tab->lastUsed });
        const auto id = FindOpenTab(open, url, container, SwitchToOpen::Everywhere);
        for (const auto& each : app.windows) {
            if (!id || !each->findTab(id)) continue;
            each->selectTab(id);
            if (each.get() != &window) {
                if (IsIconic(each->hwnd)) ShowWindow(each->hwnd, SW_RESTORE);
                SetForegroundWindow(each->hwnd);
            }
            return;
        }
    }
    window.open({ url }, !background, nullptr, nullptr, container);
}

bool LiveFolders::visible(const live::Folder& folder) const
{
    if (folder.collapsed) return false;
    return !app.sessionLocked && std::ranges::any_of(app.windows, [](const auto& window) {
        return !window->closing && window->liveList && window->liveList->on() && !IsIconic(window->hwnd) && !coveredWindow(window->hwnd, &window->sideRect);
    });
}

void LiveFolders::shown()
{
    if (folders().empty() || !OwnConnectionAllowed("live-folders")) return;
    const auto now = std::time(nullptr);
    for (const auto& folder : std::vector<live::Folder>(folders()))
        if (folder.service != live::Service::Feed && live::Due(state(folder.id), true, now) && visible(folder)) ask(folder);
}

void LiveFolders::changed()
{
    const auto gone = [this](const auto& each) { return !find(each.first); };
    std::erase_if(states, gone);
    std::erase_if(asking, gone);
    schedule();
    tell();
    shown();
}

// The timer runs only while there are folders.
void LiveFolders::schedule()
{
    if (folders().empty() == !timer) return;
    if (timer) {
        KillTimer(nullptr, std::exchange(timer, 0));
        return;
    }
    timer = SetTimer(nullptr, 0, 30000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (auto* app = Application::shared; app && app->live) app->live->shown();
    });
}

// Those of a feed ask nobody: what it has is here (#1368).
void LiveFolders::readFeeds(bool again)
{
    if (!app.feeds) return;
    for (const auto& folder : folders())
        if (folder.service == live::Service::Feed && (again || !states.contains(folder.id))) live::ReadFeed(folder, states[folder.id], app.feeds->store());
}

void LiveFolders::attach(Window& window)
{
    if (window.liveList || foldersFor(window).empty()) return;
    readFeeds(false);
    window.liveList = std::make_unique<LiveList>(window);
    window.liveList->restyle();
    window.liveList->refresh();
}

void LiveFolders::tell()
{
    readFeeds(true);
    for (const auto& window : app.windows) {
        if (window->closing) continue;
        attach(*window);
        if (window->liveList) window->liveList->refresh();
    }
}

void LiveFolders::ask(const live::Folder& folder)
{
    if (asking.contains(folder.id) || !OwnConnectionAllowed("live-folders")) return;
    // The browser's own name for itself: the one the pages get.
    std::string agent { FindUserAgentPreset(app.profile.userAgent).agent };
    for (const auto& window : app.windows)
        if (agent.empty() && !window->privateMode)
            for (const auto& tab : window->tabs)
                if (agent.empty() && tab->page) agent = utf8(string(adopt(WKPageCopyUserAgent(tab->page)).get()));
    if (agent.empty()) agent = network::kBackgroundUserAgent;
    const auto request = nextRequest++;
    asking[folder.id] = request;
    std::thread([folder, request, agent, jar = app.path.parent_path() / L"Data" / L"Cookies.sqlite"] {
        auto answer = std::make_shared<Answer>(win::ask(jar, live::RequestURL(folder), agent));
        onMain([folder, request, answer] {
            auto* self = Application::shared ? Application::shared->live.get() : nullptr;
            // Removed or changed since.
            const auto asked = self ? self->asking.find(folder.id) : decltype(self->asking.end()) {};
            if (!self || asked == self->asking.end() || asked->second != request) return;
            self->asking.erase(asked);
            auto& state = self->states[folder.id];
            const auto now = std::time(nullptr);
            if (answer->status) live::Read(folder, state, answer->status, answer->body, now);
            else live::Failed(state, now);
            self->tell();
        });
    }).detach();
}

// ---- The list ----

LiveList::LiveList(Window& window) : window(window)
{
    tree = CreateWindowExW(0, WC_TREEVIEWW, L"Live folders", WS_CHILD | WS_CLIPSIBLINGS | TVS_FULLROWSELECT | TVS_TRACKSELECT | TVS_INFOTIP | TVS_NONEVENHEIGHT | TVS_NOHSCROLL,
        0, 0, 0, 0, window.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!tree) return;
    TreeView_SetExtendedStyle(tree, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(tree, proc, 1, reinterpret_cast<DWORD_PTR>(this));
}

// The middle button opens a row in the background.
LRESULT CALLBACK LiveList::proc(HWND tree, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<LiveList*>(data);
    if (message == WM_MBUTTONUP) {
        TVHITTESTINFO hit { { GET_X_LPARAM(l), GET_Y_LPARAM(l) }, 0, nullptr };
        if (const auto* line = self.at(TreeView_HitTest(tree, &hit)); line && !line->url.empty()) self.choose(Line(*line), true);
        return 0;
    }
    // Return and Space would beep.
    if (message == WM_CHAR && (w == L'\r' || w == L' ')) return 0;
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS) InvalidateRect(tree, nullptr, FALSE);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(tree, proc, 1);
        self.tree = nullptr;
    }
    // A theme stays where it is while the rows move over it.
    if ((message == WM_VSCROLL || message == WM_MOUSEWHEEL || message == WM_KEYDOWN) && self.window.sideTheme()) {
        const auto answer = DefSubclassProc(tree, message, w, l);
        InvalidateRect(tree, nullptr, FALSE);
        return answer;
    }
    return DefSubclassProc(tree, message, w, l);
}

void LiveList::restyle()
{
    if (!tree) return;
    setWindowTheme(tree, window.dark ? L"DarkMode_Explorer" : L"Explorer");
    const auto color = window.sideColors();
    TreeView_SetBkColor(tree, color.strip);
    TreeView_SetTextColor(tree, color.ink);
    SendMessageW(tree, WM_SETFONT, reinterpret_cast<WPARAM>(window.smallFont), FALSE);
    TreeView_SetItemHeight(tree, window.px(20));
    TreeView_SetIndent(tree, window.px(8));
    fit();
    InvalidateRect(tree, nullptr, TRUE);
}

std::vector<LiveList::Line> LiveList::lines() const
{
    std::vector<Line> all;
    const auto& live = *window.app.live;
    for (const auto& folder : live.foldersFor(window)) {
        const auto& state = live.state(folder.id);
        const size_t count = state.rows.size() + state.more;
        auto name = plain(live::FolderName(folder, window.app.feeds ? &window.app.feeds->store() : nullptr));
        all.push_back({ Line::Folder, folder.id, {}, count ? name + L" (" + std::to_wstring(count) + L")" : name, {}, name, {}, folder.collapsed });
        for (const auto& row : state.rows) {
            Line line { Line::Row, folder.id, row.url, plain(row.title), {}, {}, row.state };
            // The state first: a narrow list keeps it.
            line.detail = row.state == live::Row::State::Post ? plain(row.place) : wide(live::StateName(row.state)) + L" · " + plain(row.place);
            line.tip = line.detail.empty() ? line.text : line.text + L"\n" + line.detail;
            if (!row.author.empty()) line.tip += L"\nBy " + plain(row.author);
            if (row.comments > 0) line.tip += (row.author.empty() ? L"\n" : L" · ") + std::to_wstring(row.comments) + (row.comments == 1 ? L" comment" : L" comments");
            all.push_back(std::move(line));
        }
        if (state.more) all.push_back({ Line::Link, folder.id, live::PageURL(folder), std::to_wstring(state.more) + L" more…" });
        if (const auto text = live.message(folder); !text.empty()) {
            all.push_back({ Line::Note, folder.id, {}, plain(text) });
            if (state.status == live::State::Status::SignedOut) all.push_back({ Line::Link, folder.id, live::PageURL(folder), L"Open the sign-in page" });
        }
    }
    return all;
}

const LiveList::Line* LiveList::at(HTREEITEM item) const
{
    const auto found = item ? std::ranges::find(items, item) : items.end();
    return found == items.end() ? nullptr : &shown[size_t(found - items.begin())];
}

// A row's height, in the list's item heights.
int LiveList::units(const Line& line, int width) const
{
    if (line.kind == Line::Row) return 2;
    if (line.kind != Line::Note) return 1;
    auto dc = GetDC(tree);
    auto old = SelectObject(dc, window.smallFont);
    RECT area { 0, 0, std::max(window.px(60), width - window.px(38)), 0 };
    DrawTextW(dc, line.text.c_str(), -1, &area, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    SelectObject(dc, old);
    ReleaseDC(tree, dc);
    return std::max(1, (int(area.bottom) + window.px(4) + window.px(20) - 1) / window.px(20));
}

void LiveList::refresh()
{
    if (!tree) return;
    auto next = lines();
    if (next == shown) return;
    const bool some = !shown.empty() || !next.empty();
    const int before = height();
    // The keyboard's place and the scroll position are kept.
    const auto* current = at(TreeView_GetSelection(tree));
    const auto place = current ? std::optional<Line>(*current) : std::nullopt;
    const auto* first = at(TreeView_GetFirstVisible(tree));
    const auto top = first ? std::optional<Line>(*first) : std::nullopt;
    const auto same = [](const std::optional<Line>& a, const Line& b) { return a && a->kind == b.kind && a->folder == b.folder && a->url == b.url; };
    filling = true;
    SendMessageW(tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree);
    items.clear();
    shown = std::move(next);
    HTREEITEM parent = nullptr, chosen = nullptr, scroll = nullptr;
    for (const auto& line : shown) {
        // What a screen reader says: the state is only a mark otherwise.
        auto text = line.detail.empty() ? line.text : line.text + L", " + line.detail;
        TVINSERTSTRUCTW item {};
        item.hParent = line.kind == Line::Folder ? TVI_ROOT : parent;
        item.hInsertAfter = TVI_LAST;
        item.itemex.mask = TVIF_TEXT | TVIF_INTEGRAL | TVIF_CHILDREN;
        item.itemex.pszText = text.data();
        item.itemex.iIntegral = units(line, width);
        item.itemex.cChildren = line.kind == Line::Folder;
        const auto handle = TreeView_InsertItem(tree, &item);
        items.push_back(handle);
        if (line.kind == Line::Folder) parent = handle;
        if (same(place, line)) chosen = handle;
        if (same(top, line)) scroll = handle;
    }
    for (size_t i = 0; i < shown.size(); ++i)
        if (shown[i].kind == Line::Folder && !shown[i].collapsed) TreeView_Expand(tree, items[i], TVE_EXPAND);
    if (chosen) TreeView_SelectItem(tree, chosen);
    if (scroll) TreeView_Select(tree, scroll, TVGN_FIRSTVISIBLE);
    SendMessageW(tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree, nullptr, TRUE);
    filling = false;
    if (some && window.vertical() && IsWindowVisible(window.hwnd)) {
        // The tabs have more or less room: the selected one stays in view.
        if (height() != before) window.revealSelected = true;
        window.layout();
        window.invalidate();
    }
}

int LiveList::height() const
{
    int count = 0;
    bool open = true;
    for (size_t i = 0; i < shown.size(); ++i) {
        const auto& line = shown[i];
        if (line.kind == Line::Folder || open) count += units(line, width);
        if (line.kind == Line::Folder) open = !line.collapsed;
    }
    return count * window.px(20);
}

int LiveList::wanted(int wide, int room)
{
    if (!tree || shown.empty()) return 0;
    if (width != wide) {
        width = wide;
        fit();
    }
    // The tabs keep half.
    return std::min(height() + window.px(9), room / 2);
}

// The notes wrap to the width.
void LiveList::fit()
{
    for (size_t i = 0; i < items.size(); ++i) {
        if (shown[i].kind != Line::Note) continue;
        TVITEMEXW item {};
        item.mask = TVIF_HANDLE | TVIF_INTEGRAL;
        item.hItem = items[i];
        item.iIntegral = units(shown[i], width);
        TreeView_SetItem(tree, &item);
    }
}

void LiveList::place(const RECT& area)
{
    if (!tree) return;
    const bool show = !IsRectEmpty(&area), was = on();
    if (!show && GetFocus() == tree) SetFocus(window.hwnd);
    if (show) SetWindowPos(tree, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
    // Its part of the theme is another one at another place.
    if (show && window.sideTheme()) InvalidateRect(tree, nullptr, FALSE);
    if (show == was) return;
    ShowWindow(tree, show ? SW_SHOWNA : SW_HIDE);
    // Later: the window is still being laid out.
    if (show) onMain([] { if (auto* app = Application::shared; app && app->live) app->live->shown(); });
}

void LiveList::focus()
{
    if (!TreeView_GetSelection(tree) && !items.empty()) TreeView_SelectItem(tree, items.front());
    SetFocus(tree);
}

void LiveList::choose(const Line& line, bool background)
{
    auto& live = *window.app.live;
    if (line.kind == Line::Folder) live.setCollapsed(line.folder, !line.collapsed);
    else if (!line.url.empty()) live.open(window, line.url, background);
}

bool LiveList::notify(const NMHDR& header, LRESULT& result)
{
    if (!tree || header.hwndFrom != tree) return false;
    result = 0;
    // What it does makes the list again: never from inside its own message.
    const auto later = [this](const Line& line, bool background) {
        onMain([hwnd = window.hwnd, line, background] {
            for (auto& each : Application::shared->windows)
                if (each->hwnd == hwnd && !each->closing && each->liveList) return each->liveList->choose(line, background);
        });
    };
    switch (header.code) {
    case NM_CUSTOMDRAW:
        result = draw(*reinterpret_cast<NMTVCUSTOMDRAW*>(const_cast<NMHDR*>(&header)));
        break;
    case NM_CLICK: case NM_DBLCLK: {
        TVHITTESTINFO hit {};
        GetCursorPos(&hit.pt);
        ScreenToClient(tree, &hit.pt);
        if (const auto* line = at(TreeView_HitTest(tree, &hit)); line && (header.code == NM_CLICK || line->kind == Line::Folder)) later(*line, GetKeyState(VK_CONTROL) < 0);
        result = header.code == NM_DBLCLK;
        break;
    }
    case TVN_ITEMEXPANDEDW:
        // By the arrow keys or a screen reader.
        if (const auto& changed = reinterpret_cast<const NMTREEVIEWW&>(header); !filling)
            if (const auto* line = at(changed.itemNew.hItem); line && line->collapsed == bool(changed.action & TVE_EXPAND)) later(*line, false);
        break;
    case TVN_GETINFOTIPW: {
        auto& tip = *reinterpret_cast<NMTVGETINFOTIPW*>(const_cast<NMHDR*>(&header));
        if (const auto* line = at(tip.hItem)) lstrcpynW(tip.pszText, (line->tip.empty() ? line->text : line->tip).c_str(), tip.cchTextMax);
        break;
    }
    }
    return true;
}

LRESULT LiveList::draw(NMTVCUSTOMDRAW& drawing)
{
    if (drawing.nmcd.dwDrawStage == CDDS_PREPAINT) {
        if (window.sideTheme()) {
            // Under the rows and where there are none.
            RECT area {}, behind;
            GetClientRect(tree, &area);
            behind = area;
            MapWindowPoints(tree, window.hwnd, reinterpret_cast<POINT*>(&behind), 2);
            window.paintSide({ drawing.nmcd.hdc }, behind, { area.left - behind.left, area.top - behind.top });
        }
        return CDRF_NOTIFYITEMDRAW;
    }
    const auto* line = at(reinterpret_cast<HTREEITEM>(drawing.nmcd.dwItemSpec));
    if (drawing.nmcd.dwDrawStage != CDDS_ITEMPREPAINT || !line) return CDRF_DODEFAULT;
    // It also asks for rows out of view.
    if (IsRectEmpty(&drawing.nmcd.rc)) return CDRF_SKIPDEFAULT;
    // On a theme a link has the ink's color: the accent may not be readable on it.
    RECT behind = drawing.nmcd.rc;
    MapWindowPoints(tree, window.hwnd, reinterpret_cast<POINT*>(&behind), 2);
    auto color = window.sideColors(&behind);
    if (window.sideTheme()) color.accent = color.ink;
    const Painter paint { drawing.nmcd.hdc };
    SetBkMode(paint.dc, TRANSPARENT);
    const auto px = [this](int n) { return window.px(n); };
    RECT area = drawing.nmcd.rc;
    const bool here = (drawing.nmcd.uItemState & CDIS_SELECTED) && GetFocus() == tree, hot = (drawing.nmcd.uItemState & CDIS_HOT) && line->kind != Line::Note;
    const auto back = here || hot ? color.over : color.strip;
    window.paintSide(paint, behind, { drawing.nmcd.rc.left - behind.left, drawing.nmcd.rc.top - behind.top });
    area.left += px(6);
    area.right -= px(6);
    if (back != color.strip) paint.fill(area, back, px(6));
    if (here) paint.frame(area, color.ink, px(2));
    if (line->kind == Line::Folder) {
        paint.text({ area.left + px(2), area.top, area.left + px(20), area.bottom }, window.tinyIcons, color.soft, line->collapsed ? L"\uE76C" : L"\uE70D");
        paint.text({ area.left + px(22), area.top, area.right - px(4), area.bottom }, window.smallFont, color.ink, line->text.c_str(), DT_LEFT);
    } else if (line->kind == Line::Row) {
        const auto shade = window.highContrast ? color.ink : line->state == live::Row::State::Open ? (window.dark ? RGB(87, 171, 90) : RGB(26, 127, 55))
            : line->state == live::Row::State::Merged ? (window.dark ? RGB(167, 139, 250) : RGB(130, 80, 223))
            : line->state == live::Row::State::Closed ? (window.dark ? RGB(229, 83, 75) : RGB(207, 34, 46)) : color.soft;
        // A draft is a ring: not by colour alone.
        const int half = (area.top + area.bottom) / 2;
        paint.text({ area.left + px(2), area.top + px(3), area.left + px(20), half + px(1) }, window.tinyIcons, shade, line->state == live::Row::State::Draft ? L"\uEA3A" : L"\uEA3B");
        paint.text({ area.left + px(22), area.top + px(2), area.right - px(4), half + px(1) }, window.smallFont, color.ink, line->text.c_str(), DT_LEFT);
        paint.text({ area.left + px(22), half - px(1), area.right - px(4), area.bottom - px(2) }, window.smallFont, color.soft, line->detail.c_str(), DT_LEFT);
    } else if (line->kind == Line::Link)
        paint.text({ area.left + px(22), area.top, area.right - px(4), area.bottom }, window.smallFont, color.accent, line->text.c_str(), DT_LEFT);
    else {
        RECT text { area.left + px(22), area.top + px(2), area.right - px(4), area.bottom };
        SelectObject(paint.dc, window.smallFont);
        SetTextColor(paint.dc, color.soft);
        DrawTextW(paint.dc, line->text.c_str(), -1, &text, DT_WORDBREAK | DT_NOPREFIX);
    }
    return CDRF_SKIPDEFAULT;
}

bool LiveList::menu(HWND from, POINT screen)
{
    if (!tree || from != tree) return false;
    HTREEITEM item = TreeView_GetSelection(tree);
    if (screen.x == -1 && screen.y == -1) {
        RECT area {};
        if (!item || !TreeView_GetItemRect(tree, item, &area, TRUE)) return true;
        screen = { area.left, area.bottom };
        ClientToScreen(tree, &screen);
    } else {
        TVHITTESTINFO hit { screen, 0, nullptr };
        ScreenToClient(tree, &hit.pt);
        item = TreeView_HitTest(tree, &hit);
    }
    const auto* line = at(item);
    const auto* folder = line ? window.app.live->find(line->folder) : nullptr;
    PopupMenu menu;
    if (folder) {
        const std::string id = folder->id, page = live::PageURL(*folder), url = line->url;
        if (line->kind == Line::Row) {
            menu.add(L"&Open", [this, url] { window.app.live->open(window, url); });
            menu.add(L"Open in new &tab", [this, url] { window.app.live->open(window, url, true); });
            menu.separator();
        }
        menu.add(L"&Refresh", [this, id] { window.app.live->refresh(id); });
        menu.add(folder->service == live::Service::Feed ? L"Open the &feeds" : folder->service == live::Service::GitLab ? L"Open the &list on GitLab" : L"Open the &list on GitHub", [this, page] { window.app.live->open(window, page); });
        menu.add(L"&Edit…", [this, id] { editLiveFolder(window, id); });
        menu.add(L"Re&move", [this, id] { window.app.live->remove(id); });
        menu.separator();
    }
    menu.add(L"&New live folder…", [this] { editLiveFolder(window); });
    menu.show(window.hwnd, screen);
    return true;
}

bool LiveList::key(const MSG& msg)
{
    if (!tree || msg.hwnd != tree || msg.message != WM_KEYDOWN) return false;
    const bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    // The tree view says nothing of Ctrl+Return.
    if (msg.wParam == VK_RETURN || (msg.wParam == VK_SPACE && !ctrl)) {
        if (const auto* line = at(TreeView_GetSelection(tree))) choose(Line(*line), ctrl);
        return true;
    }
    if (ctrl) return false;
    switch (msg.wParam) {
    case VK_TAB:
        // Between the tabs and the window's buttons.
        if (shift && window.tab()) window.focusChrome(true, window.tab()->id);
        else for (const auto& button : window.buttons)
            if (button.enabled) {
                window.focusChrome(false, button.id);
                break;
            }
        return true;
    case VK_F6:
        if (shift) {
            if (window.tab()) window.focusChrome(true, window.tab()->id);
            return true;
        }
        [[fallthrough]];
    case VK_ESCAPE:
        if (window.tab() && window.tab()->child) window.tab()->focus();
        else window.focusAddress();
        return true;
    }
    return false;
}

// ---- The dialog ----

namespace {
class FolderDialog final : public PanelDialog {
public:
    FolderDialog(LiveFolders& live, live::Folder folder) : live(live), folder(std::move(folder)) { }

private:
    enum { Note = 10, Service, Feed, Server, Kind, Which, Query, Name, Place, Drafts, Problem };

    static constexpr const wchar_t* kAsks = L"Lists pull requests or issues, asked from the site with the sign-in Summit has there. Refreshed every five minutes while it shows.";

    HWND field(const wchar_t* label, int id, const std::string& value, const wchar_t* cue)
    {
        add(L"STATIC", label, 0, -1);
        const auto edit = add(L"EDIT", wide(value), WS_TABSTOP | ES_AUTOHSCROLL, id, WS_EX_CLIENTEDGE);
        setCue(edit, cue);
        SendMessageW(edit, EM_SETLIMITTEXT, 1000, 0);
        return edit;
    }
    HWND choice(const wchar_t* label, int id, std::initializer_list<const wchar_t*> names, int selected)
    {
        add(L"STATIC", label, 0, -1);
        const auto box = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id);
        for (const auto* name : names) ComboBox_AddString(box, name);
        ComboBox_SetCurSel(box, selected);
        return box;
    }
    HWND create() override
    {
        feeds = Application::shared->feeds->store().Feeds();
        const bool feed = folder.service == live::Service::Feed;
        add(L"STATIC", kAsks, SS_NOPREFIX, Note);
        const auto first = choice(L"S&ervice", Service, { L"GitHub", L"GitLab", L"A feed you follow" }, int(folder.service));
        const auto posts = choice(L"&Feed", Feed, {}, -1);
        for (const auto& feed : feeds) {
            ComboBox_AddString(posts, wide(DisplayText(feed.title.empty() ? feed.url : feed.title, 100)).c_str());
            if (feed.id == folder.query || ComboBox_GetCurSel(posts) < 0) ComboBox_SetCurSel(posts, ComboBox_GetCount(posts) - 1);
        }
        field(L"Ser&ver", Server, folder.host, L"gitlab.com");
        choice(L"&List", Kind, { L"Pull or merge requests", L"Issues" }, folder.kind == live::Kind::Issues);
        choice(L"&Which", Which, { L"Mine", L"Reviews for me", L"Assigned to me", L"A search or project" }, int(folder.list));
        field(L"&Search", Query, feed ? std::string() : folder.query, L"");
        field(L"&Name", Name, folder.name, L"Optional");
        const auto& spaces = Application::shared->spaces();
        const auto place = choice(L"S&pace", Place, { L"Every space" }, 0);
        for (const auto& entry : spaces) {
            ComboBox_AddString(place, wide(DisplayText(entry.space.name, 60)).c_str());
            if (!folder.space.empty() && entry.id == folder.space) ComboBox_SetCurSel(place, ComboBox_GetCount(place) - 1);
        }
        Button_SetCheck(add(L"BUTTON", L"Hide &drafts", WS_TABSTOP | BS_AUTOCHECKBOX, Drafts), folder.hideDrafts);
        manySpaces = spaces.size() > 1;
        SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"BUTTON", folder.id.empty() ? L"&Add" : L"&Save", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        update();
        return first;
    }
    void restyled() override { SendMessageW(item(Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE); }
    bool shown(int id) const
    {
        const int service = ComboBox_GetCurSel(item(Service));
        if (id == Place) return manySpaces;
        if (id == Name || id == Service) return true;
        if (id == Feed) return service == 2;
        if (service == 2) return false;
        if (id == Drafts) return ComboBox_GetCurSel(item(Kind)) == 0;
        return id == Server ? service == 1 : id != Query || ComboBox_GetCurSel(item(Which)) == 3;
    }
    void update()
    {
        SetWindowTextW(item(Note), shown(Feed) ? feeds.empty() ? L"Shows the newest entries of a feed you follow. You follow none yet: the page of a site that has one offers it in the address field."
            : L"Shows the newest entries of a feed you follow. Nothing more is asked of its site." : kAsks);
        ShowWindow(item(Drafts), shown(Drafts) ? SW_SHOWNA : SW_HIDE);
        for (int id : { Feed, Server, Kind, Which, Query, Place })
            for (auto control : { item(id), GetWindow(item(id), GW_HWNDPREV) }) ShowWindow(control, shown(id) ? SW_SHOWNA : SW_HIDE);
        setCue(item(Query), ComboBox_GetCurSel(item(Service)) == 1 ? L"Project, such as group/name" : L"repo:owner/name label:bug");
        SetWindowTextW(item(Problem), L"");
        relayout();
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, label = px(76), bottom = height - margin - px(30);
        const int note = textHeight(font, windowText(item(Note)), inside);
        place(Note, margin, margin, inside, note);
        int y = margin + note + px(14);
        for (int id = Service; id <= Place; ++id) {
            if (!shown(id)) continue;
            place(GetWindow(item(id), GW_HWNDPREV), margin, y + px(5), label, px(20));
            const bool list = id == Service || id == Kind || id == Which || id == Place || id == Feed;
            place(id, margin + label, y, inside - label, list ? px(240) : px(28));
            y += px(37);
        }
        if (shown(Drafts)) {
            place(Drafts, margin + label, y, inside - label, px(22));
            y += px(30);
        }
        place(Problem, margin, y, inside, std::max(0, bottom - px(8) - y));
        const int cancel = buttonWidth(IDCANCEL), ok = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(30));
    }
    void command(int id, int code) override
    {
        if ((id == Service || id == Kind || id == Which) && code == CBN_SELCHANGE) update();
        if (id != IDOK) return;
        auto next = folder;
        if (const int at = ComboBox_GetCurSel(item(Feed)); shown(Feed)) next = live::FeedFolder(folder.id, at >= 0 && size_t(at) < feeds.size() ? feeds[size_t(at)].id : std::string());
        else {
            next.service = ComboBox_GetCurSel(item(Service)) ? live::Service::GitLab : live::Service::GitHub;
            next.host = utf8(windowText(item(Server)));
            next.kind = ComboBox_GetCurSel(item(Kind)) ? live::Kind::Issues : live::Kind::Pulls;
            next.list = live::List(ComboBox_GetCurSel(item(Which)));
            next.query = utf8(windowText(item(Query)));
            next.hideDrafts = shown(Drafts) && Button_GetCheck(item(Drafts)) == BST_CHECKED;
        }
        next.space = folder.space;
        next.collapsed = folder.collapsed;
        next.name = utf8(windowText(item(Name)));
        // The first is every space. One that is gone stays named until another is chosen.
        const auto& spaces = Application::shared->spaces();
        if (const int at = ComboBox_GetCurSel(item(Place)); manySpaces && at > 0 && size_t(at) <= spaces.size()) next.space = spaces[size_t(at) - 1].id;
        else if (manySpaces && HasSpace(spaces, next.space)) next.space.clear();
        if (const auto wrong = live.save(next); wrong.empty()) finish(IDOK);
        else {
            SetWindowTextW(item(Problem), wide(wrong).c_str());
            sayProblem(item(Problem), wide(wrong));
            MessageBeep(MB_ICONWARNING);
        }
    }
    LiveFolders& live;
    const live::Folder folder;
    std::vector<FeedSubscription> feeds;
    bool manySpaces = false;
};
}

void editLiveFolder(Window& window, const std::string& id)
{
    auto& live = *window.app.live;
    if (window.privateMode) {
        window.showToast(L"Live folders are in ordinary windows.");
        return;
    }
    const auto* existing = live.find(id);
    if (!id.empty() && !existing) return;
    if (FolderDialog(live, existing ? *existing : live::Folder {}).run(window.hwnd, id.empty() ? L"New live folder" : L"Edit live folder", 440, window.app.spaces().size() > 1 ? 417 : 380) != IDOK) return;
    const auto& profile = window.app.profile;
    if (id.empty() && (!profile.verticalTabs || profile.verticalTabsCollapsed))
        window.showToast(L"Live folders show in the vertical tabs.", L"Show vertical tabs", [&window] {
            if (window.app.profile.verticalTabsCollapsed) window.command(SidebarCollapse);
            window.setVertical(true);
        });
}

} // namespace summit::win

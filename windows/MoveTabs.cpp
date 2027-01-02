#include "Browser.h"
#include "Extensions.h"
#include "MainThread.h"
#include "Menu.h"
#include "TabCards.h"
#include "PictureInPicture.h"
#include "Sync.h"
#include "core/TabHygiene.h"
#include <shellapi.h>
#include <shlobj.h>
#include <sstream>
#include <WebKit/WKPagePrivate.h>

// Tabs that go to another window with their page (#733), and files and links
// dropped on the window (#734): docs/windows.md.
namespace summit::win {

// Never between ordinary, private and Tor windows.
bool Window::takesTabsOf(const Window& other) const
{
    return !(app.sharedTabs.Contains(id) && app.sharedTabs.Contains(other.id))
        && this != &other && webApp.empty() && other.webApp.empty() && !closing && !other.closing && (!compact || blankTab) && privateMode == other.privateMode && tor == other.tor && !tabs.empty() && !other.tabs.empty();
}

// The same tab, with its id and its page, for another window. This one is
// left without a page.
std::unique_ptr<Tab> Tab::moved(Window& to)
{
    auto next = std::make_unique<Tab>(to, record, id);
    next->lastUsed = lastUsed;
    next->answeredURL = answeredURL;
    next->pinTarget = pinTarget;
    next->pinTitle = pinTitle;
    next->space = space;
    next->pin = pin;
    next->container = container;
    next->placed = placed;
    next->placedURL = placedURL;
    next->movedAt = movedAt;
    next->audible = audible;
    next->audibleUntil = audibleUntil;
    next->reopened = reopened;
    next->unloadedAt = unloadedAt;
    next->selections = selections;
    next->turn = turn;
    next->postPage = postPage;
    next->muted = muted;
    next->muteSite = muteSite;
    next->mutedBySite = mutedBySite;
    next->sessionChanged = sessionChanged;
    next->returning = returning;
    next->covered = covered;
    next->visit = visit;
    next->readerAvailable = readerAvailable;
    next->readerActive = readerActive;
    next->readerLoading = readerLoading;
    next->readerShown = readerShown;
    next->loading = loading;
    next->waitingForExtensions = waitingForExtensions;
    next->failed = failed;
    next->secure = secure;
    next->unverified = unverified;
    next->httpsRounds = httpsRounds;
    next->httpsSent = httpsSent;
    next->httpsSentAt = httpsSentAt;
    next->httpOffer = httpOffer;
    next->typedHttp = typedHttp;
    next->warning = warning;
    next->offTheRecord = offTheRecord;
    next->refusedCertificate = refusedCertificate;
    next->progress = progress;
    next->zoom = zoom;
    next->error = error;
    next->awaitingTitle = awaitingTitle;
    next->quiet = quiet;
    next->drmKeySystem = drmKeySystem;
    next->status = status;
    next->media = media;
    next->captureState = captureState;
    next->cookieAnswers = cookieAnswers;
    if (!window.privateMode) next->siteAnswers = siteAnswers;
    next->toldUnloaded = toldUnloaded;
    if (placeholder.page) {
        next->placeholder = std::exchange(placeholder, {});
        WKViewSetParentWindow(next->placeholder.view.get(), to.hwnd);
    }
    if (!page) return next;
    show(false);
    // A frozen page has to be known as one, or nothing would thaw it (#692).
    next->freezer = freezer;
    if (window.app.sync && !apart()) window.app.sync->detach(*this);
    next->view = std::move(view);
    next->page = std::exchange(page, nullptr);
    next->child = std::exchange(child, nullptr);
    WKViewSetParentWindow(next->view.get(), to.hwnd);
    // connect() binds it to the new tab, passkeys too.
    next->connect();
    return next;
}

// Takes a tab out of its window and puts it before `index` of another, whose
// window it selects nothing in. A window goes with its last tab.
Tab* Application::transfer(Tab& tab, Window& to, size_t index, bool merging)
{
    auto& from = tab.window;
    if (!to.takesTabsOf(from)) return nullptr;
    const auto id = tab.id;
    const bool pinned = from.strip.Find(id)->pinned;
    if (pip && pip->shows(tab)) pip->end();
    if (from.fullscreenTab == &tab) from.toggleFullscreen();
    if (from.preview.source == id) from.closePreview();
    if (from.tab() == &tab) from.closeFind();
    auto created = tab.moved(to);
    auto* added = created.get();
    // Into the space on show there; merged windows' tabs stay in theirs.
    if (!merging && to.spacesOn()) added->space = to.activeSpace().id;
    // Undo there would open it a second time.
    from.changes.Clear();
    from.remove({ id }, false);

    const bool last = from.tabs.empty();
    to.strip.Insert(id, index);
    if (pinned) to.strip.SetPinned(id, true);
    to.tabs.push_back(std::move(created));
    to.follow();
    to.refreshPins(); // may have a tab for its pin already
    if (sync && !added->apart() && added->page) sync->navigation(*added);
    // Extensions know the tab by the same id only when its new window has it
    // before the old one reports its tabs, which it does later, or closes.
    if (extensions && (last || !merging)) extensions->sync(to);
    if (last) SendMessageW(from.hwnd, WM_CLOSE, 1, 0);
    return added;
}

void Application::moveToWindow(Tab& tab, Window& to, const std::string* space)
{
    if (auto* moved = transfer(tab, to, to.tabs.size())) {
        if (space && to.spacesOn()) moved->space = ResolveSpace(spaces(), *space).id;
        to.selectTab(moved->id);
        to.dropBlank();
        if (IsIconic(to.hwnd)) ShowWindow(to.hwnd, SW_RESTORE);
        SetForegroundWindow(to.hwnd);
    }
}

Window* Application::moveToNewWindow(Tab& tab, const POINT* at)
{
    auto& from = tab.window;
    if (from.tabs.size() < 2) return nullptr;
    const auto id = tab.id;
    RECT frame {};
    GetWindowRect(from.hwnd, &frame);
    auto* to = open(from.privateMode, nullptr, from.tor);
    auto* moving = tabWithID(id);
    if (!to || !moving) return to;
    if (at && !to->tor) {
        // Where the tab was dropped, as large as the window it came from.
        const RECT wanted { at->x - to->px(120), at->y - to->px(20), at->x - to->px(120) + frame.right - frame.left, at->y - to->px(20) + frame.bottom - frame.top };
        if (!IsZoomed(from.hwnd)) SetWindowPos(to->hwnd, nullptr, wanted.left, wanted.top, wanted.right - wanted.left, wanted.bottom - wanted.top, SWP_NOZORDER);
    }
    // The new window shows the tab's space.
    if (to->spacesOn() && moving->window.spacesOn()) {
        auto& source = moving->window;
        to->space = source.strip.Find(id)->pinned ? source.activeSpace().id : source.spaceOf(*moving).id;
        to->tab()->space = to->space;
    }
    const auto blank = to->tab()->id;
    if (auto* moved = transfer(*moving, *to, to->tabs.size())) {
        to->selectTab(moved->id);
        to->remove({ blank }, false);
    }
    return to;
}

size_t Application::mergeWindows(Window& into)
{
    size_t count = 0;
    std::vector<Window*> sources;
    for (const auto& window : windows) if (into.takesTabsOf(*window)) sources.push_back(window.get());
    for (auto* source : sources) {
        const auto order = source->strip;
        const auto tilings = std::exchange(source->tilings, {});
        const auto selected = source->tab()->id;
        std::vector<int64_t> ids;
        for (const auto& tab : order.tabs) ids.push_back(tab.id);
        // The one shown goes last: its window would otherwise show, and load,
        // one after the other.
        std::ranges::stable_partition(ids, [&](int64_t id) { return id != selected; });
        for (auto id : ids)
            if (auto* tab = tabWithID(id); tab && transfer(*tab, into, into.tabs.size(), true)) ++count;
        // In their order again, with their groups, folders and split views.
        std::vector<int64_t> place;
        for (const auto& tab : into.strip.tabs) if (!order.Find(tab.id)) place.push_back(tab.id);
        std::vector<int64_t> pins, others;
        for (const auto& tab : order.tabs) if (into.findTab(tab.id)) (tab.pinned ? pins : others).push_back(tab.id);
        const auto kept = std::ranges::count_if(place, [&](int64_t id) { return into.strip.Find(id)->pinned; });
        place.insert(place.begin() + kept, pins.begin(), pins.end());
        place.insert(place.end(), others.begin(), others.end());
        into.strip.SetOrder(place);
        into.strip.groups.insert(into.strip.groups.end(), order.groups.begin(), order.groups.end());
        into.strip.folders.insert(into.strip.folders.end(), order.folders.begin(), order.folders.end());
        for (auto& tab : into.strip.tabs)
            if (const auto* before = order.Find(tab.id)) tab.group = before->group, tab.folder = before->folder;
        into.strip.Normalize();
        for (auto tiling : tilings)
            if (std::ranges::all_of(tiling.Tabs(), [&](int64_t id) { return into.findTab(id); })) {
                tiling.id = into.nextTiling++;
                into.tilings.push_back(std::move(tiling));
            }
    }
    into.changes.Clear();
    into.follow();
    into.tilingsChanged();
    schedule();
    return count;
}

// The tab menu's items for all this.
void Window::moveMenu(PopupMenu& menu, Tab& target)
{
    const auto id = target.id;
    menu.add(L"Move tab to new window", [this, id] { if (auto* tab = findTab(id)) app.moveToNewWindow(*tab); }, tabs.size() > 1);
    toSpaceMenu(menu, target);
    if (canBeSmall()) menu.add(L"Open in small window", [this, id] { if (auto* tab = findTab(id)) app.moveToSmall(*tab); });
    std::vector<Window*> others;
    for (const auto& window : app.windows) if (window->takesTabsOf(*this)) others.push_back(window.get());
    if (others.empty()) return;
    auto list = menu.sub(L"Move tab to window");
    for (auto* window : others) {
        auto name = PopupMenu::plain(label(*window->tab()), 50);
        if (const auto more = window->tabs.size() - 1) name += L" and " + std::to_wstring(more) + (more == 1 ? L" more tab" : L" more tabs");
        list.add(name, [this, id, hwnd = window->hwnd] {
            auto* tab = findTab(id);
            for (const auto& window : app.windows)
                if (tab && window->hwnd == hwnd) {
                    app.moveToWindow(*tab, *window);
                    return;
                }
        });
    }
    menu.add(L"Merge all windows", [this] { command(MergeWindows); });
}

// A tab dropped outside its window: into the strip of another, or a window
// of its own. Later, not inside the mouse's own message.
void Window::dropOutside(int64_t id, POINT screen)
{
    onMain([&app = app, id, screen] {
        auto* tab = tabWithID(id);
        if (!tab) return;
        const auto under = GetAncestor(WindowFromPoint(screen), GA_ROOT);
        for (const auto& window : app.windows)
            if (window->hwnd == under) {
                if (window->takesTabsOf(tab->window)) app.moveToWindow(*tab, *window);
                return;
            }
        app.moveToNewWindow(*tab, &screen);
    });
}

// ---- Files and links from other apps ----

namespace {
const UINT urlFormat = RegisterClipboardFormatW(L"UniformResourceLocatorW");

struct Dropped {
    std::vector<fs::path> files;
    std::vector<std::string> links;
    bool empty() const { return files.empty() && links.empty(); }
};

bool offers(IDataObject* data, UINT format)
{
    FORMATETC wanted { CLIPFORMAT(format), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    return data->QueryGetData(&wanted) == S_OK;
}

std::wstring textOf(IDataObject* data, UINT format)
{
    FORMATETC wanted { CLIPFORMAT(format), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM medium {};
    if (FAILED(data->GetData(&wanted, &medium))) return {};
    std::wstring text;
    if (const auto* words = static_cast<const wchar_t*>(GlobalLock(medium.hGlobal))) {
        text.assign(words, wcsnlen(words, std::min<size_t>(GlobalSize(medium.hGlobal) / sizeof(wchar_t), 65536)));
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return text;
}

Dropped read(IDataObject* data)
{
    constexpr size_t most = 50;
    Dropped result;
    if (offers(data, CF_HDROP)) {
        FORMATETC wanted { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        STGMEDIUM medium {};
        if (SUCCEEDED(data->GetData(&wanted, &medium))) {
            const auto drop = static_cast<HDROP>(medium.hGlobal);
            const UINT count = std::min<UINT>(DragQueryFileW(drop, UINT(-1), nullptr, 0), most);
            for (UINT i = 0; i < count; ++i) {
                std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
                path.resize(DragQueryFileW(drop, i, path.data(), UINT(path.size())));
                if (!path.empty()) result.files.emplace_back(path);
            }
            ReleaseStgMedium(&medium);
        }
        return result;
    }
    // A link dragged from another browser: "address\ntitle" or the address.
    const bool link = offers(data, urlFormat);
    std::istringstream lines(utf8(textOf(data, link ? urlFormat : CF_UNICODETEXT)));
    for (std::string line; std::getline(lines, line) && result.links.size() < most;) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        // Only what is an address: other text is nothing to open. A page can
        // set what is dragged from it, so no scripts and no files.
        const auto address = ResolveAddress(line);
        if (address.error.empty() && !address.search && (address.url.starts_with("https://") || address.url.starts_with("http://"))) result.links.push_back(address.url);
        if (link) break;
    }
    return result;
}

class DropTarget final : public IDropTarget {
public:
    explicit DropTarget(HWND hwnd) : fHwnd(hwnd) { }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (id != IID_IUnknown && id != IID_IDropTarget) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++fCount; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto left = --fCount;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL at, DWORD* effect) override
    {
        fTakes = offers(data, CF_HDROP) || !read(data).empty();
        return DragOver(0, at, effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL at, DWORD* effect) override
    {
        *effect = !fTakes ? DROPEFFECT_NONE : *effect & DROPEFFECT_LINK ? DROPEFFECT_LINK : *effect & DROPEFFECT_COPY;
        if (auto* window = this->window()) window->dropMark(fTakes ? std::optional(point(at)) : std::nullopt);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        if (auto* window = this->window()) window->dropMark(std::nullopt);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL at, DWORD* effect) override
    {
        DragOver(0, at, effect);
        auto dropped = read(data);
        // Later: the application it comes from waits for the answer.
        onMain([hwnd = fHwnd, at = point(at), dropped = std::move(dropped)] {
            for (const auto& window : Application::shared->windows)
                if (window->hwnd == hwnd && !window->closing) {
                    window->dropped(at, dropped.files, dropped.links);
                    return;
                }
        });
        return S_OK;
    }

private:
    POINT point(POINTL at) const
    {
        POINT point { at.x, at.y };
        ScreenToClient(fHwnd, &point);
        return point;
    }
    Window* window() const
    {
        for (const auto& window : Application::shared->windows) if (window->hwnd == fHwnd && !window->closing) return window.get();
        return nullptr;
    }
    HWND fHwnd;
    ULONG fCount = 1;
    bool fTakes = false;
};
}

void Window::acceptDrops()
{
    auto* target = new DropTarget(hwnd);
    RegisterDragDrop(hwnd, target);
    target->Release();
}

// Where in the strip something dragged over the window would go.
void Window::dropMark(std::optional<POINT> point)
{
    if (drag.moving || drag.resizing) return;
    drag = {};
    barDrag = {};
    if (point && barPlace(*point)) { }
    else if (point && (PtInRect(&stripRect, *point) || PtInRect(&sideRect, *point))) dropPlace(*point);
    invalidateBars();
    InvalidateRect(hwnd, &sideRect, FALSE);
}

void Window::dropped(POINT point, const std::vector<fs::path>& files, const std::vector<std::string>& links)
{
    const bool inStrip = PtInRect(&stripRect, point) || PtInRect(&sideRect, point);
    size_t index = strip.tabs.size();
    int64_t group = 0;
    drag = {};
    if (inStrip) {
        dropPlace(point);
        index = drag.index;
        group = drag.group;
    }
    drag = {};
    KillTimer(hwnd, joinTimer);
    invalidate();
    SetForegroundWindow(hwnd);
    std::vector<std::string> urls = links;
    fs::path package;
    for (const auto& file : files) {
        auto kind = file.extension().wstring();
        std::ranges::transform(kind, kind.begin(), towlower);
        if (kind == L".crx" || kind == L".xpi") {
            if (package.empty()) package = file;
        } else if (kind == L".url") {
            // An Internet shortcut: the address in it.
            wchar_t address[4096] {};
            GetPrivateProfileStringW(L"InternetShortcut", L"URL", L"", address, DWORD(std::size(address)), file.c_str());
            if (const auto link = utf8(address); link.starts_with("https://") || link.starts_with("http://")) urls.push_back(link);
        } else urls.push_back(fileURL(file));
    }
    if (PtInRect(&bookmarksRect, point) && !urls.empty()) {
        std::vector<PageRecord> pages;
        for (const auto& url : urls) pages.push_back({ url });
        dropOnBar(point, pages);
        return;
    }
    int64_t first = 0;
    for (const auto& url : urls) {
        // A new, empty tab is used first.
        const bool blank = !first && !inStrip && tab() && !tab()->page && (tab()->record.url.empty() || tab()->record.url == "summit:home");
        if (blank) {
            first = tab()->id;
            tab()->navigate(url);
            continue;
        }
        auto created = std::make_unique<Tab>(*this, PageRecord { url });
        const auto id = created->id;
        created->space = newTabSpace();
        strip.Insert(id, index);
        if (inStrip) strip.Drop(id, index, group);
        index = strip.Index(id) + 1;
        tabs.push_back(std::move(created));
        follow();
        if (!first) first = id;
        else if (auto* added = findTab(id)) added->load();
    }
    if (first) selectTab(first);
    if (package.empty()) return;
    if (privateMode || !app.extensions) showToast(L"Extensions can be installed in ordinary windows only.");
    else app.extensions->install(*this, package);
}
namespace {
void copySharedRow(Tab& target, const Tab& owner)
{
    target.mirror = true;
    target.record = owner.unrecorded() ? PageRecord {} : owner.record;
    target.pin = owner.pin;
    target.pinTarget = owner.pinTarget;
    target.pinTitle = owner.pinTitle;
    target.space = owner.space;
    target.container = owner.container;
    target.lastUsed = owner.lastUsed;
    target.answeredURL = owner.unrecorded() ? std::string() : owner.answeredURL;
}
}

void Application::share(Window& window, bool fresh)
{
    if (!profile.tabPreferences.shareAcrossWindows || window.kind() != BrowsingKind::Ordinary
        || window.compact || !window.webApp.empty() || window.closing || sharedTabs.Contains(window.id)) return;
    int64_t selected = window.tab() ? window.tab()->id : 0;
    if (fresh && !sharedTabs.Strip().tabs.empty()) {
        // The empty page created by Window::create is a placeholder.
        window.tabs.clear();
        window.strip = {};
        selected = sharedTabs.Strip().tabs.front().id;
        for (auto& peer : windows)
            if (sharedTabs.Contains(peer->id) && peer->tab()) {
                selected = peer->tab()->id;
                window.space = peer->space;
                if (GetForegroundWindow() == peer->hwnd) break;
            }
    }
    if (!sharedTabs.Join(window.id, window.kind(), window.strip, selected)) return;
    repaintShared();
}

void Application::sharingChanged()
{
    if (profile.tabPreferences.shareAcrossWindows) {
        for (auto& window : windows) share(*window);
        return;
    }
    sharingTabs = true;
    for (auto& window : windows) {
        if (!sharedTabs.Contains(window->id)) continue;
        auto selected = window->tab() ? window->tab()->id : 0;
        std::erase_if(window->tabs, [&](auto& tab) {
            if (!tab->mirror) return false;
            window->strip.Remove(tab->id);
            return true;
        });
        if (window->tabs.empty()) window->open({});
        window->tilingsChanged();
        window->select(window->findTab(selected) ? window->indexOf(selected) : 0);
    }
    sharedTabs = {};
    sharingTabs = false;
}

void Application::publish(Window& window)
{
    if (sharingTabs || !sharedTabs.Contains(window.id) || window.closing) return;
    if (sharedTabs.Publish(window.id, sharedTabs.Revision(), window.strip)) repaintShared();
}

void Application::repaintShared()
{
    if (sharingTabs) return;
    sharingTabs = true;
    const auto& strip = sharedTabs.Strip();
    for (auto& ptr : windows) {
        auto& window = *ptr;
        if (!sharedTabs.Contains(window.id) || window.closing) continue;
        const auto selected = sharedTabs.Selected(window.id);
        bool changed = false;
        if (window.strip.tabs != strip.tabs || window.strip.groups != strip.groups || window.strip.folders != strip.folders) {
            std::vector<std::unique_ptr<Tab>> next;
            for (auto& row : strip.tabs) {
                const auto i = std::ranges::find_if(window.tabs, [&](auto& item) { return item && item->id == row.id; });
                if (i != window.tabs.end()) next.push_back(std::move(*i));
                else {
                    auto picture = std::make_unique<Tab>(window, PageRecord {}, row.id);
                    picture->mirror = true;
                    next.push_back(std::move(picture));
                }
            }
            window.tabs.swap(next);
            window.strip = strip;
            window.active = window.findTab(selected) ? window.indexOf(selected) : 0;
            changed = true;
        }
        for (auto& item : window.tabs) {
            if (!item->mirror) continue;
            auto* owner = findTab(item->id);
            if (!owner) continue;
            if (item->record != owner->record || item->pin != owner->pin || item->space != owner->space || item->container != owner->container
                || item->pinTitle != owner->pinTitle || item->pinTarget != owner->pinTarget) {
                copySharedRow(*item, *owner);
                changed = true;
            }
        }
        if (changed && window.tab()) {
            window.followSpace();
            window.layout();
            window.showPages();
            window.chrome();
            window.invalidate();
        }
    }
    sharingTabs = false;
}

bool Application::takePage(Window& target, int64_t id)
{
    auto* owner = findTab(id);
    auto* row = target.findTab(id);
    if (!owner || !row || !row->mirror || owner->offTheRecord || owner->popped || sharingTabs) return false;
    auto& source = owner->window;
    if (!sharedTabs.Adopt({ id, source.id, target.id })) return false;
    sharingTabs = true;
    if (source.swipeTab == id) source.finishSwipe(false);
    if (source.fullscreenTab == owner) source.toggleFullscreen();
    if (source.tab() == owner) source.closeFind();
    if (pictures) pictures->ask(*owner);
    auto moved = owner->moved(target);
    owner->mirror = true;
    owner->visible = false;
    target.tabs[target.indexOf(id)] = std::move(moved);
    if (extensions) {
        extensions->changed(target);
        extensions->changed(source);
    }
    source.showPages();
    source.invalidate();
    target.showPages();
    target.invalidate();
    sharingTabs = false;
    return true;
}

bool Application::retainPages(Window& source)
{
    for (auto transfer : sharedTabs.BeforeClose(source.id)) {
        const auto to = std::ranges::find_if(windows, [&](auto& peer) { return peer->id == transfer.to; });
        if (to == windows.end() || !takePage(**to, transfer.tab)) {
            source.showToast(L"Could not move all tabs. The window is still open.");
            return false;
        }
    }
    return true;
}
}

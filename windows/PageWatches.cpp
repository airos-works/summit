#include "PageWatches.h"
#include "Containers.h"
#include "ExtensionDesk.h"
#include "Extensions.h"
#include "MainThread.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "Script.h"
#include "core/EnergySaver.h"
#include "core/SpaceLock.h"
#include "core/TabHygiene.h"
#include "core/UserAgent.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKFramePolicyListener.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKNavigationResponseRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKURLResponse.h>
#include <commctrl.h>
#include <ctime>
#include <netlistmgr.h>
#include <windowsx.h>
#include <wrl/client.h>

namespace summit::win {
using namespace pagewatch;
namespace {
constexpr UINT kSettles = 4000, kLongest = 60000; // ms: after the load, and for all of it

int64_t now() { return std::time(nullptr); }

struct Network {
    bool there = true, metered = false;
};
// Unknown is there and not metered, as Windows itself has it.
Network network()
{
    Network found;
    Microsoft::WRL::ComPtr<INetworkListManager> manager;
    if (FAILED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&manager)))) return found;
    VARIANT_BOOL connected = VARIANT_TRUE;
    if (SUCCEEDED(manager->get_IsConnected(&connected))) found.there = connected != VARIANT_FALSE;
    Microsoft::WRL::ComPtr<INetworkCostManager> costs;
    DWORD cost = 0;
    if (SUCCEEDED(manager.As(&costs)) && SUCCEEDED(costs->GetCost(&cost, nullptr)))
        found.metered = cost & (NLM_CONNECTION_COST_FIXED | NLM_CONNECTION_COST_VARIABLE | NLM_CONNECTION_COST_OVERDATALIMIT | NLM_CONNECTION_COST_ROAMING);
    return found;
}

PageWatches* owner()
{
    auto* app = Application::shared;
    return app && !app->ending ? app->pageWatches.get() : nullptr;
}

class WatchDialog final : public PanelDialog {
public:
    WatchDialog(std::string page, std::optional<Watch> now) : page(std::move(page)), now(std::move(now)) { }
    int hours = 24;
    Condition condition;
    enum { Remove = 20 };

private:
    enum { Page = 10, Often, What, Words, Note, Problem };
    HWND create() override
    {
        SendMessageW(add(L"STATIC", wide(DisplayText(page, 200)), SS_NOPREFIX | SS_ENDELLIPSIS, Page), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"STATIC", L"&How often", 0, -1);
        const auto often = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST, Often);
        for (int each : kHours) {
            const int at = ComboBox_AddString(often, wide(HoursLabel(each)).c_str());
            if (each == (now ? now->hours : 24)) ComboBox_SetCurSel(often, at);
        }
        add(L"STATIC", L"&Tell me when", 0, -1);
        const auto what = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST, What);
        for (const auto* each : { L"Anything changes", L"A text appears", L"A text disappears", L"The price is below an amount" }) ComboBox_AddString(what, each);
        ComboBox_SetCurSel(what, now ? int(now->condition.kind) : 0);
        add(L"STATIC", L"T&ext", 0, -1);
        std::wstring typed;
        if (now && now->condition.kind == Kind::Below) {
            wchar_t text[40];
            std::swprintf(text, std::size(text), L"%.2f", now->condition.amount);
            typed = text;
        } else if (now) typed = wide(now->condition.words);
        SendMessageW(add(L"EDIT", typed, WS_TABSTOP | ES_AUTOHSCROLL, Words, WS_EX_CLIENTEDGE), EM_SETLIMITTEXT, 200, 0);
        add(L"STATIC", L"Summit loads the page out of sight while it runs, signed in as you are, and compares it. Not on a metered connection or while the energy saver is on. Stop it here or in Settings.", SS_NOPREFIX, Note);
        SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"BUTTON", L"&Stop", WS_TABSTOP | (now ? 0 : WS_DISABLED), Remove);
        add(L"BUTTON", now ? L"Save" : L"&Notify me", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        update();
        return often;
    }
    void update()
    {
        const auto kind = Kind(ComboBox_GetCurSel(item(What)));
        for (auto control : { item(Words), GetWindow(item(Words), GW_HWNDPREV) }) ShowWindow(control, kind == Kind::Change ? SW_HIDE : SW_SHOWNA);
        SetWindowTextW(GetWindow(item(Words), GW_HWNDPREV), kind == Kind::Below ? L"Am&ount" : L"T&ext");
        SetWindowTextW(item(Problem), L"");
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, label = px(100), bottom = height - margin - px(30);
        place(Page, margin, margin, inside, px(20));
        int y = margin + px(32);
        for (int id : { Often, What, Words }) {
            place(GetWindow(item(id), GW_HWNDPREV), margin, y + px(5), label, px(20));
            place(id, margin + label, y, inside - label, id == Words ? px(28) : px(240));
            y += px(37);
        }
        const int note = textHeight(font, L"Summit loads the page out of sight while it runs, signed in as you are, and compares it. Not on a metered connection or while the energy saver is on. Stop it here or in Settings.", inside);
        place(Note, margin, y, inside, note);
        y += note + px(8);
        place(Problem, margin, y, inside, std::max(0, bottom - px(8) - y));
        const int cancel = buttonWidth(IDCANCEL), ok = buttonWidth(IDOK);
        place(Remove, margin, bottom, buttonWidth(Remove), px(30));
        ShowWindow(item(Remove), now ? SW_SHOWNA : SW_HIDE);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(30));
    }
    void command(int id, int code) override
    {
        if (id == What && code == CBN_SELCHANGE) update();
        if (id == IDCANCEL || id == Remove) finish(id);
        if (id != IDOK) return;
        wchar_t typed[256] {};
        GetWindowTextW(item(Words), typed, int(std::size(typed)));
        hours = kHours[std::max(0, ComboBox_GetCurSel(item(Often)))];
        condition = { Kind(ComboBox_GetCurSel(item(What))) };
        const wchar_t* wrong = nullptr;
        if (condition.kind == Kind::Below) {
            const auto amount = ParseAmount(utf8(typed));
            if (amount && *amount > 0) condition.amount = *amount;
            else wrong = L"Enter an amount, such as 49.99.";
        } else if (condition.kind != Kind::Change) {
            condition.words = utf8(typed);
            if (condition.words.find_first_not_of(" \t") == std::string::npos) wrong = L"Enter the text to look for.";
        }
        if (!wrong) return finish(IDOK);
        SetWindowTextW(item(Problem), wrong);
        sayProblem(item(Problem), wrong);
        SetFocus(item(Words));
    }
    const std::string page;
    const std::optional<Watch> now;
};
}

// The page out of sight: an ordinary one, in no window of Summit's. It has no
// UI client: no windows, no dialogs, and what it asks for is refused.
struct PageWatches::Visit {
    uint64_t number = 0;
    Watch watch;
    HWND host = nullptr;
    Owned<WKViewRef> view;
    WKPageRef page = nullptr;
    int status = 0;
    UINT_PTR settles = 0, longest = 0;

    ~Visit()
    {
        for (auto each : { settles, longest }) if (each) KillTimer(nullptr, each);
        if (page) WKPageSetPageNavigationClient(page, nullptr);
        if (view) {
            if (const auto child = WKViewGetWindow(view.get()); IsWindow(child)) DestroyWindow(child);
            else WKPageClose(page);
        }
        view.reset();
        if (host) DestroyWindow(host);
    }
};

PageWatches::PageWatches(Application& app, sincelastvisit::Store& store) : app(app), watches(store)
{
    schedule(30);
}

PageWatches::~PageWatches()
{
    if (timer) KillTimer(nullptr, timer);
    if (visit) watches.Interrupted(visit->watch);
}

bool PageWatches::can(const Tab& tab) const { return tab.page && !tab.failed && CanWatch(app.profile.sinceLastVisit, tab.arrivedURL(), tab.unrecorded()); }
bool PageWatches::watched(const Tab& tab) const { return !tab.unrecorded() && watches.Find(tab.arrivedURL(), tab.container).has_value(); }

std::vector<Watch> PageWatches::list() const
{
    auto all = watches.List();
    std::erase_if(all, [this](const auto& watch) { return !MayShow(app.profile, watch); });
    return all;
}

void PageWatches::stop(const std::string& key)
{
    watches.Stop(key);
    schedule();
}

// ---- Chosen for a page ----

void PageWatches::edit(Tab& tab)
{
    if (!can(tab)) return tab.window.showToast(L"Summit can watch web pages of ordinary tabs, but not those of your own network.");
    const auto id = tab.id;
    const auto url = tab.arrivedURL();
    const auto container = tab.container;
    const auto known = watches.Find(url, container);
    WatchDialog dialog(url, known);
    const auto answer = dialog.run(tab.window.hwnd, L"Notify me when this page changes", 440, 290);
    auto* now = tabWithID(id);
    if (answer == WatchDialog::Remove) {
        if (known) stop(known->key);
        if (now) now->window.showToast(L"Summit no longer checks this page.");
    } else if (answer == IDOK && now) {
        if (now->arrivedURL() != url || now->container != container || !can(*now)) return now->window.showToast(L"The tab shows another page now. Nothing was changed.");
        start(*now, dialog.hours, dialog.condition);
    }
}

void PageWatches::start(Tab& tab, int hours, const Condition& condition)
{
    askWorld(tab, wide(sincelastvisit::kWorldName).c_str(), WatchScript(condition), [url = tab.arrivedURL(), hours, condition](Tab& tab, std::optional<std::string> value) {
        auto* self = owner();
        if (!self) return;
        auto said = Started::No;
        if (value && tab.arrivedURL() == url) said = self->watches.Start(self->app.profile.sinceLastVisit, url, tab.container, tab.window.spaceOf(tab).id, hours, condition, *value, now(), tab.unrecorded());
        tab.window.showToast(said == Started::Yes ? L"Summit tells you when it finds a change."
            : said == Started::AlreadySo ? L"It is so already. Summit tells you when it is so again."
            : said == Started::NoPrice ? L"This page shows no price that Summit can read. It is not watched." : L"Summit could not start to watch this page.");
        self->schedule();
        refreshPreferences();
    });
}

// ---- Checks ----

void PageWatches::schedule(int64_t least)
{
    if (timer) KillTimer(nullptr, std::exchange(timer, 0));
    if (visit) return; // after it
    const auto delay = CleanUpDelay(watches.NextDue(), now());
    if (delay < 0) return;
    timer = SetTimer(nullptr, 0, UINT(std::max<int64_t>({ delay, least, 1 }) * 1000), [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        if (auto* self = owner()) {
            self->timer = 0;
            self->check();
        }
    });
}

void PageWatches::check()
{
    if (visit) return;
    const auto around = network();
    Around now { app.profile.sinceLastVisit, around.metered, energy::SavingNow(), {} };
    if (app.containers) now.hasContainer = [this](uint32_t id) { return app.containers->find(id) != nullptr; };
    auto watch = around.there ? watches.Take(win::now(), now) : std::nullopt;
    // Kept from it, or another program checks one: again in ten minutes.
    if (!watch) return schedule(600);
    visit = std::make_unique<Visit>();
    visit->number = ++visits;
    visit->watch = std::move(*watch);
    visit->host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 1280, 900, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (app.extensions) app.extensions->prepare({});
    const auto config = app.configuration(false, false, nullptr, visit->watch.container);
    visit->view = adopt(WKViewCreate({ 0, 0, 1280, 900 }, config.get(), visit->host));
    visit->page = WKViewGetPage(visit->view.get());
    WKPageSetMuted(visit->page, kWKMediaAudioMuted | kWKMediaCaptureDevicesMuted | kWKMediaScreenCaptureMuted);
    WKPageSetCustomUserAgent(visit->page, wkString(wide(std::string(FindUserAgentPreset(app.profile.userAgent).agent))).get());
    WKPageNavigationClientV0 nav {};
    nav.base = { 0, this };
    nav.decidePolicyForNavigationAction = [](WKPageRef page, WKNavigationActionRef action, WKFramePolicyListenerRef listener, WKTypeRef, const void* info) {
        auto& self = *static_cast<PageWatches*>(const_cast<void*>(info));
        const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
        const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
        // No windows, no downloads, and never into the local network.
        if (!frame || WKNavigationActionShouldPerformDownload(action)
            || (WKFrameInfoGetIsMainFrame(frame.get()) && !CanWatch(self.app.profile.sinceLastVisit, url.substr(0, url.find('#')), false)))
            return self.refuse(listener, frame && WKFrameInfoGetIsMainFrame(frame.get()));
        if (!self.app.holdNavigation(page, action, listener)) self.app.letNavigationGo(page, action, listener);
    };
    nav.decidePolicyForNavigationResponse = [](WKPageRef, WKNavigationResponseRef response, WKFramePolicyListenerRef listener, WKTypeRef, const void* info) {
        auto& self = *static_cast<PageWatches*>(const_cast<void*>(info));
        const auto reply = adopt(WKNavigationResponseCopyResponse(response));
        const bool main = WKFrameInfoGetIsMainFrame(adopt(WKNavigationResponseCopyFrameInfo(response)).get());
        if (WKURLResponseIsAttachment(reply.get()) || !WKNavigationResponseCanShowMIMEType(response)) return self.refuse(listener, main);
        if (self.visit && main) self.visit->status = WKURLResponseHTTPStatusCode(reply.get());
        WKFramePolicyListenerUse(listener);
    };
    nav.didFinishNavigation = [](WKPageRef, WKNavigationRef, WKTypeRef, const void* info) {
        auto& self = *static_cast<PageWatches*>(const_cast<void*>(info));
        if (!self.visit) return;
        // What its scripts add comes a little later.
        if (self.visit->settles) KillTimer(nullptr, self.visit->settles);
        self.visit->settles = SetTimer(nullptr, 0, kSettles, [](HWND, UINT, UINT_PTR id, DWORD) {
            KillTimer(nullptr, id);
            if (auto* self = owner(); self && self->visit) {
                self->visit->settles = 0;
                self->settled(self->visit->number);
            }
        });
    };
    nav.didFailNavigation = nav.didFailProvisionalNavigation = [](WKPageRef, WKNavigationRef, WKErrorRef, WKTypeRef, const void* info) {
        auto& self = *static_cast<PageWatches*>(const_cast<void*>(info));
        // Not inside the page's own message.
        if (self.visit) onMain([number = self.visit->number] { if (auto* self = owner()) self->over(number, false, {}); });
    };
    nav.webProcessDidCrash = [](WKPageRef, const void* info) {
        auto& self = *static_cast<PageWatches*>(const_cast<void*>(info));
        if (self.visit) onMain([number = self.visit->number] { if (auto* self = owner()) self->over(number, false, {}); });
    };
    WKPageSetPageNavigationClient(visit->page, &nav.base);
    visit->longest = SetTimer(nullptr, 0, kLongest, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        if (auto* self = owner(); self && self->visit) {
            self->visit->longest = 0;
            self->settled(self->visit->number);
        }
    });
    WKPageLoadURL(visit->page, adopt(WKURLCreateWithUTF8CString(visit->watch.Address().c_str())).get());
}

void PageWatches::settled(uint64_t number)
{
    if (!visit || visit->number != number) return;
    askHidden(visit->page, wide(sincelastvisit::kWorldName).c_str(), WatchScript(visit->watch.condition), [number](std::optional<std::string> value) {
        onMain([number, value = std::move(value)] { if (auto* self = owner()) self->over(number, value.has_value(), value.value_or("")); });
    });
}

// The engine doesn't say that the load ended with this.
void PageWatches::refuse(WKFramePolicyListenerRef listener, bool mainFrame)
{
    WKFramePolicyListenerIgnore(listener);
    if (mainFrame && visit && !visit->settles) onMain([number = visit->number] { if (auto* self = owner()) self->over(number, false, {}); });
}

void PageWatches::over(uint64_t number, bool loaded, const std::string& value)
{
    if (!visit || visit->number != number) return;
    const auto done = std::move(visit);
    if (!loaded && !network().there) watches.Interrupted(done->watch);
    else if (const auto news = watches.Finish(done->watch, { loaded, done->status, value }, now())) tell(*news);
    schedule(5);
    refreshPreferences();
}

// ---- The notification ----

void PageWatches::tell(const News& news)
{
    const auto notice = Notice(app.profile, news);
    DeskNotification shown;
    shown.title = wide(notice.title);
    shown.text = wide(notice.body);
    shown.source = L"Summit";
    shown.clicked = [watch = news.watch](int) { if (auto* self = owner()) self->open(watch); };
    showDeskNotification(std::move(shown));
}

// The page with its changes marked, in its space.
void PageWatches::open(const Watch& watch)
{
    auto* window = app.windowForImport(0);
    if (!window) window = app.open(false);
    if (!window) return;
    if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
    SetForegroundWindow(window->hwnd);
    window->unlockSpace(watch.space, [address = watch.Address(), space = watch.space, container = watch.container](Window& window) {
        if (HasSpace(window.app.spaces(), space)) window.selectSpace(space);
        for (const auto& item : window.tabs)
            if (item->container == container && !item->unrecorded() && !item->lockedAway() && sincelastvisit::PageKey(item->record.url) == address) {
                const auto id = item->id;
                window.selectTab(id);
                if (auto* there = window.findTab(id); there && there->page) there->reload();
                return;
            }
        window.open({ address }, true, nullptr, nullptr, container);
    });
}
}

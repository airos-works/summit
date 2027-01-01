#include "Browser.h"
#include <curl/curl.h>
#include "OffTheRecord.h"
#include "PageTweaks.h"
#include "Bookmarks.h"
#include "OwnPages.h"
#include "SiteWarnings.h"
#include "SiteQuestions.h"
#include "core/LinkPrivacy.h"
#include "core/LoadError.h"
#include "MainThread.h"
#include "PageSource.h"
#include "Downloads.h"
#include "Containers.h"
#include "Extensions.h"
#include "ExtensionCommands.h"
#include "Menu.h"
#include "PageFocus.h"
#include "PageKeys.h"
#include "PageTools.h"
#include "ReplaceBar.h"
#include "PageCaptures.h"
#include "Share.h"
#include "SignIn.h"
#include "core/PageAddress.h"
#include "PictureInPicture.h"
#include "Sync.h"
#include "Translation.h"
#include "core/UserAgent.h"
#include "core/ContentBlockerService.h"
#include "core/Zoom.h"
#include <WebKit/WKArray.h>
#include <WebKit/WKErrorRef.h>
#include <WebKit/WKPageConfigurationRef.h>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKFramePolicyListener.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKNavigationResponseRef.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKURLResponse.h>
#include <curl/curl.h>

namespace summit::win {
namespace {
bool webArchive(const std::string& url)
{
    if (!url.starts_with("file:")) return false;
    const auto name = wide(linkprivacy::PercentDecode(url.substr(0, url.find_first_of("?#"))));
    constexpr std::wstring_view ending = L".webarchive";
    return name.size() > ending.size() && !_wcsicmp(name.c_str() + name.size() - ending.size(), ending.data());
}

// Summit's own functions of the engine, absent from an older one.
template<typename Call> Call engineCall(const char* name)
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
    return engine ? reinterpret_cast<Call>(GetProcAddress(engine, name)) : nullptr;
}

// A new window that the engine makes, with what belongs to it, and that no
// tab of Summit's own takes the place of.
bool engineWindow(WKNavigationActionRef action)
{
    static const auto ask = engineCall<bool (*)(WKNavigationActionRef)>("WKSummitNeedsEngineWindow");
    return ask && ask(action);
}
}

// HTTPS-first may load another scheme than the one asked for.
static std::string withoutScheme(const std::string& url)
{
    const auto at = url.find("://");
    return url.starts_with("http") && at != url.npos ? url.substr(at) : url;
}

static Tab& from(const void* info)
{
    return *static_cast<Tab*>(const_cast<void*>(info));
}

// The page declined a file drop. The engine returns only paths from the
// native drop, and only to the view that received it (#913, #1069).
static void filesNotTaken(WKArrayRef paths, const void* info)
{
    auto& tab = from(info);
    std::vector<fs::path> files;
    for (size_t i = 0; i < WKArrayGetSize(paths); ++i)
        files.emplace_back(string(static_cast<WKStringRef>(WKArrayGetItemAtIndex(paths, i))));
    onMain([hwnd = tab.window.hwnd, files = std::move(files)] {
        for (const auto& window : Application::shared->windows)
            if (window->hwnd == hwnd && !window->closing)
                return window->dropped({ -1, -1 }, files, {});
    });
}

static void acceptFileDrops(WKViewRef view, Tab* tab)
{
    static const auto set = engineCall<void (*)(WKViewRef, decltype(&filesNotTaken), const void*)>("WKViewSetFilesNotTakenSummit");
    if (set) set(view, tab ? filesNotTaken : nullptr, tab);
}

Tab::Tab(Window& owner, PageRecord data, int64_t number)
    : window(owner), id(number), record(std::move(data)), lastUsed(TabUseNow())
{
}

Tab::~Tab()
{
    if (mirror) return;
    if (window.app.captures) onMain([] {
        if (Application::shared && Application::shared->captures) Application::shared->captures->tidy();
    });
    release();
}

void Tab::release()
{
    if (window.swipeTab == id) window.finishSwipe(false);
    if (mirror) return;
    if (window.app.signIns) window.app.signIns->closed(id);
    if (window.app.feeds) window.app.feeds->removed(id);
    pageKeysForgotten(*this);
    dropForm();
    loadStart = LoadStart::Page;
    if (window.app.readingList) window.app.readingList->removed(id);
    dropQuestion();
    asked.clear();
    startsOver = false;
    waitingForExtensions = returning = false;
    freezer.Reset();
    dropPlaceholder();
    if (!page) return;
    if (window.app.pip) window.app.pip->gone(*this);
    if (window.app.tools) window.app.tools->gone(*this);
    if (window.app.translation) window.app.translation->gone(*this);
    if (window.app.sync && !apart()) window.app.sync->detach(*this);
    WKPageSetPageStateClient(page, nullptr);
    WKPageSetPageNavigationClient(page, nullptr);
    WKPageSetPageUIClient(page, nullptr);
    acceptFileDrops(view.get(), nullptr);
    WKViewSetFullScreenCallback(view.get(), nullptr, nullptr);
    leaveShares(*this);
    WKViewSetIsInWindow(view.get(), false);
    // The child window's procedure stores a raw WebView pointer. Destroy
    // the HWND (which closes its page) while that view is still alive.
    if (child && IsWindow(child)) DestroyWindow(child);
    else WKPageClose(page);
    page = nullptr;
    if (window.app.extensions && !window.closing) window.app.extensions->changed(window);
    child = nullptr;
    visible = covered = false;
    view.reset();
}

void Tab::create(WKPageConfigurationRef popup, const std::string& url)
{
    if (view) return;
    imported = 0;
    // Also said for others: the engine keeps a page it was told of for the next one.
    extensionPage = !popup && window.app.extensions && window.app.extensions->prepare(apart() ? std::string() : url);
    if (popup || extensionPage || apart()) dropPlaceholder();
    if (takePlaceholder()) resized(window.frameOf(*this));
    else {
        auto config = popup ? Owned<WKPageConfigurationRef>() : window.app.configuration(window.privateMode, window.tor, offTheRecord ? offTheRecord->store.get() : nullptr, container);
        view = adopt(WKViewCreate(window.frameOf(*this), popup ? popup : config.get(),
            window.preview.tab.get() == this ? window.preview.frame : window.hwnd));
        child = WKViewGetWindow(view.get());
        page = WKViewGetPage(view.get());
    }
    // The page's window is black until its first frame.
    covered = SetWindowRgn(child, CreateRectRgn(0, 0, 0, 0), FALSE);
    WKPageListenForLayoutMilestones(page, kWKDidFirstVisuallyNonEmptyLayout);
    freezer.Reset();
    connect();
    if (window.app.extensions) window.app.extensions->changed(window);
    window.app.tools->created(*this);
    show(window.onScreen(*this) && !window.minimized);
}

void Tab::connect()
{
    if (window.app.sync && !apart()) window.app.sync->attach(*this);
    acceptFileDrops(view.get(), this);
    using Observer = void (*)(double, double, bool, bool, bool, bool, void*);
    using SetObserver = void (*)(WKPageRef, Observer, void*);
    static const auto set = [] {
        HMODULE engine = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
        return engine ? reinterpret_cast<SetObserver>(GetProcAddress(engine, "WKSummitSetWheelObserver")) : nullptr;
    }();
    if (set) set(page, [](double x, double y, bool fingers, bool used, bool end, bool pending, void* data) {
        if (auto* tab = tabWithID(reinterpret_cast<int64_t>(data)))
            tab->window.wheelResult(*tab, x, y, fingers, used, end, pending);
    }, reinterpret_cast<void*>(id));
    WKViewSetFullScreenCallback(view.get(), [](bool enter, const void* info) {
        auto& tab = from(info);
        return tab.window.pageFullscreen(tab, enter);
    }, this);
    takeShares(*this);
    applyUserAgent();
    if (muted) applyMuted();
    WKPageSetCustomBackingScaleFactor(page, window.dpi / 96.);
    WKPageNavigationClientV3 nav {};
    nav.base = { 3, this };
    nav.contentRuleListNotification = PrivacyReport::listed;
    nav.decidePolicyForNavigationAction = [](WKPageRef sender, WKNavigationActionRef action,
        WKFramePolicyListenerRef listener, WKTypeRef, const void* info) {
        if (pagesource::navigation(from(info), action, listener)) return;
        if (from(info).warned(action, listener)) return;
        if (from(info).window.app.bookmarkPages->navigation(from(info), action, listener)) return;
        if (WKNavigationActionShouldPerformDownload(action)) {
            const auto file = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
            if (from(info).overHttps(file).empty()) WKFramePolicyListenerDownload(listener);
            else {
                from(info).refuse(action, listener);
                onMain([id = from(info).id, file, visit = from(info).offTheRecord] {
                    if (auto* tab = tabWithID(id); tab && tab->offTheRecord == visit) tab->startFile(file);
                });
            }
        }
        // A web archive cannot be shown here; the engine would first make a
        // session of its own for it.
        else if (webArchive(urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get()))) {
            from(info).refuse(action, listener);
            from(info).window.showToast(L"Summit can’t show web archives.");
        }
        else if (from(info).storeOfferChosen(action) || from(info).handsOn(action))
            from(info).refuse(action, listener);
        else if (engineWindow(action) && !adopt(WKNavigationActionCopyTargetFrameInfo(action)))
            WKFramePolicyListenerUse(listener); // ui.createNewPage comes
        else if (WKNavigationActionGetNavigationType(action) == kWKFrameNavigationTypeLinkClicked && from(info).window.previewClick(action)
            && from(info).window.previewLink(from(info), urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get()))) {
            from(info).window.lastClick = {};
            from(info).refuse(action, listener);
        } else if (from(info).routed(action)) {
            from(info).refuse(action, listener);
        } else if (from(info).leavesPin(action)) {
            from(info).refuse(action, listener);
        } else if (from(info).rewritten(action)) {
            WKFramePolicyListenerIgnore(listener); // the other address comes
        } else if (auto* follower = from(info).followerFor(action)) {
            const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
            from(info).refuse(action, listener);
            follower->navigate(url, true);
        } else if (WKNavigationActionGetNavigationType(action) == kWKFrameNavigationTypeLinkClicked && from(info).window.backgroundClick(action)) {
            // A link clicked with Ctrl or the middle button: a tab behind this one.
            auto& tab = from(info);
            tab.window.lastClick = {};
            auto request = adopt(WKNavigationActionCopyRequest(action));
            from(info).refuse(action, listener);
            tab.window.open({ urlString(adopt(WKURLRequestCopyURL(request.get())).get()) }, false, nullptr, &tab);
        } else if (from(info).leavesVisit(action)) {
            from(info).refuse(action, listener);
        } else if (from(info).sentOverHttps(action)) {
            WKFramePolicyListenerIgnore(listener); // the https address or a question comes
        } else if (from(info).signsInByAddress(action)) {
            WKFramePolicyListenerIgnore(listener); // the same address comes without them
        } else if (from(info).holdsForm(action, listener)) {
            // The person is asked, or it is not sent.
        } else if (from(info).noteMethod(action), from(info).toContainer(action) || from(info).toOpenTab(action)) {
            from(info).refuse(action, listener);
        } else if (!from(info).window.app.holdNavigation(sender, action, listener))
            from(info).window.app.letNavigationGo(sender, action, listener);
    };
    nav.decidePolicyForNavigationResponse = [](WKPageRef, WKNavigationResponseRef response,
        WKFramePolicyListenerRef listener, WKTypeRef, const void* info) {
        auto frame = adopt(WKNavigationResponseCopyFrameInfo(response));
        auto reply = adopt(WKNavigationResponseCopyResponse(response));
        if (WKFrameInfoGetIsMainFrame(frame.get()) && from(info).asksOffTheRecord(reply.get())) return WKFramePolicyListenerIgnore(listener);
        const int status = WKURLResponseHTTPStatusCode(reply.get());
        // "No content": the page that is shown stays, and nothing is saved.
        if (status == 204 || status == 205) WKFramePolicyListenerUse(listener);
        else if (WKURLResponseIsAttachment(reply.get())
            || (!WKNavigationResponseCanShowMIMEType(response) && WKFrameInfoGetIsMainFrame(frame.get())))
            WKFramePolicyListenerDownload(listener);
        else {
            if (WKFrameInfoGetIsMainFrame(frame.get())) from(info).pendingHTTPStatus = status;
            WKFramePolicyListenerUse(listener);
        }
    };
    nav.didReceiveAuthenticationChallenge = [](WKPageRef, WKAuthenticationChallengeRef challenge, const void* info) {
        auto& tab = from(info);
        if (tab.askedAboutCertificate(challenge)) return;
        if (!tab.window.app.signIns) tab.window.app.signIns = std::make_unique<SignIns>();
        tab.window.app.signIns->asked(tab, challenge);
    };
    nav.didStartProvisionalNavigation = [](WKPageRef, WKNavigationRef, WKTypeRef, const void* info) {
        ContentBlockerService::Shared().PageLoadStarted();
        auto& tab = from(info);
        if (tab.id == tab.window.swipeTab) tab.window.finishSwipe(false);
        if (tab.window.fullscreenTab == &tab) tab.window.toggleFullscreen();
        if (tab.window.app.sync && !tab.apart()) tab.window.app.sync->navigation(tab);
        if (tab.window.app.signIns) tab.window.app.signIns->started(tab);
        tab.dropForm();
        tab.loading = true;
        tab.pendingHTTPStatus = 0;
        tab.provisional = GetTickCount64();
        tab.awaitingTitle.clear();
        tab.failed = false;
        tab.error.clear();
        if (tab.warning || tab.refusedCertificate) {
            tab.warning.reset();
            tab.refusedCertificate.reset();
            tab.window.noticeChanged(tab);
        }
        // Not the load that was asked for.
        if (!tab.asked.empty() && withoutScheme(tab.window.app.bookmarkPages->address(urlString(adopt(WKPageCopyProvisionalURL(tab.page)).get())))
            != withoutScheme(urlString(adopt(WKURLCreateWithUTF8CString(tab.asked.c_str())).get()))) tab.asked.clear();
        tab.addressChanged();
        tab.window.app.tools->starting(tab);
        tab.changed();
    };
    nav.didCommitNavigation = [](WKPageRef, WKNavigationRef, WKTypeRef, const void* info) {
        from(info).committed();
    };
    nav.didFinishNavigation = [](WKPageRef, WKNavigationRef, WKTypeRef, const void* info) {
        from(info).finished();
    };
    nav.renderingProgressDidChange = [](WKPageRef, WKPageRenderingProgressEvents, WKTypeRef, const void* info) {
        from(info).uncover();
    };
    nav.didFailNavigation = nav.didFailProvisionalNavigation =
        [](WKPageRef, WKNavigationRef, WKErrorRef error, WKTypeRef, const void* info) {
            from(info).fail(error);
        };
    nav.webProcessDidTerminate = [](WKPageRef, WKProcessTerminationReason, const void* info) {
        pageKeysEnded(from(info));
        from(info).fail(nullptr);
    };
    nav.navigationActionDidBecomeDownload = [](WKPageRef, WKNavigationActionRef, WKDownloadRef download, const void* info) {
        auto& tab = from(info);
        tab.window.app.downloads->track(download, tab.apart(), tab.window.tor, nullptr, &tab);
    };
    nav.navigationResponseDidBecomeDownload = [](WKPageRef, WKNavigationResponseRef, WKDownloadRef download, const void* info) {
        auto& tab = from(info);
        if (tab.arrivedURL().empty()) tab.showNothing();
        tab.window.app.downloads->track(download, tab.apart(), tab.window.tor, nullptr, &tab);
    };
    nav.contextMenuDidCreateDownload = [](WKPageRef, WKDownloadRef download, const void* info) {
        const auto& tab = from(info);
        tab.window.app.downloads->track(download, tab.apart(), tab.window.tor, nullptr, nullptr, tab.offTheRecord, tab.record.url, tab.container);
    };
    WKPageSetPageNavigationClient(page, &nav.base);

    WKPageUIClientV16 ui {};
    ui.base = { 16, this };
    ui.close = [](WKPageRef, const void* info) {
        PostMessageW(from(info).window.hwnd, closePage, 0, reinterpret_cast<LPARAM>(info));
    };
    // Only a page that is in front.
    ui.printFrame = [](WKPageRef, WKFrameRef frame, const void* info) {
        auto& tab = from(info);
        if (tab.window.tab() == &tab) tab.window.print(frame);
    };
    ui.createNewPage = [](WKPageRef, WKPageConfigurationRef config, WKNavigationActionRef action,
        WKWindowFeaturesRef, const void* info) -> WKPageRef {
        auto& source = from(info).window;
        if (source.closing || from(info).storeOfferChosen(action) || from(info).handsOn(action) || (!engineWindow(action) && from(info).routed(action))) return nullptr;
        // A small window has no other tabs.
        auto& window = source.tabHome();
        // A middle or Ctrl+click opens the link behind this tab.
        const bool behind = source.backgroundClick(action);
        const auto last = Tab::newID();
        // Its address is that of the link from the start, for Stop and Reload
        // (#821), when the page that opens it cannot write into the empty
        // page: the engine relates the two only then.
        PageRecord opens;
        if (!WKPageConfigurationGetRelatedPage(config))
            if (auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get()); url.starts_with("http:") || url.starts_with("https:"))
                opens.url = opens.title = std::move(url);
        const auto target = opens.url;
        window.open(std::move(opens), !behind, config, &from(info));
        if (&window != &source && !behind) SetForegroundWindow(window.hwnd);
        auto* added = std::ranges::max_element(window.tabs, {}, [](auto& item) { return item->id; })->get();
        if (added->id < last) return nullptr;
        added->asked = target;
        added->sizeWaits = !behind;
        auto popup = added->page;
        WKRetain(popup);
        return popup;
    };
    // window.open() with a size asks for it here; later ones are not heard.
    ui.setWindowFrame = [](WKPageRef, WKRect frame, const void* info) { from(info).popUpSized(frame); };
    ui.getWindowFrame = [](WKPageRef, const void* info) {
        RECT rect {};
        GetWindowRect(from(info).window.hwnd, &rect);
        return WKRectMake(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    };
    configureDialogs(ui);
    configureCapture(ui);
    configureProtectedMedia(ui);
    configureStorageAccess(ui);
    configureSiteQuestions(ui);
    WKPageSetPageUIClient(page, &ui.base);
    configureMenu();

    WKPageStateClientV0 state {};
    state.base = { 0, this };
    state.didChangeTitle = [](const void* info) {
        auto& tab = from(info);
        if (tab.failed) return; // the page is gone, and its title with it
        tab.record.title = DisplayText(utf8(string(adopt(WKPageCopyTitle(tab.page)).get())), 512);
        if (!tab.record.title.empty() && tab.record.title != tab.record.url) {
            tab.shownTitle = tab.record.title;
            tab.shownTitleURL = tab.record.url;
        }
        tab.changed();
        if (tab.unrecorded()) return;
        if (!tab.loading) tab.window.titlePin(tab);
        if (tab.window.app.extensions) tab.window.app.extensions->offer(tab);
        if (auto redirect = tab.window.app.typedWatch.Titled(tab.id, tab.arrivedURL(), tab.record.title,
                int64_t(GetTickCount64())))
            tab.window.app.changeHistory(tab, [&](Profile& records) { return records.RememberTypedRedirect(*redirect, std::time(nullptr)); });
        // WebKit can report a title after a short load has finished.
        if (!tab.awaitingTitle.empty() && tab.record.url == tab.awaitingTitle
            && !tab.record.title.empty() && tab.record.title != tab.record.url) {
            tab.awaitingTitle.clear();
            // History keeps no name and password of an address.
            const auto stored = WithoutUserInfo(tab.record.url);
            tab.window.app.changeHistory(tab, [&](Profile& records) {
                const auto visit = std::ranges::find(records.history, stored, &PageRecord::url);
                if (visit == records.history.end() || (!visit->title.empty() && visit->title != visit->url)) return false;
                visit->title = tab.record.title;
                return true;
            });
        }
        tab.window.app.schedule();
    };
    state.didChangeActiveURL = [](const void* info) {
        auto& tab = from(info);
        tab.addressChanged();
        tab.sessionChanged = true;
        tab.changed();
        if (tab.window.app.extensions) tab.window.app.extensions->offer(tab);
    };
    state.didChangeEstimatedProgress = [](const void* info) {
        auto& tab = from(info);
        tab.progress = WKPageGetEstimatedProgress(tab.page);
        tab.changed();
    };
    state.didChangeHasOnlySecureContent = [](const void* info) {
        from(info).noteConnection();
        from(info).changed();
    };
    state.didChangeCanGoBack = state.didChangeCanGoForward = [](const void* info) { from(info).changed(); };
    WKPageSetPageStateClient(page, &state.base);
}

void Tab::navigate(std::string url, bool forPage)
{
    if (externallinks::Is(url)) {
        // Typed, a bookmark or a command: no page. A kept tab never starts a program.
        if (window.app.restoring) return;
        onMain([id = id, url] {
            externallinks::Request request { URLScheme(url), {}, true };
            if (auto* tab = tabWithID(id)) tab->handOn(url, request);
        });
        // The address field shows the page that is there, or a new tab's.
        if (page) addressChanged();
        changed();
        return;
    }
    // The name and icon a person gave the tab stay with it (#712).
    PageRecord next { std::move(url) };
    if (next.url != record.url) quiet.Starts(true);
    next.tabName = record.tabName;
    next.tabIcon = record.tabIcon;
    if (containerMissing() && !(next.url == record.url && containerAgain())) {
        if (next.url == record.url) return askAboutContainer();
        // A pin keeps its question, so that it never goes back to its page unasked.
        if (!pin.empty() && window.tabOfPin(pin) == this) {
            window.open({ next.url }, true);
            return;
        }
        // Another address is a page of no container.
        container = 0;
    }
    if (next.url.empty() || next.url == "summit:home") {
        next.url.clear();
        if (offTheRecord) {
            changeSession(nullptr);
            window.layout();
        } else release();
        record = std::move(next);
        loading = failed = false;
        error.clear();
        window.invalidate();
        window.focusAddress();
        changed(); // the window's title too
        return;
    }
    if (window.tor && !window.app.torReady()) {
        // Nothing of a Tor window loads before tor is connected (#609): the
        // address waits on the Tor page, and loads when tor is ready.
        release();
        record = std::move(next);
        loading = failed = false;
        error.clear();
        window.app.startTor();
        window.invalidate();
        return;
    }
    if (withoutContainer()) return;
    if (auto other = window.app.rewrittenAddress(next.url)) next.url = std::move(*other);
    httpsRounds.Reset();
    httpsSent.clear();
    httpOffer.clear();
    typedHttp.clear();
    if (auto secure = overHttps(next.url); !secure.empty()) {
        httpsRounds.Another(secure);
        httpsSent = next.url = std::move(secure);
        httpsSentAt = GetTickCount64();
    }
    takeSignIn(next.url);
    const PageFocus focus(*this);
    // Another site ends the visit for this tab.
    if (offTheRecord && !offTheRecord->covers(next.url)) {
        changeSession(nullptr);
        window.layout();
        window.invalidate();
    }
    if (const auto found = window.app.warningFor(*this, next.url); !found.url.empty()) {
        record.tabName = next.tabName;
        return warn(found);
    }
    warning.reset();
    returning = false;
    const auto target = next.url;
    // An extension's page and a web page need pages made for them.
    if (page && window.app.extensions && !apart() && window.app.extensions->prepare(target) != extensionPage) release();
    // The record follows the page that is shown.
    const bool stays = page && (asked.empty() || !arrivedURL().empty());
    if (!stays) record = std::move(next);
    else if (failed) record.title = DisplayText(utf8(string(adopt(WKPageCopyTitle(page)).get())), 512);
    asked = stays && forPage ? std::string() : target;
    failed = false;
    error.clear();
    loading = true;
    if (stays) addressChanged();
    progress = 0;
    create(nullptr, target);
    show(window.onScreen(*this) && !window.minimized);
    // An enabled package may inject at document_start on a restored page.
    // Show the window immediately and wait for its verified context.
    waitingForExtensions = !apart() && window.app.extensions && window.app.extensions->starting();
    if (waitingForExtensions) return;
    if (pagesource::is(target)) pagesource::show(*this, target);
    else loadURL(page, target);
    changed();
}

// The keys and the button that the engine names for this action.
Window::Click Window::clickOf(WKNavigationActionRef action) const
{
    static const auto ask = engineCall<unsigned (*)(WKNavigationActionRef)>("WKSummitNavigationActionClick");
    if (!ask) return GetTickCount64() - lastClick.time < 1500 ? lastClick : Click {};
    const auto bits = ask(action);
    return { bits & 1 ? GetTickCount64() : 0, bool(bits & 2), bool(bits & 4), bool(bits & 8), bool(bits & 16) };
}

// The pane a plain click on a link loads in, while this one leads.
Tab* Tab::followerFor(WKNavigationActionRef action) const
{
    const auto* tiling = window.tilingOf(id);
    const auto other = tiling ? FollowerOf(*tiling, id) : 0;
    if (!other || WKNavigationActionGetNavigationType(action) != kWKFrameNavigationTypeLinkClicked) return nullptr;
    const auto click = window.clickOf(action);
    if (!click.time || click.middle || click.ctrl || click.shift || click.alt) return nullptr;
    auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (!frame || !WKFrameInfoGetIsMainFrame(frame.get())) return nullptr;
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    if (!url.starts_with("http:") && !url.starts_with("https:")) return nullptr;
    // A place in the same page stays here.
    if (const auto at = url.find('#'); at != url.npos && record.url.substr(0, record.url.find('#')) == url.substr(0, at)) return nullptr;
    return window.findTab(other);
}

// prefers-color-scheme. A Tor window's pages are not told (#609).
void Tab::applyDark()
{
    if (page) WKPageSetUseDarkAppearanceForTesting(page, !window.tor && darkMode());
}

void Tab::uncover()
{
    if (std::exchange(covered, false) && child) SetWindowRgn(child, nullptr, TRUE);
}

// Not to the page while something is shown in its place: nobody sees it.
HWND Tab::keys() const
{
    if (failed && !popped && window.webApp.empty()) return window.address;
    return popped || failed ? window.hwnd : child;
}

void Tab::focus() const
{
    const auto to = window.preview.tab.get() == this && failed ? window.preview.frame : keys();
    SetFocus(to);
    // What is typed takes the address's place, as in a new tab.
    if (to == window.address) SendMessageW(to, EM_SETSEL, 0, -1);
}

void Tab::show(bool on)
{
    if (!view || popped) return;
    if (!on && !failed && window.app.pip && window.app.pip->waiting(*this)) {
        // Left behind the other page until its video is out (#719).
        SetWindowPos(child, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    visible = on && !failed;
    WKViewSetIsInWindow(view.get(), visible);
    if (visible) resized(window.frameOf(*this));
    ShowWindow(child, visible ? SW_SHOWNA : SW_HIDE);
    // Shown in a window that others cover: its window holds the last frame,
    // and the page is not drawn until the window can be seen (#619, #692).
    if (visible) WKViewSetIsVisible(view.get(), !window.occluded);
    if (!window.closing) window.app.updateFreezing();
}

void Tab::resized(RECT r)
{
    r = responsiveRect(r);
    if (child && !popped) SetWindowPos(child, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
        SWP_NOZORDER | SWP_NOACTIVATE);
}

void Tab::applyUserAgent()
{
    if (!page) return;
    // Tor windows all present Safari on macOS, whatever the setting (#609).
    const auto& preset = FindUserAgentPreset(window.tor ? "safari-macos" : window.app.profile.userAgent);
    const auto* device = window.tor ? nullptr : desktop::ResponsiveUserAgent(responsive);
    WKPageSetCustomUserAgent(page, wkString(wide(device ? device : preset.agent)).get());
}

void Tab::setZoom(double value)
{
    if (!page) return;
    zoom = std::clamp(value, kMinimumZoom, kMaximumZoom);
    if (window.tab() == this) window.hideSearchButton();
    textFactor = tweakTextFactor(*this);
    if (window.app.profile.zoomTextOnly) WKPageSetPageAndTextZoomFactors(page, 1, zoom * textFactor);
    else WKPageSetPageAndTextZoomFactors(page, zoom, textFactor);
}

void Tab::changed()
{
    if (window.closing || window.pendingRefresh) return;
    window.pendingRefresh = true;
    PostMessageW(window.hwnd, refreshPage, 0, 0);
}

// Whether the page to come answers a form: loading it again would send it.
void Tab::noteMethod(WKNavigationActionRef action)
{
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (!frame || !WKFrameInfoGetIsMainFrame(frame.get())) return;
    quiet.Starts(WKNavigationActionHasUnconsumedUserGesture(action), provisional && window.lastInput < provisional);
    const auto method = adopt(WKURLRequestCopyHTTPMethod(adopt(WKNavigationActionCopyRequest(action)).get()));
    posting = method && string(method.get()) == L"POST";
}

// The address of a navigation of the page itself (or a new tab) that only
// asks for one; empty for others.
static std::string mainAddress(WKNavigationActionRef action)
{
    if (const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action)); frame && !WKFrameInfoGetIsMainFrame(frame.get())) return {};
    const auto request = adopt(WKNavigationActionCopyRequest(action));
    if (const auto method = adopt(WKURLRequestCopyHTTPMethod(request.get())); method && string(method.get()) != L"GET") return {};
    return urlString(adopt(WKURLRequestCopyURL(request.get())).get());
}

void Tab::takeSignIn(std::string& url)
{
    auto taken = httpsignin::TakeFromAddress(url);
    if (!taken || (taken->user.empty() && taken->password.empty())) return;
    if (!window.app.signIns) window.app.signIns = std::make_unique<SignIns>();
    window.app.signIns->fill(*this, std::move(*taken));
}

bool Tab::signsInByAddress(WKNavigationActionRef action)
{
    auto url = mainAddress(action);
    if (url.empty() || !adopt(WKNavigationActionCopyTargetFrameInfo(action)) || !httpsignin::TakeFromAddress(url)) return false;
    onMain([id = id, url = mainAddress(action)] {
        if (auto* tab = tabWithID(id); tab && !tab->window.closing) tab->navigate(url, true);
    });
    return true;
}

// A link to another site that a rule for links takes elsewhere (#715).
bool Tab::routed(WKNavigationActionRef action)
{
    // The C API does not tell a redirect: it comes while the page is on its
    // way, without anything pressed since.
    if (WKNavigationActionGetNavigationType(action) != kWKFrameNavigationTypeLinkClicked || !WKNavigationActionHasUnconsumedUserGesture(action)
        || (provisional && window.lastInput < provisional) || window.preview.tab.get() == this) return false;
    const auto url = mainAddress(action);
    return !url.empty() && (window.leavesApp(url) || window.app.routeFollowed(*this, url, !window.backgroundClick(action)));
}

// A pinned tab's plain click to another site (#632, #1358): the pinned page
// stays, and the link opens in the tab that shows it already, in a preview, or
// in a tab after the pinned ones. Not a form, a redirect or a script's step.
bool Tab::leavesPin(WKNavigationActionRef action)
{
    const auto* entry = window.strip.Find(id);
    if (!entry || !entry->pinned || offTheRecord || failed || arrivedURL().empty() || followerFor(action)
        || WKNavigationActionGetNavigationType(action) != kWKFrameNavigationTypeLinkClicked || !WKNavigationActionHasUnconsumedUserGesture(action)
        || (provisional && window.lastInput < provisional)) return false;
    const auto click = window.clickOf(action);
    if (!click.time || click.middle || click.ctrl || click.shift || click.alt || !adopt(WKNavigationActionCopyTargetFrameInfo(action))) return false;
    if (const auto method = adopt(WKURLRequestCopyHTTPMethod(adopt(WKNavigationActionCopyRequest(action)).get())); method && string(method.get()) != L"GET") return false;
    const auto url = mainAddress(action);
    if (url.empty() || !LeavesPinnedSite(record.url, url)) return false;
    if (toOpenTab(action)) return true;
    window.lastClick = {};
    if (!window.previewLink(*this, url)) window.open({ url }, true, nullptr, this);
    return true;
}

// A site that another one replaces (#715).
bool Tab::rewritten(WKNavigationActionRef action)
{
    const auto type = WKNavigationActionGetNavigationType(action);
    if (window.app.profile.linkRouting.rewrites.empty() || type == kWKFrameNavigationTypeBackForward || type == kWKFrameNavigationTypeReload
        || type == kWKFrameNavigationTypeFormSubmitted || type == kWKFrameNavigationTypeFormResubmitted
        || (provisional && window.lastInput < provisional) || window.preview.tab.get() == this) return false;
    // For a new tab this is the only question. A script's window keeps its opener.
    const bool added = !adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (added && type != kWKFrameNavigationTypeLinkClicked) return false;
    const auto url = mainAddress(action);
    auto other = url.empty() ? std::nullopt : window.app.rewrittenAddress(url);
    if (!other || (!added && record.url.substr(0, record.url.find('#')) == url.substr(0, url.find('#')))) return false;
    const bool behind = window.backgroundClick(action) && type == kWKFrameNavigationTypeLinkClicked;
    if (behind) window.lastClick = {};
    onMain([id = id, other = std::move(*other), behind, added] {
        auto* tab = tabWithID(id);
        if (!tab || tab->window.closing) return;
        if (behind || added) tab->window.open({ other }, !behind, nullptr, tab);
        else tab->navigate(other, true);
    });
    return true;
}

// The container cannot be had: an empty tab, never the page with other cookies.
bool Tab::withoutContainer()
{
    if (!container || page || (window.app.containers && !window.privateMode && window.app.containers->store(container))) return false;
    container = 0;
    release();
    record = {};
    loading = failed = false;
    error.clear();
    window.showToast(L"The container of this tab could not be opened, so its page was not loaded.");
    window.invalidate();
    return true;
}

// A site that always opens in another container (#1032, Containers.cpp).
bool Tab::toContainer(WKNavigationActionRef action)
{
    if (!window.app.containers || window.privateMode) return false;
    // A window that the engine makes stays the one it made, in the container
    // of the page that opened it.
    if (engineWindow(action)) return false;
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (frame && !WKFrameInfoGetIsMainFrame(frame.get())) return false;
    const auto request = adopt(WKNavigationActionCopyRequest(action));
    const auto url = urlString(adopt(WKURLRequestCopyURL(request.get())).get());
    const auto type = WKNavigationActionGetNavigationType(action);
    if (type == kWKFrameNavigationTypeBackForward || type == kWKFrameNavigationTypeReload || type == kWKFrameNavigationTypeFormResubmitted) {
        // The page is where it was. What the person does next is a new step.
        if (frame && placed && placedURL.empty()) placedURL = "-";
        return false;
    }
    const auto method = adopt(WKURLRequestCopyHTTPMethod(request.get()));
    const bool form = type == kWKFrameNavigationTypeFormSubmitted || (method && string(method.get()) != L"GET");
    // Typed, a bookmark and the like: Summit asked for it.
    const bool ours = frame && withoutScheme(url) == withoutScheme(urlString(adopt(WKPageCopyPendingAPIRequestURL(page)).get()));
    const bool redirect = frame && !ours && provisional && window.lastInput < provisional;
    return window.app.containers->route(*this, url, redirect, form, ours || (!redirect && WKNavigationActionHasUnconsumedUserGesture(action)), !frame,
        window.backgroundClick(action));
}

// A plain click on a link to a page another tab shows (#731).
bool Tab::toOpenTab(WKNavigationActionRef action)
{
    // Enter on a link counts too. Not in a preview, which would go with this
    // very page.
    if (WKNavigationActionGetNavigationType(action) != kWKFrameNavigationTypeLinkClicked || !WKNavigationActionHasUnconsumedUserGesture(action)
        || window.preview.tab.get() == this) return false;
    const auto held = [](int key) { return GetKeyState(key) < 0; };
    const auto click = window.clickOf(action);
    if (held(VK_SHIFT) || held(VK_CONTROL) || held(VK_MENU) || click.shift || click.alt) return false;
    auto request = adopt(WKNavigationActionCopyRequest(action));
    if (const auto method = adopt(WKURLRequestCopyHTTPMethod(request.get())); method && string(method.get()) != L"GET") return false;
    // In this page's place or in a new tab, not in a frame.
    if (const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action)); frame && !WKFrameInfoGetIsMainFrame(frame.get())) return false;
    return window.app.switchToOpenTab(urlString(adopt(WKURLRequestCopyURL(request.get())).get()), this);
}

// Windows keeps its own logic here; of src/core/PageAddress.h it uses AddressToLoad only:
// the engine's C API gives the committed address itself, and does not tell a
// redirect, which PageAddress must know. The rules are the same: a tab's
// address is that of the last committed page; only an address that a person
// entered shows earlier, in the address field alone, until it arrives, is
// stopped or gives way; a load that Summit starts for a page is the page's.
std::string Tab::arrivedURL() const
{
    if (!page) return {};
    const auto url = [](WKURLRef value) { return urlString(adopt(value).get()); };
    // The active address is that of the load under way, if there is one.
    const bool going = !url(WKPageCopyPendingAPIRequestURL(page)).empty() || !url(WKPageCopyProvisionalURL(page)).empty();
    return window.app.bookmarkPages->address(url(going ? WKPageCopyCommittedURL(page) : WKPageCopyActiveURL(page)));
}

bool Tab::coversPage() const
{
    if (!failed || warning) return failed;
    const auto there = arrivedURL();
    return !there.empty() && there != record.url;
}

bool Tab::canGoBack() const
{
    return coversPage() || (page && WKPageCanGoBack(page));
}

void Tab::reload(bool fromOrigin, LoadStart start)
{
    if (start == LoadStart::Person) quiet.Starts(true);
    if (failed && warning && warning->form) return start == LoadStart::Person ? resendForm() : void();
    // The person's own load goes on from its start; then a page that is not
    // there, or never was, is loaded and not loaded again.
    if (const auto address = AddressToLoad(loading ? asked : std::string(), failed || waitingForExtensions || arrivedURL().empty(), record.url); !address.empty()) {
        // The offer to go on over http stands until the page is there (#1016).
        auto http = failed && !window.tor ? httpOffer : std::string();
        navigate(address);
        typedHttp = std::move(http);
        return;
    }
    if (!page) return;
    if (pagesource::is(record.url)) return navigate(record.url);
    loadStart = start;
    if (fromOrigin) WKPageReloadFromOrigin(page);
    else WKPageReload(page);
}

void Tab::stop()
{
    dropForm();
    // Not given to the engine yet: it would not say that it stopped.
    const bool waits = std::exchange(waitingForExtensions, false);
    const bool held = page && window.app.dropNavigations(page);
    if (page) WKPageStopLoading(page);
    if (waits || held) stopped();
}

// The page's navigation is not made, nor another in its place. The engine says
// nothing of a load that it never began: it ends here, as with Stop.
void Tab::refuse(WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    const bool main = frame && WKFrameInfoGetIsMainFrame(frame.get());
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    // Asked for by a person or by Summit, not by the page. Another load can
    // be on its way still; a redirect is of that one.
    const bool ours = withoutScheme(url) == withoutScheme(urlString(adopt(WKPageCopyPendingAPIRequestURL(page)).get()));
    const bool other = ours && provisional;
    const bool empty = arrivedURL().empty();
    WKFramePolicyListenerIgnore(listener);
    if (!main || (!ours && !empty)) return;
    if (other) {
        asked.clear();
        addressChanged();
        return changed();
    }
    if (empty) showNothing();
    stopped();
}

// A new tab whose address did not become a page: a restart does not ask for it
// again. It is a new tab once more, unless the page that opened it can write
// into it (ui.createNewPage gives an address only when it cannot).
void Tab::showNothing()
{
    if (!asked.empty()) startsOver = true;
    asked.clear();
    record.url = "about:blank";
    record.title.clear();
    changed();
    // Not from inside the engine's call.
    if (startsOver) onMain([id = id] {
        if (auto* tab = tabWithID(id)) tab->startOver();
    });
}

void Tab::startOver()
{
    // A question about its address comes first (handOn), and so does another
    // address.
    if (!startsOver || window.closing || !page || asksProgram() || !asked.empty() || record.url != "about:blank" || !arrivedURL().empty()
        || !urlString(adopt(WKPageCopyPendingAPIRequestURL(page)).get()).empty()) return;
    const bool front = window.tab() == this && GetForegroundWindow() == window.hwnd && !window.editing;
    release();
    record.url.clear();
    provisional = 0;
    loading = failed = false;
    error.clear();
    window.invalidate();
    if (window.tab() == this) window.chrome(); // before the field is the person's
    changed();
    if (front) window.focusAddress();
}

void Tab::stopped()
{
    loadStart = LoadStart::Page;
    provisional = 0;
    loading = false;
    if (window.app.signIns) window.app.signIns->ended(id);
    uncover();
    window.app.updateFreezing();
    asked.clear();
    addressChanged();
    if (shownTitleURL == record.url && !shownTitle.empty()) record.title = shownTitle;
    changed();
}

// The address follows the page that is shown.
void Tab::addressChanged()
{
    if (failed) return;
    if (auto url = arrivedURL(); !url.empty()) {
        record.url = std::move(url);
        // From now on the clean-up counts it.
        if (!unrecorded() && std::exchange(answeredURL, record.url).empty()) window.scheduleCleanUp();
    }
    // A window that a page opened, before it has a page.
    else if (asked.empty() && (loading || record.url.empty())) record.url = "about:blank";
}

void Tab::committed()
{
    httpStatus = std::exchange(pendingHTTPStatus, 0);
    provisional = 0;
    httpsRounds.Reset();
    httpsSent.clear();
    asked.clear();
    storeOffer = false;
    if (window.app.signIns) window.app.signIns->arrived(id);
    dropQuestion();
    dropSiteQuestions(*this, ProtocolOrigin(arrivedURL()));
    if (askedProgram < window.lastInput) askedProgram = 0;
    addressChanged();
    noteConnection();
    postPage = std::exchange(posting, false);
    loadStart = LoadStart::Page;
    formRefused = false;
    if (httpStatus >= 400) window.app.typedWatch.Closed(id);
    else if (!unrecorded() && !quiet.Quiet())
        if (auto redirect = window.app.typedWatch.Committed(id, record.url, {}, int64_t(GetTickCount64())))
            window.app.changeHistory(*this, [&](Profile& records) { return records.RememberTypedRedirect(*redirect, std::time(nullptr)); });
    sessionChanged = true;
    returning = false;
    protections.Clear();
    ++visit;
    // The engine tells only a page's running process.
    applyDark();
    window.app.tools->committed(*this);
    readerActive = std::exchange(readerLoading, false);
    if (window.app.translation) window.app.translation->committed(*this);
    if (window.app.captures) window.app.captures->left(*this);
    if (window.replacing && window.tab() == this) window.replacing->start();
    applySiteMute();
    readerAvailable = false;
    if (readerShown != record.url) readerShown.clear();
    if (std::exchange(media, {}).known) window.mediaChanged();
    // A new page: the last one's protected video notice is gone.
    const bool drm = !std::exchange(drmKeySystem, {}).empty(), noted = !std::exchange(status, {}).empty();
    if (drm || noted || window.tab() == this) window.noticeChanged(*this);
    auto& profile = window.app.profile;
    auto it = profile.siteZoom.find(ZoomKey(record.url));
    setZoom(it == profile.siteZoom.end() ? 1. : it->second);
    changed();
}

void Tab::finished()
{
    uncover();
    loading = false;
    progress = 1;
    // A load kept the page awake; it may freeze now (#692).
    window.app.updateFreezing();
    if (!failed && !readerActive) requestIcon(*this);
    probeReader();
    if (window.app.translation) window.app.translation->loaded(*this);
    if (!failed && !unrecorded() && !readerActive && !quiet.Quiet()) {
        window.titlePin(*this);
        if (window.app.changeHistory(*this, [&](Profile& records) { return records.Visit(savedPage()); }) && httpStatus < 400 && (record.title.empty() || record.title == record.url))
            awaitingTitle = record.url;
        if (window.app.profile.hardenUnfamiliar) window.app.applyHardened(); // may be familiar now
        // Extensions know the shared history only.
        if (auto* commands = window.app.extensions && !window.app.hasOwnHistory(container) ? window.app.extensions->commands() : nullptr) commands->historyVisited(record.url);
        window.app.schedule();
    }
    changed();
    if (!failed && !readerActive) runSiteScript(*this);
    window.app.bookmarkPages->finished(*this);
    if (window.app.feeds) window.app.feeds->loaded(*this);
    if (window.app.readingList) window.app.readingList->loaded(*this);
    if (window.app.extensions) window.app.extensions->offer(*this);
}

void Tab::fail(WKErrorRef reason)
{
    // A video or sound file opened in the tab: its player took the load over.
    if (reason && IsMediaTakeover(utf8(string(adopt(WKErrorCopyDomain(reason)).get())), WKErrorGetErrorCode(reason))) return finished();
    provisional = 0;
    if (window.app.signIns) window.app.signIns->ended(id, reason && WKErrorGetErrorCode(reason) != kWKErrorCodeCancelled && WKErrorGetErrorCode(reason) != kWKErrorCodeFrameLoadInterruptedByPolicyChange);
    uncover();
    if (window.fullscreenTab == this) window.pageFullscreen(*this, false);
    loading = false;
    window.app.updateFreezing(); // as in finished()
    if (reason) {
        auto code = WKErrorGetErrorCode(reason);
        if (code == kWKErrorCodeCancelled || code == kWKErrorCodeFrameLoadInterruptedByPolicyChange) {
            if (warning) return changed(); // stopped by it
            // Stopped; or another address was asked for, which comes now.
            if (urlString(adopt(WKPageCopyPendingAPIRequestURL(page)).get()).empty() && urlString(adopt(WKPageCopyProvisionalURL(page)).get()).empty()) {
                // Of a file it is told before the download (showNothing).
                if (!asked.empty()) startsOver = true;
                asked.clear();
                addressChanged();
            }
            if (shownTitleURL == record.url && !shownTitle.empty()) record.title = shownTitle;
            changed();
            return;
        }
        const auto domain = utf8(string(adopt(WKErrorCopyDomain(reason)).get()));
        if (ClassifyLoadFailure(domain, code) == LoadFailure::None) return changed();
        auto url = urlString(adopt(WKErrorCopyFailingURL(reason)).get());
        url = url.empty() ? record.url : window.app.bookmarkPages->address(url);
        // Try again repeats what was asked for, also when https failed for it
        // (#1016). Not in a Tor window, which asks before http.
        record.url = window.tor ? url : AddressToTryAgain(asked, url);
        explainFailure(domain, code, url, string(adopt(WKErrorCopyLocalizedDescription(reason)).get()));
        proxyScriptFailed = !window.tor && !(window.privateMode && window.app.profile.OwnPrivateProxy())
            && window.app.proxyApplied.mode == "pac" && code == CURLE_URL_MALFORMAT;
        if (proxyScriptFailed) {
            errorTitle = L"The proxy script couldn’t run";
            error = L"Windows couldn’t load or run the proxy script. Check your network settings and try again.";
            errorDetail.clear();
            offline = false;
        }
    } else {
        unverified = false;
        httpOffer.clear();
        errorTitle = L"The page stopped working";
        error = L"The process that showed it has ended. What was typed on it may be lost.";
        errorDetail.clear();
        offline = false;
    }
    showFailure();
}

void Tab::showFailure()
{
    asked.clear();
    failed = true;
    if (window.tab() == this) {
        window.showBars();
        window.hideSearchButton();
    }
    record.title = utf8(errorTitle);
    if (const auto now = GetFocus(); child && now && (now == child || IsChild(child, now))) focus();
    show(false);
    window.noticeChanged(*this);
    if (window.tab() == this) window.announce(failureText());
    if (window.onScreen(*this)) window.invalidate();
    changed();
}
}

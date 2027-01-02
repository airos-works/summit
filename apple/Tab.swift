import SwiftUI
import WebKit

@MainActor
final class Tab: NSObject, ObservableObject, Identifiable {
    weak var browser: Browser?
    let hidden: Bool
    var number = SummitTabLayout.nextID()
    let dragID = UUID()
    @Published var space: String
    var container: UInt32
    var temporary: Bool { browser?.profile.temporary.contains(container) == true }
    @Published var feedOffers: [FeedOffer] = []
    var probedFeeds: Set<String> = []
    @Published var pinID = ""
    @Published var tabName = ""
    @Published var tabIcon = ""
    @Published var address = "" {
        didSet {
            #if os(macOS)
            if address != oldValue { updateSiteSound() }
            #endif
        }
    }
    #if os(macOS)
    @Published var sound = TabSound()
    @Published var viewport: SummitViewport?
    private(set) var pageContainer: NSView?
    var usedInspector = false
    var soundRetry: Task<Void, Never>?
    @Published var findText = ""
    #endif
    @Published var title = ""
    @Published var loading = false
    @Published var progress = 0.0
    @Published var back = false
    @Published var forward = false
    @Published var failure: String?
    @Published var desktop = false
    @Published var reader = false
    @Published var dialog: WebDialog?
    @Published var fieldPrompt: FieldPrompt?
    @Published private(set) var document = UUID()
    @Published var metrics = ""
    let tweaks = PageAppearance()
    @Published var zoom = 1.0
    private var restored: SummitPage?
    // WebKit's opaque history can include form data. Keep it only in
    // this live tab, never in SummitPage, disk snapshots or Sync.
    private var suspendedHistory: Any?
    private var pendingPost = false
    private(set) var postPage = false
    private var loadStart: SummitLoadStart = .page
    fileprivate var refusedResend = false
    #if os(macOS) && DEBUG
    var inspectLinkMenu: ((NSMenu) -> Void)?
    #endif
    var use = TabUse()
    #if os(iOS)
    private(set) var pull: PullToReload?
    var printOnFinish = false
    #endif
    private var observations: [NSKeyValueObservation] = []
    private var original: SummitPage?
    private(set) var existingView: WKWebView?
    private var suppliedConfiguration: WKWebViewConfiguration?
    @Published private(set) var pendingLoad: Task<Void, Never>?
    private var routed = false

    init(_ browser: Browser, hidden: Bool = false, restored: SummitPage? = nil,
         configuration: WKWebViewConfiguration? = nil) {
        self.browser = browser
        self.hidden = hidden
        space = restored?.space ?? browser.core.spaces[0].identifier
        container = hidden ? 0 : restored?.container ?? browser.core.spaces[0].container
        self.restored = restored
        suppliedConfiguration = configuration
        super.init()
        if let restored {
            pinID = restored.pinID
            tabName = restored.tabName
            tabIcon = restored.tabIcon
            address = restored.address
            title = restored.title
            #if os(macOS)
            updateSiteSound()
            #endif
        }
    }

    var label: String {
        if !tabName.isEmpty { return tabName }
        if !title.isEmpty { return title }
        return URL(string: address)?.host ?? (hidden ? "Private Tab" : "New Tab")
    }

    var page: SummitPage? {
        if let original {
            original.space = space
            original.temporary = temporary
            original.pinID = pinID
            original.tabName = tabName
            original.tabIcon = tabIcon
            return original
        }
        guard let url = URL(string: address), url.isWeb else { return nil }
        let page = SummitPage(address: address, title: title)
        page.pinID = pinID
        page.tabName = tabName
        page.tabIcon = tabIcon
        page.space = space
        page.container = container
        page.temporary = temporary
        return page
    }

    var canExport: Bool { hasReadableDocument && browser?.active === self }

    var hasReadableDocument: Bool {
        guard let page, !SummitCore.isSyncAuthorization(page.address), let web = existingView,
              !loading, !web.isLoading, failure == nil else { return false }
        return reader || web.url?.absoluteString == page.address
    }

    var view: WKWebView {
        if let existingView { return existingView }
        let configuration = suppliedConfiguration ?? WKWebViewConfiguration()
        if suppliedConfiguration == nil {
            #if os(macOS)
            configuration.summitColorFilter(true)
            configuration.preferences.summitApply()
            // WebKit's Mac embedder default disables video presentation.
            configuration.preferences.summitAllowPicture(true)
            #endif
            configuration.websiteDataStore = browser!.store(hidden: hidden, container: container)
            if #available(macOS 15.4, iOS 18.4, *), !hidden {
                configuration.webExtensionController = browser!.extensions.controller
            }
            configuration.preferences.javaScriptCanOpenWindowsAutomatically = false
            configuration.allowsAirPlayForMediaPlayback = true
            configuration.mediaTypesRequiringUserActionForPlayback = browser!.core.allowAutoplay ? [] : .audio
            #if os(iOS)
            configuration.allowsInlineMediaPlayback = true
            configuration.allowsPictureInPictureMediaPlayback = true
            configuration.preferences.isElementFullscreenEnabled = true
            #endif
        }
        // A window opened by a page can inherit the opener's controller.
        // A per-site exception in that window must not change the opener.
        if suppliedConfiguration != nil {
            configuration.userContentController = WKUserContentController()
        }
        FieldChooser.install(configuration.userContentController, tab: self)
        #if os(iOS)
        PagePrintRequest.install(configuration.userContentController, tab: self)
        #endif
        suppliedConfiguration = nil
        #if os(iOS)
        let web: WKWebView = MobileWebView(frame: .zero, configuration: configuration)
        #else
        let web = WKWebView(frame: .zero, configuration: configuration)
        #endif
        existingView = web
        web.navigationDelegate = self
        web.uiDelegate = self
        web.allowsBackForwardNavigationGestures = true
        #if os(iOS)
        pull = PullToReload(self, in: web)
        #endif
        #if os(macOS)
        web.allowsMagnification = true
        if let viewport { web.customUserAgent = viewport.userAgent }
        // WebKit docks its inspector as a sibling of the inspected view.
        // SwiftUI can replace a host on every tab switch or split change.
        // Keep both views together when the tab moves to a new host.
        let container = NSView(frame: web.frame)
        web.autoresizingMask = [.width, .height]
        container.addSubview(web)
        pageContainer = container
        #endif
        #if DEBUG
        web.isInspectable = !hidden
        #endif
        browser?.configureRules(web)
        func observe<T>(_ key: KeyPath<WKWebView, T>) -> NSKeyValueObservation {
            web.observe(key, options: [.new]) { [weak self] _, _ in
                Task { @MainActor in self?.refresh() }
            }
        }
        observations = [observe(\.url), observe(\.title), observe(\.estimatedProgress),
                        observe(\.isLoading), observe(\.canGoBack), observe(\.canGoForward)]
        #if os(macOS)
        observations.append(web.observe(\.summitAudible, options: [.new]) { [weak self] _, _ in
            Task { @MainActor in self?.updateAudible() }
        })
        applyTabSound()
        #endif
        return web
    }

    private func refresh() {
        guard let web = existingView else { return }
        let oldTitle = title, oldAddress = address, oldLoading = loading
        // A single load can trigger several KVO callbacks with the same
        // state. @Published also invalidates the UI on equal assignments.
        if !reader, let url = web.url, url.isWeb {
            let nextAddress = url.absoluteString, nextTitle = web.title ?? ""
            if address != nextAddress { address = nextAddress }
            if title != nextTitle { title = nextTitle }
        }
        let nextLoading = web.isLoading, nextProgress = web.estimatedProgress
        let nextBack = web.canGoBack, nextForward = web.canGoForward
        if nextLoading || oldAddress != address { browser?.stopReading(self) }
        if loading != nextLoading { loading = nextLoading }
        if progress != nextProgress { progress = nextProgress }
        if back != nextBack { back = nextBack }
        if forward != nextForward { forward = nextForward }
        #if os(iOS)
        if !loading && printOnFinish {
            printOnFinish = false
            MobilePrintJob.begin(self, save: false, fromPage: true)
        }
        #endif
        #if os(macOS)
        // BrowserCommands observes the focused Browser. Refresh its menu
        // validation when a navigation finishes without a change of focus.
        if let browser, browser.active === self, loading != oldLoading || address != oldAddress {
            browser.objectWillChange.send()
        }
        #endif
        if #available(macOS 15.4, iOS 18.4, *), !hidden {
            var changed: WKWebExtension.TabChangedProperties = []
            if title != oldTitle { changed.insert(.title) }
            if address != oldAddress { changed.insert(.URL) }
            if loading != oldLoading { changed.insert(.loading) }
            if !changed.isEmpty { browser?.extensions.controller.didChangeTabProperties(changed, for: self) }
        }
    }

    func activate() {
        if let restored {
            self.restored = nil
            if let state = suspendedHistory {
                suspendedHistory = nil
                loadStart = .automatic
                view.interactionState = state
                if view.backForwardList.currentItem != nil || view.isLoading { return }
            }
            if restored.temporary, let url = URL(string: restored.address) { loadInContainer(url) }
            else { open(restored.address) }
        }
    }

    var unloaded: Bool { restored != nil }
    func forgetSuspendedHistory() { suspendedHistory = nil }

    private func historyForRestore(_ page: SummitPage) -> Any? {
        if unloaded { return suspendedHistory }
        if let web = existingView, web.backForwardList.currentItem?.url.absoluteString == page.address,
           !reader && !postPage && failure == nil {
            return web.interactionState
        }
        return nil
    }

    // A new, unloaded tab retains neither the old view nor its pending work.
    func forCloseUndo() -> Tab? {
        guard let browser, !hidden, pinID.isEmpty, !SummitCore.isSyncAuthorization(address) else { return nil }
        let saved = page
        guard saved != nil || address.isEmpty else { return nil }
        let copy = Tab(browser, restored: saved)
        copy.number = number
        copy.space = space
        copy.container = container
        copy.tabName = tabName
        copy.tabIcon = tabIcon
        copy.desktop = desktop
        if let saved { copy.suspendedHistory = historyForRestore(saved) }
        return copy
    }

    func unload(_ page: SummitPage) {
        suspendedHistory = historyForRestore(page)
        dispose()
        pendingLoad = nil
        loading = false
        progress = 0
        postPage = false
        feedOffers = []
        document = UUID()
        original = nil
        reader = false
        back = false
        forward = false
        failure = nil
        restored = page
        address = page.address
        title = page.title
    }

    func dispose() {
        browser?.stopReading(self)
        cancelResend()
        #if os(iOS)
        MobilePrintJob.cancel(self)
        endFind()
        pull?.detach()
        pull = nil
        #endif
        #if os(macOS)
        browser?.cards.drop(document)
        if existingView?.summitInspector?.isConnected == true { existingView?.summitInspector?.close() }
        if browser?.pageEditor?.tab === self { browser?.pageEditor?.close(returnFocus: false) }
        #endif
        pendingLoad?.cancel()
        fieldPrompt?.dismiss()
        dialog?.answer(nil)
        dialog = nil
        observations.removeAll()
        existingView?.stopLoading()
        #if os(macOS)
        if let web = existingView, usedInspector {
            // The local inspector can disconnect before its resource tree
            // replies arrive. WebKit sends PauseAllMediaPlayback to every
            // content process. Keep the inspected page alive until those
            // replies have drained, without retaining the tab or its window.
            web.pauseAllMediaPlayback { [web] in withExtendedLifetime(web) {} }
        } else {
            existingView?.pauseAllMediaPlayback()
        }
        usedInspector = false
        #else
        existingView?.pauseAllMediaPlayback()
        #endif
        existingView?.navigationDelegate = nil
        existingView?.uiDelegate = nil
        existingView = nil
        tweaks.detach()
        #if os(macOS)
        pageContainer = nil
        if soundRetry != nil { applyTabSound() }
        updateAudible()
        #endif
    }

    func open(_ text: String) {
        guard let request = browser?.core.resolve(text, privateMode: hidden) else {
            browser?.notice = "Enter a web address or search terms."
            return
        }
        routed = false
        if let url = request.url, request.httpMethod == "GET", let destination = destination(url) {
            #if os(macOS)
            // A new small window has no committed store yet. Choose the
            // destination before attaching the view or showing the window.
            if browser?.smallWindow == true && address.isEmpty && existingView == nil {
                container = destination.container
                routed = true
                load(URLRequest(url: url))
                return
            }
            #endif
            move(url, to: destination)
        } else {
            load(request)
        }
    }

    private func destination(_ url: URL, form: Bool = false) -> SummitSpace? {
        guard let core = browser?.core else { return nil }
        let id = core.route(url.absoluteString, current: container, privateMode: hidden, routed: routed, form: form)
        return id == 0 ? nil : core.containers.first { $0.container == id }
    }

    private func move(_ url: URL, to space: SummitSpace) {
        guard let browser else { return }
        openRouted(url, in: space, background: browser.active !== self)
        if address.isEmpty { browser.close(self) }
    }

    private func openRouted(_ url: URL, in space: SummitSpace, background: Bool) {
        guard let browser else { return }
        // A fresh GET in the destination store never forwards the old
        // container's headers, POST body or opener.
        let target = browser.newTab(container: space.container, source: self, background: background)
        target.loadInContainer(url)
    }

    func loadInContainer(_ url: URL) {
        routed = true
        load(URLRequest(url: url))
    }

    func load(_ request: URLRequest) {
        guard let url = request.url, url.isWeb else { return }
        browser?.stopReading(self)
        cancelResend()
        loadStart = .page
        suspendedHistory = nil
        restored = nil
        if browser?.active === self {
            browser?.focusAddress = false
            browser?.panel = nil
        }
        original = nil
        reader = false
        failure = nil
        address = url.absoluteString
        title = ""
        pendingLoad?.cancel()
        if let browser, (hidden || browser.core.blockTrackers), let task = browser.preparingRules {
            loading = true
            pendingLoad = Task { [weak self] in
                await task.value
                guard !Task.isCancelled, let self else { return }
                pendingLoad = nil
                view.load(request)
            }
        } else {
            pendingLoad = nil
            view.load(request)
        }
    }

    func go(to item: WKBackForwardListItem?) {
        guard let item else { return }
        cancelResend()
        loadStart = .person
        if view.go(to: item) == nil { loadStart = .page }
    }

    func backOrForward(_ forward: Bool) {
        let list = view.backForwardList
        go(to: forward ? list.forwardItem : list.backItem)
    }

    func reloadAfterSettingChange() {
        // A setting change is never authorization to repeat a POST.
        guard !postPage, !loading, !reader, let web = existingView else { return }
        loadStart = .automatic
        if web.reload() == nil { loadStart = .page }
    }

    func reload() {
        cancelResend()
        if let pendingLoad {
            pendingLoad.cancel()
            self.pendingLoad = nil
            loading = false
            failure = "Navigation stopped."
        }
        else if loading { view.stopLoading() }
        else if failure != nil || reader { open(address) }
        else {
            loadStart = .person
            if view.reload() == nil { loadStart = .page }
        }
    }

    private func cancelResend() {
        if let question = browser?.resend, question.tab === self { question.answer(false) }
    }

    func adjustZoom(_ direction: Int) {
        guard let core = browser?.core else { return }
        zoom = core.adjustZoom(address, current: zoom, direction: direction, remember: !hidden)
        view.pageZoom = zoom
    }

    #if os(macOS)
    func find(_ text: String, backwards: Bool) {
        let config = WKFindConfiguration()
        config.backwards = backwards
        view.find(text, configuration: config) { _ in }
    }
    #else
    // A tiled or background view can stay alive after the user leaves it.
    // Discard its query and highlights with the old document.
    func endFind() {
        guard let web = existingView, let find = web.findInteraction else { return }
        find.dismissFindNavigator()
        find.searchText = nil
        web.isFindInteractionEnabled = false
    }
    #endif

    // Use the same isolated selection logic as the desktop port. Never attach
    // the result to another document, even after a reload of the same URL.
    func highlightedLink() async -> String? {
        guard let browser, let web = existingView, let page, !reader, failure == nil, !loading,
              !SummitCore.isSyncAuthorization(page.address), web.url?.absoluteString == page.address,
              let resource = Bundle.main.url(forResource: "selection-link", withExtension: "js"),
              let script = try? String(contentsOf: resource, encoding: .utf8) else { return nil }
        let original = document
        let value = try? await web.evaluateJavaScript("JSON.parse(\n" + script + "\n)", in: nil, contentWorld: .defaultClient)
        guard self.browser === browser, browser.active === self, original == document, existingView === web,
              web.url?.absoluteString == page.address, !loading, !reader,
              let result = value as? [String: String], let directive = result["directive"] else { return nil }
        return browser.core.highlight(page.address, directive: directive)
    }

    func toggleReader() async {
        if reader { open(address); return }
        guard let page else { return }
        do {
            let script = try ["Readability", "purify", "extract"].map { name -> String in
                guard let url = Bundle.main.url(forResource: name, withExtension: "js") else {
                    throw CocoaError(.fileNoSuchFile)
                }
                return try String(contentsOf: url, encoding: .utf8)
            }.joined(separator: "\n;\n")
            let value = try await view.evaluateJavaScript(script, in: nil, contentWorld: .world(name: UUID().uuidString))
            guard let text = value as? String, !text.isEmpty, address == page.address,
                  let data = try JSONSerialization.jsonObject(with: Data(text.utf8)) as? [String: String],
                  let html = data["html"] else { throw CocoaError(.fileReadCorruptFile) }
            original = page
            reader = true
            view.loadHTMLString(html, baseURL: nil)
        } catch { browser?.notice = "Summit couldn’t find an article on this page." }
    }

    func inspectMedia() async {
        metrics = "Checking WebKit…"
        let code = """
        const gl = document.createElement("canvas").getContext("webgl2");
        const rows = ["WebGL 2: " + (gl ? gl.getParameter(gl.RENDERER) : "unavailable"),
          "WebGPU: " + (navigator.gpu ? "available" : "unavailable")];
        const video = {contentType:'video/mp4; codecs="avc1.42E01E"', width:1280, height:720, bitrate:3000000, framerate:30};
        try {
          const result = await navigator.mediaCapabilities.decodingInfo({type:"file", video});
          rows.push("H.264: " + (result.supported ? (result.powerEfficient ? "power efficient" : "supported") : "unavailable"));
        } catch { rows.push("H.264: unknown"); }
        if (!isSecureContext) rows.push("Open an HTTPS site to check FairPlay.");
        else {
          try {
            const access = await navigator.requestMediaKeySystemAccess("com.apple.fps",
              [{initDataTypes:["sinf"],videoCapabilities:[{contentType:video.contentType}]}]);
            await access.createMediaKeys();
            rows.push("FairPlay: media keys available");
          } catch (e) { rows.push("FairPlay: " + e.name); }
        }
        return rows.join("\\n");
        """
        do {
            let result = try await view.callAsyncJavaScript(code, arguments: [:], in: nil, contentWorld: .defaultClient)
            metrics = result as? String ?? "No result"
        } catch { metrics = error.localizedDescription }
    }
}

extension URL {
    var isWeb: Bool { ["https", "http"].contains(scheme?.lowercased()) && host != nil && !SummitCore.onion(absoluteString) }
}

private extension WKNavigationAction {
    var ordinaryLink: Bool {
        guard navigationType == .linkActivated, request.httpMethod == "GET", !shouldPerformDownload else { return false }
        #if os(macOS)
        return buttonNumber == 1 && modifierFlags.isEmpty
        #else
        if #available(iOS 18.4, *) {
            return modifierFlags.isEmpty && (buttonNumber.isEmpty || buttonNumber == .primary)
        }
        return true
        #endif
    }

    #if os(macOS)
    // The Mac WebEventFactory gives WebKit a button mask, distinct from
    // NSEvent.buttonNumber. Shift brings a modified click to the front.
    var openLinkedTab: Bool {
        navigationType == .linkActivated && request.httpMethod == "GET" && !shouldPerformDownload
            && (buttonNumber == 4 || (buttonNumber == 1 && modifierFlags.contains(.command)))
    }
    #endif
}

extension Tab: WKNavigationDelegate {
    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction, preferences: WKWebpagePreferences,
                 decisionHandler: @escaping (WKNavigationActionPolicy, WKWebpagePreferences) -> Void) {
        guard let url = action.request.url, let core = browser?.core else { decisionHandler(.cancel, preferences); return }
        let main = action.targetFrame?.isMainFrame ?? true
        if main && action.navigationType != .formResubmitted { cancelResend() }
        guard url.isWeb || ["about", "blob", "data"].contains(url.scheme) else {
            decisionHandler(.cancel, preferences)
            if main { failure = "This address requires a different app or network." }
            return
        }
        #if os(iOS)
        if desktop { preferences.preferredContentMode = .desktop }
        #endif
        if main && url.isWeb {
            if action.navigationType == .linkActivated { routed = false }
            if !hidden { browser?.applyExceptions(url, in: webView, preferences: preferences) }
            if #available(macOS 15.2, iOS 18.2, *) {
                if core.httpsOnly { preferences.preferredHTTPSNavigationPolicy = .errorOnFailure }
            } else if core.httpsOnly && url.scheme == "http" {
                decisionHandler(.cancel, preferences)
                failure = "HTTPS-Only is enabled. Open the HTTPS version of this page."
                return
            }
            if action.navigationType == .linkActivated, action.request.httpMethod == "GET",
               action.targetFrame != nil, !action.shouldPerformDownload {
                let cleaned = core.navigation(url.absoluteString, from: address)
                #if os(iOS)
                if action.ordinaryLink, action.sourceFrame.isMainFrame, let next = URL(string: cleaned),
                   browser?.goToOpenTab(next, container: container, from: self) == true {
                    decisionHandler(.cancel, preferences)
                    return
                }
                #endif
                #if os(macOS)
                let leavesPin = !pinID.isEmpty && !hidden && action.modifierFlags.isEmpty
                    && (action.buttonNumber == 1 || action.buttonNumber == 0)
                    && action.summitUserInitiated() && !action.summitRedirect()
                    && SummitCore.leavesPinnedSite(webView.url?.absoluteString ?? address, destination: cleaned)
                if action.openLinkedTab || leavesPin, let browser, let next = URL(string: cleaned), next.isWeb {
                    decisionHandler(.cancel, preferences)
                    let background = !leavesPin && !action.modifierFlags.contains(.shift)
                    if let space = destination(next) {
                        openRouted(next, in: space, background: background)
                    } else {
                        let tab = browser.linkedTab(from: self, url: next, background: background)
                        tab.load(URLRequest(url: next))
                    }
                    return
                }
                // WebEventFactory::toNSButtonNumber returns a bit mask.
                // The primary button is 1 and 0 means no mouse button.
                if action.modifierFlags.isEmpty, action.buttonNumber == 1,
                   action.sourceFrame.isMainFrame, let target = browser?.follower(of: self),
                   let next = URL(string: cleaned), next.isWeb,
                   next.absoluteString.split(separator: "#").first != webView.url?.absoluteString.split(separator: "#").first {
                    decisionHandler(.cancel, preferences)
                    target.load(URLRequest(url: next))
                    return
                }
                #endif
                if cleaned != url.absoluteString, let next = URL(string: cleaned), next.isWeb {
                    decisionHandler(.cancel, preferences)
                    load(URLRequest(url: next))
                    return
                }
            }
            let form = action.request.httpMethod != "GET" || action.navigationType == .formSubmitted
                || action.navigationType == .formResubmitted
            if !action.shouldPerformDownload, let space = destination(url, form: form) {
                if form {
                    browser?.notice = "This site normally opens in \(space.name). The form stayed in its original tab."
                } else {
                    decisionHandler(.cancel, preferences)
                    #if os(macOS)
                    if action.openLinkedTab {
                        openRouted(url, in: space, background: !action.modifierFlags.contains(.shift))
                        return
                    }
                    #endif
                    move(url, to: space)
                    return
                }
            }
        }
        if action.targetFrame?.isMainFrame == true && !action.shouldPerformDownload {
            pendingPost = action.request.httpMethod != "GET" || action.navigationType == .formResubmitted
        }
        if action.navigationType == .formResubmitted && !action.shouldPerformDownload {
            let start = main ? loadStart : .page
            if main { loadStart = .page }
            askToResend(url, in: webView, start: start) { send in
                decisionHandler(send ? .allow : .cancel, preferences)
            }
            return
        }
        decisionHandler(action.shouldPerformDownload ? .download : .allow, preferences)
    }

    func webView(_ webView: WKWebView, decidePolicyFor response: WKNavigationResponse,
                 decisionHandler: @escaping (WKNavigationResponsePolicy) -> Void) {
        let http = response.response as? HTTPURLResponse
        let disposition = http?.value(forHTTPHeaderField: "Content-Disposition") ?? ""
        if allowsFeeds, browser?.core.refreshFeeds == true, !pendingPost, response.isForMainFrame, browser?.active === self, browser?.feedSheet == nil,
           !SummitCore.isAttachment(disposition), let url = response.response.url,
           ["application/rss+xml", "application/atom+xml", "application/feed+json", "application/rdf+xml"]
                .contains(response.response.mimeType?.lowercased() ?? ""),
           !probedFeeds.contains(url.absoluteString), let request = SummitFeedRequest.preview(url.absoluteString) {
            probedFeeds.insert(url.absoluteString)
            decisionHandler(.cancel)
            browser?.showFeeds(preview: request)
            return
        }
        let download = SummitCore.isAttachment(disposition) || !response.canShowMIMEType
        #if DEBUG
        if CommandLine.arguments.contains("--summit-smoke"), response.response.url?.path == "/download" {
            print("Attachment policy, displayable=\(response.canShowMIMEType) download=\(download)")
            fflush(stdout)
        }
        #endif
        if !download, response.isForMainFrame {
            tweaks.prepare(self, web: webView, url: response.response.url)
        }
        decisionHandler(download ? .download : .allow)
    }

    func webView(_ webView: WKWebView, navigationAction: WKNavigationAction, didBecome download: WKDownload) {
        browser?.track(download, hidden: hidden)
    }
    func webView(_ webView: WKWebView, navigationResponse: WKNavigationResponse, didBecome download: WKDownload) {
        browser?.track(download, hidden: hidden)
    }

    func webView(_ webView: WKWebView, didCommit navigation: WKNavigation!) {
        browser?.stopReading(self)
        cancelResend()
        loadStart = .page
        refusedResend = false
        postPage = pendingPost
        pendingPost = false
        use.navigated()
        #if os(iOS)
        MobilePrintJob.cancel(self)
        endFind()
        #endif
        #if os(macOS)
        browser?.focusSubmittedPage(self)
        if let url = webView.url, SummitCore.isSyncAuthorization(url.absoluteString) {
            webView.summitInspector?.close()
            webView.configuration.preferences.summitDeveloperExtras(false)
            if viewport != nil {
                viewport = nil
                webView.customUserAgent = nil
            }
        }
        browser?.cards.drop(document)
        if browser?.pageEditor?.tab === self { browser?.pageEditor?.close(returnFocus: false) }
        findText = ""
        #endif
        feedOffers = []
        document = UUID()
        if fieldPrompt?.current == false { fieldPrompt?.dismiss() }
        failure = nil
        if let url = webView.url, url.isWeb {
            original = nil
            reader = false
            zoom = hidden ? 1 : browser?.core.zoom(url.absoluteString) ?? 1
            webView.pageZoom = zoom
        }
        refresh()
        tweaks.commit(self, web: webView)
        #if os(macOS)
        applyTabSound()
        #endif
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        refresh()
        tweaks.finish(self, web: webView)
        discoverFeeds(webView)
        if !hidden, !reader, webView.url?.isWeb == true, let page {
            browser?.core.visit(page)
            browser?.save()
        }
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        let ns = error as NSError
        if ns.domain == NSURLErrorDomain && ns.code == NSURLErrorCancelled { return }
        #if os(macOS)
        browser?.cancelSubmittedFocus(self)
        #endif
        loadStart = .page
        // Switching from a page load to a WKDownload interrupts the
        // provisional navigation. WebKit's Cocoa policy errors use the
        // legacy WebKitErrorDomain, distinct from WKErrorDomain.
        if ns.code == 102 && (ns.domain == "WebKitErrorDomain" || ns.domain == WKError.errorDomain) { return }
        failure = error.localizedDescription
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) {
        self.webView(webView, didFailProvisionalNavigation: navigation, withError: error)
    }

    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        browser?.stopReading(self)
        cancelResend()
        #if os(iOS)
        MobilePrintJob.cancel(self)
        endFind()
        #endif
        loadStart = .page
        loading = false
        failure = "The web process stopped. Reload to continue."
    }
}

// WebKit holds the original request until this decision is answered.
// Never copy form data into a second request or into the session.
@MainActor
final class FormResubmission: Identifiable {
    weak var tab: Tab?
    private weak var web: WKWebView?
    private let document: UUID
    let url: URL
    let question: SummitResend
    private var decision: ((Bool) -> Void)?

    init(_ tab: Tab, _ web: WKWebView, _ url: URL, _ question: SummitResend, _ decision: @escaping (Bool) -> Void) {
        self.tab = tab
        self.web = web
        self.document = tab.document
        self.url = url
        self.question = question
        self.decision = decision
    }

    func answer(_ approved: Bool) {
        guard let reply = decision else { return }
        decision = nil
        guard let tab, let owner = tab.browser, owner.resend === self else { reply(false); return }
        owner.resend = nil
        let send = approved && web != nil && tab.existingView === web && tab.document == document
            && owner.tabs.contains(tab) && (owner.active === tab || owner.paneTabs.contains(tab))
        tab.refusedResend = !send
        reply(send)
    }

    func replaceDecision(_ next: @escaping (Bool) -> Void) {
        let old = decision
        decision = next
        old?(false)
    }
}

extension Tab {
    private func askToResend(_ url: URL, in web: WKWebView, start: SummitLoadStart, decide: @escaping (Bool) -> Void) {
        guard let owner = browser, owner.tabs.contains(self), existingView === web else { decide(false); return }
        if let pending = owner.resend, pending.tab === self, pending.url == url, start != .automatic {
            pending.replaceDecision(decide)
            return
        }
        let visible = owner.active === self || owner.paneTabs.contains(self)
        let busy = owner.resend != nil || owner.panel != nil || dialog != nil || fieldPrompt != nil
        guard let question = SummitResend(address: url.absoluteString, start: start, visible: visible,
                                          busy: busy, refused: refusedResend) else {
            refusedResend = true
            decide(false)
            return
        }
        if question.showTab { owner.select(self) }
        owner.resend = FormResubmission(self, web, url, question, decide)
    }
}

struct WebDialog: Identifiable {
    let id = UUID()
    let host: String
    let text: String
    let prompt: String?
    let cancellable: Bool
    var confirm = "OK"
    let answer: (String?) -> Void
}

extension Tab: WKUIDelegate {
    func webView(_ webView: WKWebView, decideMediaCapturePermissionsFor origin: WKSecurityOrigin,
                 initiatedBy frame: WKFrameInfo, type: WKMediaCaptureType) async -> WKPermissionDecision {
        // A saved grant is only for the exact top-level HTTPS origin.
        // In particular, never grant an embedded frame the parent's answer.
        guard let core = browser?.core, let url = webView.url, url.isWeb,
              origin.protocol == "https", url.scheme == "https",
              let host = url.host(), host == origin.host, url.port != 0,
              (url.port ?? 443) == (origin.port == 0 ? 443 : origin.port) else { return .prompt }
        let site = SummitCore.permissionOrigin(url.absoluteString)
        guard !site.isEmpty else { return .prompt }
        let kinds: [String]
        switch type {
        case .camera: kinds = ["camera"]
        case .microphone: kinds = ["microphone"]
        case .cameraAndMicrophone: kinds = ["camera", "microphone"]
        @unknown default: return .prompt
        }
        let answers = kinds.map { core.answer($0, origin: site, privateMode: hidden)?.boolValue }
        if answers.contains(false) { return .deny }
        guard frame.isMainFrame, answers.allSatisfy({ $0 == true }) else { return .prompt }
        return .grant
    }

    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration,
                 for action: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? {
        guard action.targetFrame == nil else { return nil }
        #if os(macOS)
        if let browser, browser.smallWindow && !action.openLinkedTab {
            return browser.openSmallWindow(configuration: configuration).active.view
        }
        #endif
        // Leave scripted windows, modified clicks and submissions alone.
        if action.ordinaryLink, action.sourceFrame.isMainFrame, let url = action.request.url,
           let next = browser?.core.navigation(url.absoluteString, from: address),
           let destination = URL(string: next),
           browser?.goToOpenTab(destination, container: container, from: self) == true { return nil }
        #if os(macOS)
        // WebKit owns navigation for a new browsing context. Keep its
        // configuration and return the new view without loading it twice.
        return browser?.linkedTab(from: self, url: action.request.url,
            background: action.openLinkedTab && !action.modifierFlags.contains(.shift), configuration: configuration).view
        #else
        return browser?.newTab(hidden: hidden, configuration: configuration, source: self).view
        #endif
    }

    func webViewDidClose(_ webView: WKWebView) { browser?.close(self) }

    private func ask(_ frame: WKFrameInfo, _ text: String, prompt: String? = nil, cancellable: Bool = true,
                     answer: @escaping (String?) -> Void) {
        guard browser?.active === self, dialog == nil else { answer(nil); return }
        dialog = WebDialog(host: frame.securityOrigin.host, text: text, prompt: prompt, cancellable: cancellable, answer: answer)
    }

    func webView(_ webView: WKWebView, runJavaScriptAlertPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping () -> Void) {
        ask(frame, message, cancellable: false) { _ in completionHandler() }
    }
    func webView(_ webView: WKWebView, runJavaScriptConfirmPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (Bool) -> Void) {
        ask(frame, message) { completionHandler($0 != nil) }
    }
    func webView(_ webView: WKWebView, runJavaScriptTextInputPanelWithPrompt prompt: String, defaultText: String?,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (String?) -> Void) {
        ask(frame, prompt, prompt: defaultText ?? "", answer: completionHandler)
    }
    #if os(macOS)
    func webView(_ webView: WKWebView, runOpenPanelWith parameters: WKOpenPanelParameters,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping ([URL]?) -> Void) {
        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = parameters.allowsMultipleSelection
        panel.canChooseDirectories = parameters.allowsDirectories
        panel.begin { response in completionHandler(response == .OK ? panel.urls : nil) }
    }
    #endif
}

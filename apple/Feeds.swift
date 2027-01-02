import SwiftUI
import UniformTypeIdentifiers
import UserNotifications
import WebKit

// These bridge objects cross queues with single ownership. Fetch hands
// each request back only after parsing. All mutations and renders run on
// the service queue. The only live UI query, follows(), takes the store lock.
extension SummitFeedRequest: @unchecked Sendable {}
extension SummitFeeds: @unchecked Sendable {}
extension SummitFeedPage: @unchecked Sendable {}

struct FeedOffer: Identifiable {
    let id: String
    let title: String
}

extension Tab {
    var allowsFeeds: Bool { !hidden && !temporary && browser?.core.feeds != nil }

    func discoverFeeds(_ web: WKWebView) {
        guard allowsFeeds, !reader, let url = web.url, url.isWeb,
              !SummitCore.isSyncAuthorization(url.absoluteString) else { return }
        let stamp = document
        let world = WKContentWorld.world(name: "works.airos.summit.feeds")
        web.evaluateJavaScript(SummitFeeds.probe(), in: nil, in: world) { [weak self, weak web] result in
            guard let self, let web, self.existingView === web, self.document == stamp,
                  web.url == url, self.allowsFeeds, !self.reader,
                  let data = try? result.get() as? [String: Any] else { return }
            let links = data["feeds"] as? [[String: String]] ?? []
            self.feedOffers = links.compactMap {
                guard let link = $0["url"], SummitFeedRequest.preview(link) != nil else { return nil }
                let title = $0["title"] ?? ""
                return FeedOffer(id: link, title: title.isEmpty ? link : title)
            }
            // Probe a displayed XML tree once. Leave ordinary XML and the
            // raw source alone, even after navigating back to this address.
            if data["xml"] as? Bool == true, !self.postPage, self.browser?.active === self,
               self.browser?.core.refreshFeeds == true,
               self.probedFeeds.insert(url.absoluteString).inserted,
               let request = SummitFeedRequest.preview(url.absoluteString) {
                self.browser?.profile.reader.fetch(request) { [weak self, weak web] in
                    guard let self, let web, request.parsed, self.existingView === web,
                          self.document == stamp, web.url == url, self.browser?.active === self,
                          self.browser?.feedSheet == nil else { return }
                    self.browser?.showFeeds(preview: request)
                }
            }
        }
    }
}

extension Browser {
    func showFeeds(preview: SummitFeedRequest? = nil) {
        guard active.allowsFeeds, let feeds = core.feeds else { return }
        if preview != nil && !core.refreshFeeds {
            notice = "Feed connections are off in Settings → Privacy."
            return
        }
        feedSheet = FeedSheet(browser: self, store: feeds, preview: preview)
    }
}

struct FeedButton: View {
    @ObservedObject var tab: Tab
    private func show(_ offer: FeedOffer) {
        guard let request = SummitFeedRequest.preview(offer.id), tab.browser?.active === tab else { return }
        tab.browser?.showFeeds(preview: request)
    }
    private func follows(_ offer: FeedOffer) -> Bool {
        tab.browser?.core.feeds?.follows(offer.id) == true
    }
    var body: some View {
        if tab.allowsFeeds, let first = tab.feedOffers.first {
            if tab.feedOffers.count == 1 {
                Button { show(first) } label: { Image(systemName: "dot.radiowaves.left.and.right") }
                    .help(follows(first) ? "You follow this feed" : "Preview feed")
                    .accessibilityLabel("Preview feed")
            } else {
                Menu {
                    ForEach(tab.feedOffers) { offer in
                        Button { show(offer) } label: {
                            if follows(offer) { Label(offer.title, systemImage: "checkmark") }
                            else { Text(offer.title) }
                        }
                    }
                } label: { Image(systemName: "dot.radiowaves.left.and.right") }
                    .menuStyle(.borderlessButton).fixedSize().accessibilityLabel("Page feeds")
            }
        }
    }
}

// Network work is bounded independently of disk work. All compound
// mutations and page renders share the same serial queue across windows.
@MainActor
final class FeedService: NSObject, UNUserNotificationCenterDelegate {
    private unowned let profile: BrowserProfile
    let queue = DispatchQueue(label: "works.airos.summit.feeds")
    private let downloads = OperationQueue()
    private var timer: Task<Void, Never>?

    init(profile: BrowserProfile) {
        self.profile = profile
        super.init()
        downloads.maxConcurrentOperationCount = 4
        downloads.qualityOfService = .utility
    }

    func start() {
        guard timer == nil, profile.core.feeds != nil, !profile.isolated else { return }
        UNUserNotificationCenter.current().delegate = self
        timer = Task { [weak self] in
            try? await Task.sleep(for: .seconds(15))
            while let self, !Task.isCancelled {
                if self.profile.core.refreshFeeds, self.profile.browsers.contains(where: { $0.active?.allowsFeeds == true }) {
                    self.refresh(dueOnly: true)
                }
                try? await Task.sleep(for: .seconds(60))
            }
        }
    }

    func connectionsChanged() {
        if profile.core.refreshFeeds {
            if !profile.isolated { refresh(dueOnly: true) }
        } else {
            downloads.cancelAllOperations()
            for browser in profile.browsers where browser.feedSheet?.previewing == true { browser.feedSheet = nil }
        }
        for browser in profile.browsers { browser.objectWillChange.send() }
    }

    func fetch(_ request: SummitFeedRequest, then: @escaping @MainActor () -> Void) {
        guard profile.core.refreshFeeds else { return }
        downloads.addOperation {
            request.fetch()
            DispatchQueue.main.async { then() }
        }
    }

    func refresh(_ identifier: String = "", dueOnly: Bool = false, sender: FeedSheet? = nil) {
        guard let store = profile.core.feeds else { return }
        guard profile.core.refreshFeeds else {
            sender?.status = "Feed refreshes are off in Settings → Privacy."
            return
        }
        let work = queue
        work.async {
            let requests = store.requests(identifier, dueOnly: dueOnly)
            DispatchQueue.main.async {
                sender?.status = requests.isEmpty ? "No feeds waiting for refresh." : "Refreshing feeds…"
                for request in requests {
                    self.fetch(request) {
                        work.async {
                            guard let result = store.finish(request) else { return }
                            DispatchQueue.main.async { self.report(result, sender: sender) }
                        }
                    }
                }
            }
        }
    }

    private func report(_ result: [String: String], sender: FeedSheet?) {
        let count = Int(result["count"] ?? "") ?? 0
        let error = result["error"] ?? ""
        sender?.status = error.isEmpty ? (result["unchanged"] == "1" ? "Feed unchanged." : "Feed updated.") : error
        if count > 0 {
            for browser in profile.browsers { browser.feedSheet?.newPosts(count) }
        }
        guard result["notify"] == "1", !profile.isolated, let key = result["id"] else { return }
        let content = UNMutableNotificationContent()
        content.title = result["title"] ?? "Summit"
        content.body = count > 1 ? "\(count) new posts" : result["latest"] ?? ""
        let notice = UNNotificationRequest(identifier: "feed." + key, content: content, trigger: nil)
        UNUserNotificationCenter.current().add(notice, withCompletionHandler: nil)
    }

    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
        willPresent notification: UNNotification) async -> UNNotificationPresentationOptions { [.banner] }

    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
        didReceive response: UNNotificationResponse) async {
        await MainActor.run {
            self.profile.browsers.first(where: { $0.active?.allowsFeeds == true })?.showFeeds()
        }
    }
}

@MainActor
final class FeedSheet: NSObject, ObservableObject, Identifiable, WKNavigationDelegate {
    weak var browser: Browser?
    private let store: SummitFeeds
    private let service: FeedService
    private let page: SummitFeedPage
    let web: WKWebView
    @Published var status = ""
    @Published var removal: [String: String]?
    @Published var importing = false
    @Published var exporting = false
    var export: OPMLFile?
    private var arrivals = 0
    private(set) var previewing: Bool
    private var current: Bool { browser?.feedSheet === self && browser?.active?.allowsFeeds == true }

    init(browser: Browser, store: SummitFeeds, preview: SummitFeedRequest?) {
        self.browser = browser
        self.store = store
        service = browser.profile.reader
        page = SummitFeedPage(feeds: store, preview: preview)
        previewing = preview != nil
        let config = WKWebViewConfiguration()
        config.websiteDataStore = .nonPersistent()
        #if os(iOS)
        config.allowsInlineMediaPlayback = true
        #endif
        config.userContentController.addUserScript(WKUserScript(source: Self.layout,
            injectionTime: .atDocumentEnd, forMainFrameOnly: true, in: .defaultClient))
        web = WKWebView(frame: .zero, configuration: config)
        super.init()
        browser.configureRules(web)
        web.navigationDelegate = self
        if let preview, !preview.parsed {
            status = "Fetching the feed…"
            service.fetch(preview) { [weak self] in self?.render() }
        } else { render() }
    }

    private func render(_ message: String = "") {
        arrivals = 0
        let page = self.page
        service.queue.async { [weak self] in
            let html = page.render()
            DispatchQueue.main.async {
                guard let self, self.current else { return }
                self.status = message
                self.web.loadHTMLString(html, baseURL: nil)
            }
        }
    }

    func newPosts(_ count: Int) {
        guard current, !previewing else { return }
        arrivals += count
        web.evaluateJavaScript("window.summitFeedsNew?.(\(arrivals))", completionHandler: nil)
    }

    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction,
                 decisionHandler decide: @escaping (WKNavigationActionPolicy) -> Void) {
        guard webView === web, current, let url = action.request.url else { decide(.cancel); return }
        // Only our locally rendered document lives in this view. External
        // links leave the sheet and never receive its action capability.
        if url.absoluteString == "about:blank", action.navigationType == .other {
            decide(.allow)
            return
        }
        decide(.cancel)
        guard removal == nil, action.sourceFrame.isMainFrame else { return }
        if url.scheme == "summit-feeds", action.targetFrame?.isMainFrame == true {
            let page = self.page
            service.queue.async { [weak self] in
                guard let result = page.performLink(url.absoluteString) else { return }
                DispatchQueue.main.async { self?.apply(result) }
            }
        } else if url.isWeb, action.navigationType == .linkActivated || action.navigationType == .other {
            open(url.absoluteString)
        }
    }

    private func open(_ address: String) {
        guard let browser, current, SummitFeedRequest.preview(address) != nil else { return }
        browser.feedSheet = nil
        browser.active.open(address)
    }

    private func apply(_ result: [String: String]) {
        guard current, let browser else { return }
        switch result["action"] {
        case "view", "read-all": previewing = false; render()
        case "follow", "settings":
            previewing = false
            if result["notify"] == "1", !browser.isolatedProfile {
                UNUserNotificationCenter.current().requestAuthorization(options: [.alert]) { [weak self] granted, _ in
                    if !granted { DispatchQueue.main.async { self?.status = "Notifications are off in System Settings." } }
                }
            }
            render(result["action"] == "follow" ? "Following feed." : "Settings saved.")
        case "save":
            if let address = result["url"] {
                let page = SummitPage(address: address, title: result["title"] ?? "")
                status = browser.core.readLater(page) == nil ? "Couldn’t save this post." : "Saved to Reading List."
                browser.objectWillChange.send()
            }
        case "refresh": service.refresh(result["id"] ?? "", sender: self)
        case "raw":
            if let url = result["url"] {
                browser.active.probedFeeds.insert(url)
                open(url)
            }
        case "unfollow": removal = result
        case "import": importing = true
        case "export":
            let store = self.store
            service.queue.async {
                let file = OPMLFile(data: store.exportList())
                DispatchQueue.main.async { self.export = file; self.exporting = true }
            }
        case "error": status = result["message"] ?? ""
        default: break
        }
    }

    func unfollow(_ id: String) {
        guard current, removal?["id"] == id else { return }
        removal = nil
        let page = self.page
        service.queue.async {
            let success = page.unfollow(id)
            DispatchQueue.main.async {
                if success { self.previewing = false; self.render("Stopped following feed.") }
                else { self.status = "Couldn’t remove this feed." }
            }
        }
    }

    func importList(_ url: URL) {
        guard current else { return }
        let store = self.store
        service.queue.async {
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            do {
                let file = try FileHandle(forReadingFrom: url)
                defer { try? file.close() }
                let data = try file.read(upToCount: 8 * 1024 * 1024 + 1) ?? Data()
                let count = store.importList(data)
                DispatchQueue.main.async {
                    if count < 0 { self.status = "Choose an OPML file with feeds, up to 8 MB." }
                    else {
                        self.render("Imported \(count) feeds.")
                        if count > 0 { self.service.refresh(dueOnly: true) }
                    }
                }
            } catch { DispatchQueue.main.async { self.status = error.localizedDescription } }
        }
    }

    // The shared page uses three columns on desktop. At phone widths
    // keep the same DOM (including any playing media) and switch panes.
    private static let layout = """
    (() => {
      const meta = document.createElement('meta');
      meta.name = 'viewport'; meta.content = 'width=device-width,initial-scale=1';
      document.head.append(meta);
      const style = document.createElement('style');
      style.textContent = `
        body {overflow-wrap:anywhere} header {flex-wrap:wrap}
        header h1 {display:none} header form {max-width:100%}
        header input[type=search] {max-width:100%}
        .follow input, .follow select, #reader img {max-width:100%}
        label,.button {display:inline-flex;align-items:center;gap:5px;justify-content:center}
        input[type=checkbox] {margin:0}
        #panes,#actions {display:none}
        @media(max-width:930px) {
          body:has(#reader) {display:flex;flex-direction:column}
          header {flex:none;max-height:50vh;overflow:auto;padding:10px 12px}
          header form {flex:1;min-width:0}
          header input[type=search] {width:100%}
          #actions {display:inline-flex}
          #new {order:1;width:100%}
          header>a {order:2;flex:auto}
          header:not(.expanded)>a {display:none}
          .follow input:not([type=checkbox]),.settings input[name=folder] {width:100%}
          .follow select,.settings select {flex:auto}
          .follow label,.settings label {min-height:36px}
          #panes {display:flex;gap:6px;padding:8px 12px}
          #panes button {flex:1;min-height:36px}
          #panes [aria-pressed=true] {background:#24634f;color:white}
          body>nav,body>#list,body>#reader {flex:1;min-height:0}
          body:not([data-pane="Feeds"])>nav,body:not([data-pane="Posts"])>#list,
          body:not([data-pane="Reader"])>#reader {display:none}
          main {padding:18px} #reader {padding:16px}
          input:not([type=checkbox]),select,.button,button,nav a {font-size:16px;min-height:38px}
          input[type=checkbox] {width:17px;height:17px}
          select {appearance:auto}
          .post {min-height:52px}
        }`;
      document.head.append(style);
      const list = document.querySelector('#posts');
      if (!list) return;
      const header = document.querySelector('header');
      const more = document.createElement('button');
      more.textContent = 'Actions';
      more.id = 'actions';
      more.className = 'button';
      function expand(on) {
        header.classList.toggle('expanded', on);
        more.setAttribute('aria-expanded', on);
      }
      expand(false);
      more.addEventListener('click', () => expand(!header.classList.contains('expanded')));
      header.addEventListener('click', e => { if (e.target.closest('a')) expand(false) });
      header.append(more);
      const bar = document.createElement('div');
      bar.id = 'panes';
      header.after(bar);
      function select(title) {
        document.body.dataset.pane = title;
        for (const button of bar.children) button.setAttribute('aria-pressed', button.textContent === title);
      }
      for (const title of ['Feeds','Posts','Reader']) {
        const button = document.createElement('button');
        button.textContent = title; button.addEventListener('click', () => select(title)); bar.append(button);
      }
      select('Posts');
      list.addEventListener('click', e => { if (e.target.closest('.post')) select('Reader') });
    })()
    """
}

struct OPMLFile: FileDocument {
    static let type = UTType(filenameExtension: "opml") ?? .xml
    static var readableContentTypes: [UTType] { [type, .xml] }
    let data: Data
    init(data: Data) { self.data = data }
    init(configuration: ReadConfiguration) throws {
        guard let data = configuration.file.regularFileContents else { throw CocoaError(.fileReadCorruptFile) }
        self.data = data
    }
    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper { FileWrapper(regularFileWithContents: data) }
}

#if os(macOS)
private struct FeedSurface: NSViewRepresentable {
    let web: WKWebView
    func makeNSView(context: Context) -> WKWebView { web }
    func updateNSView(_ view: WKWebView, context: Context) {}
}
#else
private struct FeedSurface: UIViewRepresentable {
    let web: WKWebView
    func makeUIView(context: Context) -> WKWebView { web }
    func updateUIView(_ view: WKWebView, context: Context) {}
}
#endif

struct FeedReader: View {
    @ObservedObject var sheet: FeedSheet
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        VStack(spacing: 0) {
            HStack {
                Label(sheet.previewing ? "Feed Preview" : "Feeds", systemImage: "dot.radiowaves.left.and.right").font(.headline)
                Spacer()
                Button("Done") { dismiss() }.keyboardShortcut(.cancelAction)
            }.padding()
            if !sheet.status.isEmpty { Text(sheet.status).font(.callout).padding(.bottom, 8) }
            Divider()
            FeedSurface(web: sheet.web)
        }
        #if os(macOS)
        .frame(width: min(1100, (NSScreen.main?.visibleFrame.width ?? 1200) - 80),
               height: min(720, (NSScreen.main?.visibleFrame.height ?? 900) - 120))
        #endif
        .disabled(sheet.removal != nil)
        .accessibilityHidden(sheet.removal != nil)
        .overlay {
            // Keep confirmation in the reader. A second AppKit sheet can
            // still be animating when the user closes the reader.
            if let item = sheet.removal {
                ZStack {
                    Color.black.opacity(0.24)
                    VStack(alignment: .leading, spacing: 14) {
                        Text("Unfollow \(item["title"] ?? "feed")?").font(.headline).lineLimit(3)
                        Text("This also removes \(item["count"] ?? "0") saved posts from Feeds.")
                        HStack {
                            Spacer()
                            Button("Cancel") { sheet.removal = nil }.keyboardShortcut(.cancelAction)
                            Button("Unfollow", role: .destructive) { sheet.unfollow(item["id"] ?? "") }
                        }.buttonStyle(.bordered)
                    }
                    .padding(22).frame(maxWidth: 360)
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 16))
                    .padding()
                    .accessibilityAddTraits(.isModal)
                }
            }
        }
        .fileImporter(isPresented: $sheet.importing, allowedContentTypes: OPMLFile.readableContentTypes) { result in
            do { sheet.importList(try result.get()) } catch { sheet.status = error.localizedDescription }
        }
        .fileExporter(isPresented: $sheet.exporting, document: sheet.export, contentType: OPMLFile.type,
                      defaultFilename: "Summit Feeds.opml") { result in
            if case .failure(let error) = result { sheet.status = error.localizedDescription }
        }
    }
}

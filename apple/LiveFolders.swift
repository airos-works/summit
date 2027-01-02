import SwiftUI
import WebKit

// This is a browser request for a user-created folder. Neither arbitrary
// page URLs nor redirects are targets. Only the selected regular store
// participates, with the system performing cookie matching for this URL.
private final class LiveResponse: NSObject, URLSessionTaskDelegate {
    static let limit = 2 * 1024 * 1024

    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest) async -> URLRequest? { nil }

    func urlSession(_ session: URLSession, task: URLSessionTask, didReceive challenge: URLAuthenticationChallenge)
        async -> (URLSession.AuthChallengeDisposition, URLCredential?) {
        if challenge.protectionSpace.authenticationMethod == NSURLAuthenticationMethodServerTrust {
            return (.performDefaultHandling, nil)
        }
        return (.cancelAuthenticationChallenge, nil)
    }

    static func read(_ request: URLRequest, configuration: URLSessionConfiguration) async -> (Int, Data) {
        configuration.timeoutIntervalForResource = 30
        configuration.urlCache = nil
        configuration.urlCredentialStorage = nil
        configuration.httpCookieAcceptPolicy = .never
        let session = URLSession(configuration: configuration, delegate: LiveResponse(), delegateQueue: nil)
        defer { session.invalidateAndCancel() }
        do {
            let (bytes, response) = try await session.bytes(for: request)
            guard let http = response as? HTTPURLResponse, http.url == request.url else { return (0, Data()) }
            guard http.statusCode == 200 else { return (http.statusCode, Data()) }
            guard http.expectedContentLength <= limit else { return (0, Data()) }
            var data = Data()
            for try await byte in bytes {
                guard data.count < limit, !Task.isCancelled else { return (0, Data()) }
                data.append(byte)
            }
            return (200, data)
        } catch { return (0, Data()) }
    }
}

// Each result is a new snapshot. Parsing never mutates the list in a window.
extension SummitLiveList: @unchecked Sendable {}

@MainActor
final class LiveFolders: ObservableObject {
    private unowned let profile: BrowserProfile
    private struct Key: Hashable {
        let id: String
        let container: UInt32
    }
    private var results: [Key: SummitLiveList] = [:]
    private var pending: [Key: Task<Void, Never>] = [:]
    private var clearing = false

    init(profile: BrowserProfile) { self.profile = profile }

    func list(_ folder: SummitLiveFolder, in container: UInt32) -> SummitLiveList {
        let key = Key(id: folder.identifier, container: container)
        if let existing = results[key], existing.folder.sameListing(folder) { return existing }
        return SummitLiveList(folder: folder)
    }

    func busy(_ folder: SummitLiveFolder, in container: UInt32) -> Bool {
        pending[Key(id: folder.identifier, container: container)] != nil
    }

    func changed() {
        let folders = profile.core.liveFolders
        for (key, list) in results {
            guard let current = folders.first(where: { $0.sameListing(list.folder) }) else {
                results[key] = nil
                pending.removeValue(forKey: key)?.cancel()
                continue
            }
            if !profile.core.refreshLiveFolders || current.collapsed {
                pending.removeValue(forKey: key)?.cancel()
            }
        }
        objectWillChange.send()
        for browser in profile.browsers { browser.objectWillChange.send() }
    }

    func clearSiteData(_ started: Bool) {
        clearing = started
        if started {
            pending.values.forEach { $0.cancel() }
            pending.removeAll()
            results.removeAll()
        }
        objectWillChange.send()
    }

    private func enabled(_ folder: SummitLiveFolder, in browser: Browser, container: UInt32, manual: Bool) -> Bool {
        guard !clearing, browser.canShowLiveFolders, browser.active.container == container,
              profile.core.refreshLiveFolders, folder.matchesSpace(browser.active.space),
              let current = profile.core.liveFolders.first(where: { $0.sameListing(folder) }),
              manual || !current.collapsed else { return false }
        #if os(macOS)
        guard browser.panel == .tabs || (browser.showSide && !browser.core.verticalTabsCollapsed),
              let window = browser.nativeWindow, window.isVisible, !window.isMiniaturized, !NSApp.isHidden else { return false }
        #else
        guard UIApplication.shared.applicationState == .active else { return false }
        #endif
        return true
    }

    @discardableResult
    func refresh(_ folder: SummitLiveFolder, in browser: Browser, manual: Bool = false) -> Bool {
        guard let url = URL(string: folder.requestAddress), url.scheme == "https",
              let host = url.host, !host.isEmpty, url.user == nil, url.password == nil else { return false }
        let container = browser.active.container
        let key = Key(id: folder.identifier, container: container)
        let before = list(folder, in: container)
        guard enabled(folder, in: browser, container: container, manual: manual), pending[key] == nil,
              before.due(Int64(Date().timeIntervalSince1970), visible: true, manual: manual) else { return false }
        // The automated run can only reach its own loopback fixture.
        // An interactive fresh profile has its own empty, temporary store.
        let target: URL
        #if DEBUG
        if CommandLine.arguments.contains("--summit-smoke") {
            guard profile.isolated, let port = testPort,
                  let fixture = URL(string: "http://127.0.0.1:\(port)/live/\(folder.gitLab ? "gitlab" : "github")") else { return false }
            target = fixture
        } else { target = url }
        #else
        target = url
        #endif
        results[key] = before
        pending[key] = Task { [weak browser] in
            defer {
                if !Task.isCancelled {
                    self.pending[key] = nil
                    self.objectWillChange.send()
                }
            }
            guard let browser, !Task.isCancelled else { return }
            var request = URLRequest(url: target, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 30)
            request.setValue("application/json", forHTTPHeaderField: "Accept")
            let config = URLSessionConfiguration.ephemeral
            let store = profile.store(hidden: false, container: container).httpCookieStore
            let cookies: [HTTPCookie]
            #if compiler(>=6.4)
            if #available(macOS 27, iOS 27, *) {
                cookies = await store.cookies(for: target)
            } else {
                cookies = await Self.firstPartyCookies(store, host: target.host ?? host)
            }
            #else
            cookies = await Self.firstPartyCookies(store, host: target.host ?? host)
            #endif
            config.httpCookieStorage?.setCookies(cookies, for: target, mainDocumentURL: target)
            guard !Task.isCancelled, enabled(folder, in: browser, container: container, manual: manual) else { return }
            let response = await LiveResponse.read(request, configuration: config)
            guard !Task.isCancelled else { return }
            let next = await Task.detached(priority: .utility) {
                before.reading(response.0, data: response.1, at: Int64(Date().timeIntervalSince1970))
            }.value
            guard !Task.isCancelled, results[key] === before, profile.core.refreshLiveFolders,
                  profile.core.liveFolders.contains(where: { $0.sameListing(folder) }) else { return }
            results[key] = next
        }
        objectWillChange.send()
        return true
    }

    // Older SDKs have no per-URL selector. Restrict to the exact host
    // before Foundation applies path, expiry and secure transport rules.
    private static func firstPartyCookies(_ store: WKHTTPCookieStore, host: String) async -> [HTTPCookie] {
        await store.allCookies().filter {
            let domain = $0.domain.lowercased()
            return domain == host || domain == "." + host
        }
    }

    #if DEBUG
    var testPort: UInt16?

    func checkLimits(port: UInt16) async -> Bool {
        guard profile.isolated else { return false }
        for (path, expected) in [("redirect", 302), ("large", 0)] {
            guard let address = URL(string: "http://127.0.0.1:\(port)/live/\(path)") else { return false }
            let (status, data) = await LiveResponse.read(URLRequest(url: address), configuration: .ephemeral)
            if status != expected || !data.isEmpty { return false }
        }
        return true
    }
    #endif
}

struct LiveFolderDraft: Identifiable {
    let id = UUID()
    let original: SummitLiveFolder?
    let space: String
}

extension Browser {
    var canShowLiveFolders: Bool {
        showsSpaces && !active.hidden && !active.temporary && core.canEditLiveFolders
    }

    func editLiveFolder(_ folder: SummitLiveFolder? = nil) {
        guard canShowLiveFolders else { return }
        liveDraft = LiveFolderDraft(original: folder, space: active.space.isEmpty ? "home" : active.space)
    }

    func saveLiveFolder(_ folder: SummitLiveFolder, replacing original: SummitLiveFolder?) -> String {
        guard canShowLiveFolders, folder.matchesSpace(active.space) else { return "Return to the original space to save this folder." }
        let error = core.saveLiveFolder(folder, replacing: original)
        guard error.isEmpty else { return error }
        if original == nil {
            #if os(macOS)
            verticalTabs = true
            changeSidebar(collapsed: false)
            #else
            if UIDevice.current.userInterfaceIdiom == .pad {
                verticalTabs = true
                changeSidebar(collapsed: false)
            }
            #endif
        }
        profile.liveFolders.changed()
        return ""
    }

    func openLiveItem(_ address: String, from folder: SummitLiveFolder, container: UInt32) {
        guard canShowLiveFolders, active.container == container,
              let current = core.liveFolders.first(where: { $0.sameListing(folder) }),
              current.matchesSpace(active.space), let url = URL(string: address), url.scheme == "https",
              current.pageAddress == address || profile.liveFolders.list(current, in: container).items.contains(where: { $0.address == address })
        else { return }
        panel = nil
        guard !goToOpenTab(url, container: container) else { return }
        let opener = active!
        let tab = newTab(container: container, after: core.newTabsNextToCurrent ? opener : nil)
        layout.opened(tab.number, from: opener.number)
        tab.open(address)
    }
}

struct LiveFolderSheet: ViewModifier {
    @ObservedObject var browser: Browser
    var inTabs = false

    func body(content: Content) -> some View {
        content.sheet(item: Binding(get: {
            (browser.panel == .tabs) == inTabs ? browser.liveDraft : nil
        }, set: { draft in
            if (browser.panel == .tabs) == inTabs { browser.liveDraft = draft }
        })) { draft in
            LiveFolderEditor(browser: browser, draft: draft)
        }
    }
}

private struct LiveFolderEditor: View {
    @ObservedObject var browser: Browser
    let draft: LiveFolderDraft
    @State private var name: String
    @State private var gitLab: Bool
    @State private var server: String
    @State private var issues: Bool
    @State private var filter: SummitLiveFilter
    @State private var query: String
    @State private var onlyHere: Bool
    @State private var failure = ""
    @Environment(\.dismiss) private var dismiss

    init(browser: Browser, draft: LiveFolderDraft) {
        self.browser = browser
        self.draft = draft
        let source = draft.original
        _name = State(initialValue: source?.name ?? "")
        _gitLab = State(initialValue: source?.gitLab ?? false)
        _server = State(initialValue: source?.host ?? "")
        _issues = State(initialValue: source?.issues ?? false)
        _filter = State(initialValue: source?.filter ?? .mine)
        _query = State(initialValue: source?.query ?? "")
        _onlyHere = State(initialValue: source?.space.isEmpty == false)
    }

    private var folder: SummitLiveFolder {
        SummitLiveFolder(original: draft.original, name: name, gitLab: gitLab, host: server,
                         issues: issues, filter: filter, query: query, space: onlyHere ? draft.space : "")
    }

    var body: some View {
        let candidate = folder
        NavigationStack {
            Form {
                Section {
                    Picker("Site", selection: $gitLab) {
                        Text("GitHub").tag(false)
                        Text("GitLab").tag(true)
                    }.pickerStyle(.segmented)
                    if gitLab {
                        TextField("Server", text: $server, prompt: Text("gitlab.com"))
                            .autocorrectionDisabled()
                            #if os(iOS)
                            .textInputAutocapitalization(.never).keyboardType(.URL)
                            #endif
                    }
                    Picker("Show", selection: $issues) {
                        Text(gitLab ? "Merge Requests" : "Pull Requests").tag(false)
                        Text("Issues").tag(true)
                    }.onChange(of: issues) { _, value in
                        if value && filter == .reviews { filter = .assigned }
                    }
                    Picker("List", selection: $filter) {
                        Text("Mine").tag(SummitLiveFilter.mine)
                        if !issues { Text("Reviews for Me").tag(SummitLiveFilter.reviews) }
                        Text("Assigned to Me").tag(SummitLiveFilter.assigned)
                        Text(gitLab ? "Project" : "Search").tag(SummitLiveFilter.query)
                    }
                    if filter == .query {
                        TextField(gitLab ? "Project" : "Search", text: $query,
                                  prompt: Text(gitLab ? "group/project" : "repo:owner/name label:bug"))
                            .autocorrectionDisabled()
                            #if os(iOS)
                            .textInputAutocapitalization(.never)
                            #endif
                    }
                }
                Section {
                    TextField("Folder Name", text: $name, prompt: Text(candidate.title))
                    Toggle("Only in This Space", isOn: $onlyHere)
                } footer: {
                    if !browser.core.refreshLiveFolders {
                        Text("Live folder updates are off in Settings → Privacy.")
                    } else {
                        Text("Summit checks this list every five minutes while visible, using your sign-in on this site in the current container. Results stay in memory.")
                    }
                }
                if !candidate.problem.isEmpty || !failure.isEmpty {
                    Text(candidate.problem.isEmpty ? failure : candidate.problem).foregroundStyle(.red)
                }
            }
            .formStyle(.grouped)
            .navigationTitle(draft.original == nil ? "New Live Folder" : "Edit Live Folder")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button(draft.original == nil ? "Add" : "Save") {
                        failure = browser.saveLiveFolder(candidate, replacing: draft.original)
                        if failure.isEmpty { dismiss() }
                    }.disabled(!candidate.problem.isEmpty)
                }
            }
        }
        #if os(macOS)
        .frame(width: 460, height: filter == .query || gitLab ? 420 : 370)
        #endif
    }
}

struct LiveFolderRows: View {
    @ObservedObject var browser: Browser
    @ObservedObject var service: LiveFolders
    var narrow = false
    @Environment(\.scenePhase) private var phase
    @State private var removing: SummitLiveFolder?
    @State private var waitForRefresh: String?

    private var folders: [SummitLiveFolder] {
        guard browser.canShowLiveFolders else { return [] }
        return browser.core.liveFolders.filter { $0.matchesSpace(browser.active.space) }
    }

    var body: some View {
        let visible = folders
        let container = browser.active.container
        let expanded = visible.filter { !$0.collapsed }
        let watch = expanded.map { $0.identifier + $0.space + $0.requestAddress } +
            [String(container), String(browser.core.refreshLiveFolders), String(phase == .active)]
        VStack(alignment: .leading, spacing: 5) {
            ForEach(visible, id: \.identifier) { folder in
                group(folder, container: container)
            }
        }
        .task(id: watch) {
            guard !expanded.isEmpty, phase != .background, browser.core.refreshLiveFolders else { return }
            while !Task.isCancelled {
                for folder in expanded { service.refresh(folder, in: browser) }
                try? await Task.sleep(for: .seconds(30))
            }
        }
        .confirmationDialog("Remove “\(removing?.title ?? "")” from Live Folders?",
            isPresented: Binding(get: { removing != nil }, set: { if !$0 { removing = nil } }),
            titleVisibility: .visible, presenting: removing) { folder in
            Button("Remove Folder", role: .destructive) {
                if browser.canShowLiveFolders, browser.core.removeLiveFolder(folder) { service.changed() }
            }
        } message: { _ in Text("Open tabs and items on the site will stay as they are.") }
    }

    private func menu(_ folder: SummitLiveFolder, container: UInt32) -> some View {
        Group {
            Button("Refresh", systemImage: "arrow.clockwise") {
                waitForRefresh = service.refresh(folder, in: browser, manual: true) ? nil : folder.identifier
            }.disabled(!browser.core.refreshLiveFolders || service.busy(folder, in: container))
            Button("Open List on Site", systemImage: "safari") {
                browser.openLiveItem(folder.pageAddress, from: folder, container: container)
            }
            Button("Edit Live Folder…", systemImage: "pencil") { browser.editLiveFolder(folder) }
            Button("New Live Folder…", systemImage: "folder.badge.plus") { browser.editLiveFolder() }
            Button("Remove Folder…", systemImage: "trash", role: .destructive) { removing = folder }
        }
    }

    @ViewBuilder private func group(_ folder: SummitLiveFolder, container: UInt32) -> some View {
        let list = service.list(folder, in: container)
        let busy = service.busy(folder, in: container)
        let message = browser.core.refreshLiveFolders ? list.message : "Updates are off in Settings → Privacy."
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 4) {
                Button {
                    waitForRefresh = nil
                    if browser.core.collapseLiveFolder(folder, collapsed: !folder.collapsed) { service.changed() }
                } label: {
                    HStack(spacing: 5) {
                        Image(systemName: folder.collapsed ? "chevron.forward" : "chevron.down").font(.caption)
                        if !narrow { Image(systemName: "folder").foregroundStyle(.secondary) }
                        Text(folder.title).lineLimit(narrow ? 2 : 1).fontWeight(.medium)
                            .multilineTextAlignment(.leading).fixedSize(horizontal: false, vertical: true)
                        Spacer(minLength: 0)
                        if busy { ProgressView().controlSize(.small) }
                        else if !narrow && !list.items.isEmpty { Text(String(list.items.count)).font(.caption).foregroundStyle(.secondary) }
                    }.contentShape(Rectangle())
                }.help(folder.title)
                .accessibilityValue(folder.collapsed ? "Collapsed" : "Expanded")
                Menu { menu(folder, container: container) } label: {
                    Image(systemName: "ellipsis.circle")
                }
                .menuIndicator(.hidden).fixedSize().accessibilityLabel("Actions for \(folder.title)")
            }
            .frame(minHeight: 30)
            .contextMenu { menu(folder, container: container) }
            if waitForRefresh == folder.identifier {
                Text("Wait ten seconds between refreshes.").font(.caption).foregroundStyle(.secondary)
                    .task {
                        try? await Task.sleep(for: .seconds(10))
                        if !Task.isCancelled { waitForRefresh = nil }
                    }
            }
            if !folder.collapsed {
                if !message.isEmpty { note(message, folder, container) }
                ForEach(list.items, id: \.address) { item in
                    entry(item, folder, container)
                }
                if list.more > 0 { note("\(list.more) more on the site", folder, container) }
            }
        }
        .buttonStyle(.plain)
    }

    private func note(_ title: String, _ folder: SummitLiveFolder, _ container: UInt32) -> some View {
        Button(title) { browser.openLiveItem(folder.pageAddress, from: folder, container: container) }
            .font(.callout).multilineTextAlignment(.leading).foregroundStyle(.secondary)
            .padding(.leading, 16).fixedSize(horizontal: false, vertical: true)
    }

    private func entry(_ item: SummitLiveItem, _ folder: SummitLiveFolder, _ container: UInt32) -> some View {
        let count = item.comments == 0 ? "" : " · \(item.comments) " + (item.comments == 1 ? "comment" : "comments")
        let detail = item.state + " · " + item.place + count
        let author = item.author.isEmpty ? "" : " · " + item.author
        let selected = browser.active.address == item.address
        return Button {
            browser.openLiveItem(item.address, from: folder, container: container)
        } label: {
            VStack(alignment: .leading, spacing: 2) {
                Text(item.title).lineLimit(1)
                Text(detail).lineLimit(1).font(.caption).foregroundStyle(.secondary)
            }
            .frame(maxWidth: .infinity, minHeight: 36, alignment: .leading)
            .padding(.leading, 16).padding(.vertical, 2)
            .background(selected ? Color.accentColor.opacity(0.16) : .clear, in: RoundedRectangle(cornerRadius: 6))
            .contentShape(Rectangle())
        }.help(item.title + "\n" + detail + author)
            .accessibilityLabel(item.title + ", " + detail + author)
    }
}

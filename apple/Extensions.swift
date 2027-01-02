import SwiftUI
import UniformTypeIdentifiers
import WebKit

struct ExtensionPopup: Identifiable {
    let id = UUID()
    let owner: String
    let name: String
    let web: WKWebView
    let close: @MainActor () -> Void
}

@available(macOS 15.4, iOS 18.4, *)
struct ExtensionActions: View {
    @ObservedObject var extensions: Extensions
    let tab: Tab

    var body: some View {
        ForEach(extensions.loaded, id: \.id) { entry in
            if let action = entry.context.action(for: tab) {
                let label = action.badgeText.isEmpty ? entry.name : "\(entry.name) · \(action.badgeText)"
                Button(label, systemImage: "puzzlepiece.extension") {
                    extensions.perform(entry, on: tab)
                }.disabled(!action.isEnabled || extensions.busy)
            }
        }
    }
}

// WKWebExtension takes a folder URL. Keep the approved copy in the shared
// catalog and bind permissions to both its contents and the manifest WebKit
// sees. A changed script must never inherit an earlier grant.
@available(macOS 15.4, iOS 18.4, *)
@MainActor
final class Extensions: NSObject, ObservableObject {
    fileprivate let windows: () -> [Browser]
    private let directory: URL?
    weak var focused: Browser?
    private var startup: Task<Void, Never>?

    init(directory: URL?, testStore: WKWebsiteDataStore? = nil, windows: @escaping () -> [Browser]) {
        self.directory = directory
        self.windows = windows
        if let testStore {
            let configuration = WKWebExtensionController.Configuration.nonPersistent()
            configuration.defaultWebsiteDataStore = testStore
            controller = WKWebExtensionController(configuration: configuration)
        } else { controller = WKWebExtensionController() }
        super.init()
        controller.delegate = self
    }

    func focus(_ browser: Browser?) {
        if focused !== browser { cancelPopupRequest(in: focused) }
        focused = browser
        controller.didFocusWindow(browser)
    }

    @MainActor
    struct Entry {
        let record: SummitExtension
        let digest: String
        let context: WKWebExtensionContext
        var id: String { record.identifier }
        var name: String { context.webExtension.displayName ?? "Extension" }
        var permissions: [String] { context.webExtension.requestedPermissions.map(\.rawValue).sorted() }
        var sites: [String] { context.webExtension.requestedPermissionMatchPatterns.map { $0.string }.sorted() }
    }

    let controller: WKWebExtensionController
    @Published private(set) var records: [SummitExtension] = []
    @Published private(set) var loaded: [Entry] = []
    @Published var pending: Entry?
    @Published var error: String?
    @Published var busy = false

    private weak var requestedTab: Tab?
    private weak var requestedContext: WKWebExtensionContext?

    func cancelPopupRequest(in browser: Browser?) {
        if requestedTab?.browser === browser {
            requestedContext = nil
            requestedTab = nil
        }
    }

    func perform(_ entry: Entry, on tab: Tab) {
        guard !busy, !tab.hidden, let browser = tab.browser, browser.active === tab,
              browser.panel == nil, browser.extensionPopup == nil,
              loaded.contains(where: { $0.context === entry.context }),
              let action = entry.context.action(for: tab), action.isEnabled else { return }
        focus(browser)
        requestedTab = action.presentsPopup ? tab : nil
        requestedContext = action.presentsPopup ? entry.context : nil
        entry.context.performAction(for: tab)
    }

    private func unload(_ entry: Entry) throws {
        for browser in windows() where browser.extensionPopup?.owner == entry.id {
            browser.extensionPopup = nil
        }
        try controller.unload(entry.context)
        loaded.removeAll { $0.id == entry.id }
    }

    private func prepare(_ record: SummitExtension) async throws -> Entry {
        let folder = record.folder
        let digest = try await Task.detached { try SummitExtension.digest(folder) }.value
        if record.blocked || (!record.fingerprint.isEmpty && record.fingerprint != digest) {
            throw CocoaError(.fileReadCorruptFile)
        }
        let item = try await WKWebExtension(resourceBaseURL: folder)
        guard record.source.isEmpty || record.version == item.version else {
            throw CocoaError(.fileReadCorruptFile)
        }
        let context = WKWebExtensionContext(for: item)
        context.uniqueIdentifier = record.identifier
        return Entry(record: record, digest: digest, context: context)
    }

    private func load(_ entry: Entry) throws {
        let context = entry.context
        // The pending context is only loaded by allow(), after rechecking
        // its digest. All other loads must match the grants on disk.
        guard pending?.context === context || entry.record.approved(entry.permissions, sites: entry.sites) else {
            throw CocoaError(.fileReadNoPermission)
        }
        for permission in context.webExtension.requestedPermissions {
            context.setPermissionStatus(.grantedExplicitly, for: permission)
        }
        for pattern in context.webExtension.requestedPermissionMatchPatterns {
            context.setPermissionStatus(.grantedExplicitly, for: pattern)
        }
        try controller.load(context)
        loaded.append(entry)
    }

    func restore() async {
        if let startup { await startup.value; return }
        guard let directory else { return }
        let task = Task {
            busy = true
            defer { busy = false }
            do {
                records = try SummitExtension.installed(directory)
                for record in records where record.enabled {
                    do { try load(await prepare(record)) }
                    catch { self.error = "Could not load \(record.name). " + error.localizedDescription }
                }
            } catch { self.error = error.localizedDescription }
        }
        startup = task
        await task.value
    }

    func reviewStore(_ address: String, replacing: SummitExtension? = nil) async {
        guard !busy, pending == nil else { return }
        guard let directory else { error = "A writable profile is required."; return }
        error = nil
        busy = true
        defer { busy = false }
        do {
            let record = try await Task.detached {
                try SummitExtension.reviewStore(address, root: directory, replacing: replacing)
            }.value
            pending = try await prepare(record)
        } catch { self.error = error.localizedDescription }
    }

    func inspect(_ url: URL) async {
        guard !busy, pending == nil else { return }
        guard let directory else { error = "A writable profile is required."; return }
        error = nil
        busy = true
        defer { busy = false }
        do {
            let record = try await Task.detached {
                let scoped = url.startAccessingSecurityScopedResource()
                defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                return try SummitExtension.stage(url, root: directory)
            }.value
            pending = try await prepare(record)
        } catch { self.error = error.localizedDescription }
    }

    func allow() async {
        guard !busy, let entry = pending else { return }
        busy = true
        defer { busy = false; pending = nil }
        do {
            let record = entry.record
            let folder = record.folder
            let digest = try await Task.detached { try SummitExtension.digest(folder) }.value
            guard digest == entry.digest else { throw CocoaError(.fileReadCorruptFile) }
            let previous = loaded.first { $0.id == entry.id }
            if let previous {
                guard record.updating else { throw CocoaError(.fileWriteFileExists) }
                try unload(previous)
            }
            // Only the explicit approval action reaches this point. Keep the
            // old catalog entry and folder until WebKit accepts the new one.
            do {
                if record.enabled { try load(entry) }
                try record.install(entry.name, version: entry.context.webExtension.version ?? "0",
                                   fingerprint: digest, permissions: entry.permissions, sites: entry.sites)
                if let index = records.firstIndex(where: { $0.identifier == entry.id }) {
                    records[index] = record
                } else { records.append(record) }
            } catch {
                if loaded.contains(where: { $0.id == entry.id }) {
                    try unload(entry)
                }
                if let previous { try load(previous) }
                throw error
            }
        } catch { self.error = error.localizedDescription }
    }

    func change(_ record: SummitExtension, remove: Bool = false) async {
        guard !busy, pending == nil else { return }
        busy = true
        error = nil
        defer { busy = false }
        do {
            if let entry = loaded.first(where: { $0.id == record.identifier }) {
                try unload(entry)
            }
            if remove {
                try record.remove()
                records.removeAll { $0.identifier == record.identifier }
            } else if record.enabled {
                try record.enable(false)
            } else {
                let entry = try await prepare(record)
                try record.enable(true)
                do { try load(entry) }
                catch { try record.enable(false); throw error }
            }
        } catch { self.error = error.localizedDescription }
    }
}

@available(macOS 15.4, iOS 18.4, *)
struct ExtensionPanel: View {
    @ObservedObject var extensions: Extensions
    let page: String
    @State private var address = ""
    @State private var choosing = false
    @State private var folder = false

    private var types: [UTType] {
        folder ? [.folder] : ["crx", "xpi"].compactMap { UTType(filenameExtension: $0) }
    }

    private func origin(_ record: SummitExtension) -> String {
        switch record.source {
        case "chrome": "Chrome Web Store"
        case "firefox": "Firefox Add-ons"
        default: "Developer folder"
        }
    }

    var body: some View {
        Form {
            if let pending = extensions.pending {
                Section(pending.record.updating ? "Update \(pending.name)?" : "Install \(pending.name) in regular tabs?") {
                    Text("\(origin(pending.record)) · \(pending.context.webExtension.version ?? "0")")
                    if !pending.record.source.isEmpty {
                        Text(pending.id).font(.caption).textSelection(.enabled)
                    }
                    Text("Load only extensions you trust. They can read and change content on the sites you allow.")
                    ForEach(pending.permissions + pending.sites, id: \.self) { permission in Text(permission) }
                    Button(pending.record.updating ? "Allow and Update" : "Allow and Install") {
                        Task { await extensions.allow() }
                    }.disabled(extensions.busy)
                    Button("Cancel", role: .cancel) { extensions.pending = nil }.disabled(extensions.busy)
                }
            } else {
                Section("Chrome Web Store and Firefox Add-ons") {
                    TextField("Extension page URL", text: $address)
                        .autocorrectionDisabled()
                        #if os(iOS)
                        .textInputAutocapitalization(.never)
                        .keyboardType(.URL)
                        #endif
                    Button("Download for Review") { Task { await extensions.reviewStore(address) } }
                        .disabled(!SummitExtension.isStorePage(address))
                    Button("Choose Signed CRX or XPI…") { folder = false; choosing = true }
                    if extensions.busy { ProgressView() }
                    if let error = extensions.error { Text(error).foregroundStyle(.red) }
                }.disabled(extensions.busy)
                ForEach(extensions.records, id: \.identifier) { record in
                    VStack(alignment: .leading) {
                        Text(record.name).font(.headline)
                        Text("\(origin(record)) · \(record.version)").font(.caption)
                        if record.enabled && !extensions.loaded.contains(where: { $0.id == record.identifier }) {
                            Text("Inactive").foregroundStyle(.secondary)
                        }
                        if !record.source.isEmpty {
                            Button("Check for Update") { Task { await extensions.reviewStore("", replacing: record) } }
                                .buttonStyle(.bordered)
                        }
                        HStack {
                            Button(record.enabled ? "Disable" : "Enable") { Task { await extensions.change(record) } }
                            Button("Remove", role: .destructive) { Task { await extensions.change(record, remove: true) } }
                        }.buttonStyle(.bordered)
                    }.disabled(extensions.busy)
                }
                Section("Developer extensions") {
                    Text("Choose an unpacked extension folder containing manifest.json. Summit keeps a separate copy in this profile. Reload open pages to apply changes.")
                    Button("Choose Folder…") { folder = true; choosing = true }.disabled(extensions.busy)
                }
            }
        }
        .formStyle(.grouped)
        .onAppear { if address.isEmpty, SummitExtension.isStorePage(page) { address = page } }
        .fileImporter(isPresented: $choosing, allowedContentTypes: types) { result in
            switch result {
            case .success(let url): Task { await extensions.inspect(url) }
            case .failure(let error): extensions.error = error.localizedDescription
            }
        }
    }
}

// The controller only sees regular windows and tabs. Never supply a
// private web view, even when the extension has broad site permissions.
@available(macOS 15.4, iOS 18.4, *)
extension Extensions: WKWebExtensionControllerDelegate {
    func webExtensionController(_ controller: WKWebExtensionController, didUpdate action: WKWebExtension.Action,
                                forExtensionContext context: WKWebExtensionContext) {
        objectWillChange.send()
    }

    func webExtensionController(_ controller: WKWebExtensionController, presentActionPopup action: WKWebExtension.Action,
                                for context: WKWebExtensionContext, completionHandler: @escaping (Error?) -> Void) {
        // A popup can finish loading after the user has changed tabs.
        // Only honor the action requested from the same regular tab.
        guard context === requestedContext, let tab = requestedTab, !tab.hidden,
              let browser = tab.browser, browser.active === tab, browser === focused,
              browser.extensionPopup == nil, browser.panel == nil,
              action.associatedTab == nil || action.associatedTab === tab,
              let entry = loaded.first(where: { $0.context === context }),
              let web = action.popupWebView else {
            completionHandler(CocoaError(.featureUnsupported))
            return
        }
        requestedContext = nil
        requestedTab = nil
        browser.extensionPopup = ExtensionPopup(owner: entry.id, name: entry.name, web: web) { action.closePopup() }
        completionHandler(nil)
    }


    func webExtensionController(_ controller: WKWebExtensionController,
                                openWindowsFor context: WKWebExtensionContext) -> [WKWebExtensionWindow] {
        windows().filter { !$0.tabs(for: context).isEmpty }
    }

    func webExtensionController(_ controller: WKWebExtensionController,
                                focusedWindowFor context: WKWebExtensionContext) -> WKWebExtensionWindow? {
        guard let focused, !focused.active.hidden else { return nil }
        return focused
    }

    func webExtensionController(_ controller: WKWebExtensionController,
                                openNewTabUsing configuration: WKWebExtension.TabConfiguration,
                                for context: WKWebExtensionContext,
                                completionHandler: @escaping (WKWebExtensionTab?, Error?) -> Void) {
        guard let browser = configuration.window as? Browser ?? focused,
              !browser.active.hidden, configuration.url?.isWeb != false else {
            completionHandler(nil, CocoaError(.featureUnsupported))
            return
        }
        let tab = browser.newTab(background: !configuration.shouldBeActive)
        if let url = configuration.url { tab.open(url.absoluteString) }
        completionHandler(tab, nil)
    }
}

@available(macOS 15.4, iOS 18.4, *)
extension Browser: WKWebExtensionWindow {
    func tabs(for context: WKWebExtensionContext) -> [WKWebExtensionTab] { tabs.filter { !$0.hidden } }
    func activeTab(for context: WKWebExtensionContext) -> WKWebExtensionTab? { active.hidden ? nil : active }
}

@available(macOS 15.4, iOS 18.4, *)
extension Tab: WKWebExtensionTab {
    func window(for context: WKWebExtensionContext) -> WKWebExtensionWindow? { hidden ? nil : browser }
    func webView(for context: WKWebExtensionContext) -> WKWebView? { hidden ? nil : existingView }
    func title(for context: WKWebExtensionContext) -> String? { hidden ? nil : title }
    func url(for context: WKWebExtensionContext) -> URL? { hidden ? nil : URL(string: address) }
    func isLoadingComplete(for context: WKWebExtensionContext) -> Bool { !loading }
    func isReaderModeActive(for context: WKWebExtensionContext) -> Bool { reader }
    func zoomFactor(for context: WKWebExtensionContext) -> Double { zoom }

    #if os(macOS)
    func isPlayingAudio(for context: WKWebExtensionContext) -> Bool { !hidden && sound.audible }
    func isMuted(for context: WKWebExtensionContext) -> Bool { !hidden && sound.muted }
    func setMuted(_ muted: Bool, for context: WKWebExtensionContext, completionHandler: @escaping (Error?) -> Void) {
        guard !hidden, browser?.tabs.contains(self) == true, setTabMuted(muted) else {
            completionHandler(CocoaError(.featureUnsupported))
            return
        }
        completionHandler(nil)
    }

    func isSelected(for context: WKWebExtensionContext) -> Bool {
        !hidden && browser?.stripSelection(self) == true
    }

    func setSelected(_ selected: Bool, for context: WKWebExtensionContext, completionHandler: @escaping (Error?) -> Void) {
        // WebKit asks for selection without activation. The active page
        // stays selected until the extension activates a different page.
        guard !hidden, let browser, browser.tabs.contains(self), !browser.active.hidden,
              browser.active.space == space, selected || browser.active !== self else {
            completionHandler(CocoaError(.featureUnsupported))
            return
        }
        browser.highlight(self, selected: selected)
        completionHandler(nil)
    }
    #endif

    func activate(for context: WKWebExtensionContext, completionHandler: @escaping (Error?) -> Void) {
        guard !hidden, let browser else { completionHandler(CocoaError(.featureUnsupported)); return }
        browser.select(self)
        completionHandler(nil)
    }

    func close(for context: WKWebExtensionContext, completionHandler: @escaping (Error?) -> Void) {
        guard !hidden, let browser else { completionHandler(CocoaError(.featureUnsupported)); return }
        browser.close(self)
        completionHandler(nil)
    }

    func loadURL(_ url: URL, for context: WKWebExtensionContext, completionHandler: @escaping (Error?) -> Void) {
        guard !hidden && url.isWeb else { completionHandler(CocoaError(.featureUnsupported)); return }
        open(url.absoluteString)
        completionHandler(nil)
    }
}

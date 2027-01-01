import SwiftUI
import WebKit

struct TabUse {
    static var now: Int64 { Int64(ProcessInfo.processInfo.systemUptime * 1000) }
    var lastUsed = now
    var audibleUntil: Int64 = 0
    var unloaded: Int64 = 0
    var reopened: Int64 = 0
    var protectedUntil: Int64 = 0
    private var selections: [Int64] = []

    mutating func selected(_ time: Int64) {
        lastUsed = time
        if unloaded > 0 && time - unloaded < 30 * 60000 { reopened = time }
        unloaded = 0
        selections.append(time)
        // Only the most recent fifteen can affect the shared threshold.
        if selections.count > 15 { selections.removeFirst() }
    }

    mutating func navigated() {
        lastUsed = Self.now
        protectedUntil = 0
    }

    func switches(at time: Int64) -> UInt32 {
        UInt32(selections.filter { time - $0 <= 120 * 60000 }.count)
    }
}

// A page that never answers a query must not stall every window or
// be interpreted as safe to unload.
@MainActor
private final class PageCheck {
    private var answer: CheckedContinuation<Bool, Never>?

    func run(_ web: WKWebView) async -> Bool {
        await withCheckedContinuation { continuation in
            answer = continuation
            Task {
                // Allow a suspended web process time to wake. Sleeping the
                // device should not use up the response deadline.
                try? await Task.sleep(for: .seconds(10), clock: .suspending)
                #if DEBUG
                if answer != nil { print("Memory Saver kept an unresponsive page") }
                #endif
                finish(false)
            }
            // Run script first to wake an idle WebKit process before
            // querying media. Never discard a page on an ambiguous reply.
            let script = """
                (() => {
                    if (document.designMode === "on" || document.querySelector('[contenteditable]:not([contenteditable="false"])'))
                        return true;
                    for (const input of document.querySelectorAll('input[type=file]'))
                        if (input.files.length) return true;
                    return \(SummitCore.editedFormScript());
                })()
                """
            web.evaluateJavaScript(script, in: nil, in: .defaultClient) { [weak self, weak web] result in
                guard let self, let web, self.answer != nil else { return }
                guard case let .success(edited) = result, (edited as? Bool) == false else { self.finish(false); return }
                web.requestMediaPlaybackState { [weak self] state in
                    self?.finish(state == .none || state == .paused)
                }
            }
        }
    }

    private func finish(_ safe: Bool) {
        let pending = answer
        answer = nil
        pending?.resume(returning: safe)
    }
}

extension Tab {
    func hasActivePlayback() async -> Bool {
        guard let web = existingView else { return false }
        let state = await web.requestMediaPlaybackState()
        return state == .playing || state == .suspended
    }

    func safeToRelease() async -> Bool {
        guard let web = existingView, let owner = browser, owner.canUnload(self) else { return false }
        let expected = document, url = address
        let safe = await PageCheck().run(web)
        guard existingView === web, browser === owner, document == expected, address == url,
              owner.canUnload(self) else { return false }
        if !safe { use.protectedUntil = TabUse.now + 60000 }
        return safe
    }
}

// One budget across the windows using this profile. The OS source
// reports pressure independently of the once-a-minute budget check.
@MainActor
final class MemorySaver {
    private unowned let profile: BrowserProfile
    private var periodic: Task<Void, Never>?
    private var pressure: DispatchSourceMemoryPressure?
    private var measuring = false
    private var pendingWarning = 0

    init(profile: BrowserProfile) { self.profile = profile }

    func start() {
        guard periodic == nil else { return }
        periodic = Task { [weak self] in
            while !Task.isCancelled {
                do { try await Task.sleep(for: .seconds(60), tolerance: .seconds(5)) } catch { break }
                await self?.check()
            }
        }
        let source = DispatchSource.makeMemoryPressureSource(eventMask: [.warning, .critical], queue: .main)
        source.setEventHandler { [weak self] in
            guard let event = self?.pressure?.data else { return }
            let warning = event.contains(.critical) ? 2 : 1
            Task { await self?.check(warning: warning) }
        }
        pressure = source
        source.activate()
    }

    func stop() {
        pressure?.cancel()
        pressure = nil
        periodic?.cancel()
        periodic = nil
        pendingWarning = 0
    }

    func check(warning: Int = 0) async {
        guard !measuring else { pendingWarning = max(warning, pendingWarning); return }
        #if os(iOS)
        guard UIApplication.shared.applicationState == .active else { return }
        #endif
        let core = profile.core
        guard core.memorySaver != "off" else { return }
        let tabs = profile.browsers.flatMap(\.tabs).filter { $0.existingView != nil }
        guard tabs.count > 1 else { return }
        measuring = true
        defer {
            measuring = false
            if pendingWarning > 0 {
                let level = pendingWarning
                pendingWarning = 0
                Task { await check(warning: level) }
            }
        }

        var used: UInt64 = 0
        #if os(macOS)
        var sizes = [Int32: UInt64]()
        let processes = tabs.map { $0.existingView?.summitProcessID() ?? 0 }
        let shares = Dictionary(grouping: processes.filter { $0 > 0 }, by: { $0 }).mapValues(\.count)
        let ids = Array(shares.keys) + [ProcessInfo.processInfo.processIdentifier]
        let readings = await Task.detached(priority: .utility) {
            ids.map { ($0, SummitCore.footprint($0)) }
        }.value
        for (id, bytes) in readings {
            used += bytes
            if let count = shares[id] { sizes[id] = bytes / UInt64(count) }
        }
        #endif

        let now = TabUse.now
        let pages = tabs.map { tab in
            let page = SummitMemoryTab()
            page.address = tab.address
            page.privateMode = tab.hidden
            page.pinned = !tab.pinID.isEmpty
            if let window = tab.browser, window.active === tab || window.paneTabs.contains(tab) {
                tab.use.lastUsed = now
            }
            #if os(macOS)
            if let web = tab.existingView {
                if web.summitAudible { tab.use.audibleUntil = now }
                page.bytes = sizes[web.summitProcessID()] ?? 0
            }
            #endif
            page.lastUsed = tab.use.lastUsed
            page.audibleUntil = tab.use.audibleUntil
            page.reopened = tab.use.reopened
            page.switches = tab.use.switches(at: now)
            page.busy = tab.use.protectedUntil > now || tab.browser?.canUnload(tab) != true
            return page
        }
        let mode = core.memorySaver
        let choices = core.idlePages(pages, now: now, used: used, warning: warning)
        #if DEBUG
        if warning > 0 && profile.isolated {
            print("Memory Saver warning \(warning), \(pages.count) loaded, \(pages.filter(\.busy).count) busy, \(choices.count) candidates")
        }
        #endif
        for index in choices.map(\.intValue) where tabs.indices.contains(index) {
            let tab = tabs[index]
            guard let window = tab.browser, !tab.hidden, !Task.isCancelled,
                  await tab.safeToRelease(), tab.use.lastUsed == pages[index].lastUsed,
                  profile.browsers.contains(window), core.memorySaver == mode,
                  !core.keepAwake(tab.address), tab.browser === window else { continue }
            window.unload(tab)
            if tab.unloaded { tab.use.unloaded = TabUse.now }
        }
    }
}

struct MemorySettings: View {
    @ObservedObject var browser: Browser
    @State private var sites = ""
    @State private var invalid = false
    private var core: SummitCore { browser.core }
    var body: some View {
        Section("Memory Saver") {
            Picker("Unload idle tabs", selection: Binding(get: { core.memorySaver }, set: {
                core.memorySaver = $0
                browser.objectWillChange.send()
            })) {
                Text("Off").tag("off")
                Text("Moderate").tag("moderate")
                Text("Balanced").tag("balanced")
                Text("Maximum").tag("maximum")
            }
            Text(core.memorySummary).font(.caption).foregroundStyle(.secondary)
            #if os(macOS)
            Toggle("Warn when a background tab keeps using a lot of power", isOn: Binding(
                get: { core.busyTabWarnings }, set: { browser.profile.power.enable($0) }))
            #endif
            TextField("Keep these sites awake", text: $sites, prompt: Text("example.org, mail.example.com"), axis: .vertical)
                .lineLimit(1...5)
            Text("Separate sites with commas. Subdomains stay awake too.").font(.caption).foregroundStyle(.secondary)
            if invalid { Text("Check the site names and try again.").foregroundStyle(.red) }
            Button("Save Sites") {
                invalid = !core.saveKeepAwakeSites(sites)
                if !invalid { sites = core.keepAwakeSites.joined(separator: ", ") }
            }.disabled(sites == core.keepAwakeSites.joined(separator: ", "))
        }.onAppear { sites = core.keepAwakeSites.joined(separator: ", ") }
    }
}

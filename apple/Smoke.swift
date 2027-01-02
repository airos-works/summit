#if DEBUG
import WebKit
import PDFKit
import AVFoundation
import CryptoKit
import SwiftUI
#if os(macOS)
import Combine

// Locate a control without assuming a sidebar width, title bar height
// or screen scale. Leave events to the actual control or page.
struct TabProbe: NSViewRepresentable {
    enum Part { case button, meter }
    final class Marker: NSView {
        weak var tab: Tab?
        var part: Part = .button
        override func hitTest(_ point: NSPoint) -> NSView? { nil }
    }
    let tab: Tab
    let part: Part
    func makeNSView(context: Context) -> Marker { Marker() }
    func updateNSView(_ view: Marker, context: Context) { view.tab = tab; view.part = part }

    func find(_ view: NSView) -> NSView? {
        if let marker = view as? Marker, marker.tab === tab, marker.part == part { return marker }
        for child in view.subviews {
            if let result = find(child) { return result }
        }
        return nil
    }
}
#endif

extension Browser {
    #if os(macOS)
    // The tester opens a player and signs in manually. Observe only aggregate
    // video counters in our isolated content world. Never read page text,
    // form fields, media bytes, license data, cookies or storage.
    func checkPlayback(_ player: URL) async {
        guard player.isWeb, player.scheme == "https", player.user == nil, player.password == nil else { return }
        let tab = newTab(hidden: true)
        tab.load(URLRequest(url: player))
        var last: [Int] = []
        var ready = false
        while tabs.contains(where: { $0 === tab }) {
            try? await Task.sleep(for: .seconds(2))
            guard tab.failure == nil else {
                print("SUMMIT_PLAYER navigation failed")
                fflush(stdout)
                return
            }
            guard !tab.loading, let view = tab.existingView, view.url?.scheme == "https" else { continue }
            if !ready {
                print("SUMMIT_PLAYER page loaded")
                fflush(stdout)
                ready = true
            }
            guard let values = try? await view.evaluateJavaScript("""
                Array.from(document.querySelectorAll('video'), v => [
                  v.videoWidth, v.videoHeight, Math.floor(v.currentTime || 0),
                  v.getVideoPlaybackQuality().totalVideoFrames, !!(v.mediaKeys || v.webkitKeys) ? 1 : 0
                ]).find(row => row[0] && row[1]) || []
                """, in: nil, contentWorld: .defaultClient) as? [Int],
                values.count == 5, last != values else { continue }
            last = values
            print("SUMMIT_PLAYER \(values[0])x\(values[1]) time=\(values[2]) frames=\(values[3]) keys=\(values[4])")
            fflush(stdout)
        }
    }
    #endif

    @available(macOS 15.4, iOS 18.4, *)
    private func checkExtensions() async throws {
        let url = smokeProfileURL.appending(path: "Extension", directoryHint: .isDirectory)
        try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        let manifest = #"{"manifest_version":3,"name":"Summit Test","version":"1.0","action":{"default_popup":"popup.html"}}"#
        try Data("<title>Test popup</title><p>Summit action</p>".utf8).write(to: url.appending(path: "popup.html"))
        try Data(manifest.utf8).write(to: url.appending(path: "manifest.json"))
        guard let directory = core.extensionDirectory else { throw CocoaError(.fileWriteNoPermission) }
        await extensions.restore()
        let unsigned = smokeProfileURL.appending(path: "unsigned.xpi")
        try Data(manifest.utf8).write(to: unsigned)
        await extensions.inspect(unsigned)
        guard extensions.pending == nil, extensions.error != nil, extensions.records.isEmpty else {
            throw CocoaError(.fileReadCorruptFile)
        }
        await extensions.reviewStore("https://example.com/fake-extension")
        guard extensions.pending == nil, extensions.error != nil, extensions.records.isEmpty else {
            throw CocoaError(.fileReadCorruptFile)
        }
        if CommandLine.arguments.contains("--test-stores") {
            let chrome = "eimadpbcbfnmbkopoojfekhnkhdbieeh"
            for (page, id) in [("https://chromewebstore.google.com/detail/" + chrome, chrome),
                               ("https://addons.mozilla.org/firefox/addon/darkreader/", "addon@darkreader.org")] {
                await extensions.reviewStore(page)
                guard let review = extensions.pending, review.id == id, !review.record.version.isEmpty,
                      review.record.version == review.context.webExtension.version,
                      review.record.fingerprint == review.digest, extensions.loaded.isEmpty,
                      try SummitExtension.installed(directory).isEmpty else {
                    print(extensions.error ?? "Store review mismatch")
                    throw CocoaError(.fileReadCorruptFile)
                }
                print("Reviewed \(id) \(review.record.version) without installation")
                extensions.pending = nil
            }
            print("Signed extension reviews passed")
        }
        await extensions.inspect(url)
        guard let staged = extensions.pending?.record.folder else { throw CocoaError(.fileReadUnknown) }
        try Data("changed".utf8).write(to: staged.appending(path: "unexpected.js"))
        await extensions.allow()
        guard extensions.error != nil, extensions.loaded.isEmpty, try SummitExtension.installed(directory).isEmpty else {
            throw CocoaError(.fileReadCorruptFile)
        }
        await extensions.inspect(url)
        await extensions.allow()
        guard let entry = extensions.loaded.first else {
            print(extensions.error ?? "No installed extension")
            throw CocoaError(.fileReadCorruptFile)
        }
        let context = entry.context
        extensions.perform(entry, on: active)
        for _ in 0..<200 {
            if extensionPopup != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard let popup = extensionPopup, popup.owner == entry.id,
              try await popup.web.evaluateJavaScript("document.body.textContent") as? String == "Summit action" else {
            print("Extension action did not present its test page")
            throw CocoaError(.fileReadCorruptFile)
        }
        let visible = context.openTabs.count
        let regular = newTab()
        let withRegular = context.openTabs.count
        let temporary = newTab(hidden: true)
        extensions.perform(entry, on: temporary)
        guard extensionPopup == nil else { throw CocoaError(.fileReadNoPermission) }
        print("Extension action opened and closed on tab change")
        let withPrivate = context.openTabs.count
        close(temporary)
        close(regular)
        guard visible == 1, withRegular == 2, withPrivate == 2, context.openTabs.count == 1 else {
            throw CocoaError(.validationMissingMandatoryProperty)
        }
        print("Web extension saw regular tabs only")
        await extensions.change(entry.record)
        guard extensions.loaded.isEmpty, !entry.record.enabled else { throw CocoaError(.fileWriteUnknown) }
        try entry.record.enable(true)
        let restart = Extensions(directory: directory, testStore: store(hidden: false, container: 0)) { [self] in [self] }
        await restart.restore()
        guard restart.loaded.first?.id == entry.id else { throw CocoaError(.fileReadCorruptFile) }
        await restart.change(entry.record)
        try Data("changed".utf8).write(to: entry.record.folder.appending(path: "script.js"))
        await restart.change(entry.record)
        guard restart.error != nil, restart.loaded.isEmpty, !entry.record.enabled else {
            throw CocoaError(.fileReadCorruptFile)
        }
        await restart.change(entry.record, remove: true)
        guard try SummitExtension.installed(directory).isEmpty else { throw CocoaError(.fileWriteUnknown) }
        print("Extension restore, change detection and removal verified")
    }

    // Two new profiles, independent stores, one disposable loopback drive.
    private func checkSync(_ port: UInt16) async -> Bool {
        func finish(_ core: SummitCore, _ panel: SummitSyncPanel) async -> Bool {
            for _ in 0..<2000 {
                _ = core.processSync()
                if core.nextSyncMilliseconds() != 0 {
                    if let message = panel.refresh()?.first(where: { $0.kind == "problem" }) {
                        print("Sync fixture failed: " + message.label)
                        return false
                    }
                    return true
                }
                try? await Task.sleep(for: .milliseconds(30))
            }
            print("Sync fixture timed out")
            return false
        }
        let first = SummitCore(folder: smokeProfileURL.appending(path: "First", directoryHint: .isDirectory))
        let second = SummitCore(folder: smokeProfileURL.appending(path: "Second", directoryHint: .isDirectory))
        let item = SummitPage(address: "https://example.org/fixture-bookmark", title: "Test bookmark")
        let other = SummitPage(address: "https://example.org/fixture-tab", title: "Test tab")
        let oauth = SummitPage(address: "http://127.0.0.1:53682/auth?state=fixture", title: "Excluded")
        // Independent ephemeral keys exercise the app's local encryption
        // and encrypted Sync without using the tester's Keychain.
        let address = "https://example.org/login"
        let login = #"{"type":"submit","topFrame":true,"frameOrigin":"https://example.org","username":"sample","password":"fixture-value"}"#
        let field = #"{"type":"field","topFrame":true,"frameOrigin":"https://example.org"}"#
        let form = #"{"type":"submit","topFrame":true,"frameOrigin":"https://example.org","history":[["q","summit"]],"address":{"givenName":"Sam","email":"sample@example.org","tel":"123"}}"#
        let query = #"{"type":"field","topFrame":true,"frameOrigin":"https://example.org","kind":"address","field":"name","keys":["name","email"]}"#
        func request(_ core: SummitCore, _ message: String, password: Bool = true) -> SummitFieldOffer? {
            core.offer(message, address: address, secure: true, privateMode: false, passwords: password, container: 0)
        }
        let key = SymmetricKey(size: .bits256), otherKey = SymmetricKey(size: .bits256)
        first.prepareDetails { DeviceVault.protect($0, $1, using: key) }
        second.prepareDetails { DeviceVault.protect($0, $1, using: otherKey) }
        first.startSync("macos", name: "First")
        second.startSync("ios", name: "Second")
        let file = smokeProfileURL.appending(path: "First/sign-ins.bin")
        guard first.offer(login, address: address, secure: true, privateMode: true, passwords: true, container: 0) == nil,
              first.offer(login, address: address, secure: false, privateMode: false, passwords: true, container: 0) == nil,
              let save = request(first, login), save.saving, save.prepare(), save.answer(0) == "",
              first.signInAccounts()?.count == 1, let sealed = try? Data(contentsOf: file),
              sealed.range(of: Data("fixture-value".utf8)) == nil,
              DeviceVault.protect(false, sealed, using: otherKey) == nil,
              let savedAddress = request(first, form, password: false), first.saveAddress(savedAddress)
        else { print("Local saved details check failed"); return false }
        // Use only synthetic accounts in the disposable test folder. The
        // duplicate must leave the original password intact for sync.
        let csv = smokeProfileURL.appending(path: "synthetic.csv")
        let longUser = String(repeating: "x", count: 300)
        let rows = """
        url,username,password
        https://example.org,sample,ignored
        https://example.org,\(longUser),123456
        """
        do {
            try Data(rows.utf8).write(to: csv, options: .withoutOverwriting)
            defer { try? FileManager.default.removeItem(at: csv) }
            let summary = first.importPasswords(csv)
            guard summary.contains("Added 1."), summary.contains("Kept 1 "),
                  let imported = first.signInAccounts()?.first(where: { $0.user == longUser }),
                  let report = first.passwordReport(), report.contains("Weak"), !report.contains("123456"),
                  !first.changeAccount(imported, user: "sample", password: "replacement"),
                  first.changeAccount(imported, user: "renamed", password: "replacement"),
                  !first.forgetAccount(imported),
                  let edited = first.signInAccounts()?.first(where: { $0.user == "renamed" }),
                  first.forgetAccount(edited), first.signInAccounts()?.count == 1
            else { print("Account tools check failed"); return false }
            print("CSV merge, exact username, local password report, edit and removal verified")
        } catch { return false }
        first.restoreSession = false
        let local = SummitPage(address: "https://example.org/local-only", title: "Local")
        local.container = 71
        guard let owner = first.addSpace("Local", container: local.container) else { return false }
        local.space = owner
        first.saveWindows([SummitWindow(tabs: [item, oauth, local], selected: 0)])
        // A tab already in the snapshot must disappear from Sync immediately.
        guard first.beginOwnHistory(local.container).isEmpty else { return false }
        second.saveWindows([SummitWindow(tabs: [other], selected: 0)])
        first.toggleBookmark(item)
        guard second.readLater(other) != nil else { return false }
        let a = first.syncPanel(), b = second.syncPanel()
        for (core, panel, action, name) in [(first, a, "create", "First"), (second, b, "join", "Second")] {
            guard panel.refresh() != nil else { return false }
            panel.press("provider", values: ["provider": "webdav"])
            guard panel.refresh() != nil else { return false }
            panel.press(action, values: [:])
            guard panel.refresh()?.contains(where: { $0.identifier == "connect" }) == true else { return false }
            let settings = [
                "username": "fixture", "phrase": "cloud phrase fixture", "confirmation": "cloud phrase fixture",
                "url": "http://127.0.0.1:\(port)/", "account": "fixture", "password": "test-only",
                "data-2": "1", "data-8": "1", "data-16": "1", "data-64": "1", "data-256": "1",
                "interval": "0", "device": name
            ]
            guard panel.needsVerification("connect", values: settings) else { return false }
            panel.press("connect", values: settings)
            guard await finish(core, panel) else { return false }
        }
        guard let saved = request(second, field), saved.prepare(), saved.choices == ["sample"],
              let result = saved.answer(0),
              let filled = try? JSONSerialization.jsonObject(with: Data(result.utf8)) as? [String: Any],
              filled["password"] as? String == "fixture-value",
              let contact = request(second, query, password: false), contact.prepare(),
              let entry = contact.answer(0), entry.contains("sample@example.org"), !entry.contains("tel")
        else { print("Synced details check failed"); return false }
        guard first.windows.isEmpty, second.bookmarked(item.address),
              let desk = second.syncDevices().first, desk.tabs.map(\.address) == [item.address],
              second.send(other, to: desk.identifier).isEmpty, await finish(second, b) else { return false }
        a.press("sync", values: [:])
        guard await finish(first, a), first.reading.contains(where: { $0.address == other.address }) else { return false }
        var arrivals: [String] = []
        let message = first.openArrivals { arrivals.append($0.address) }
        guard arrivals == [other.address], !message.isEmpty, first.openArrivals({ _ in }).isEmpty else { return false }
        a.press("lock", values: [:])
        guard await finish(first, a), first.syncDevices().isEmpty, !first.detailsAvailable, request(first, field) == nil else { return false }
        print("Sync verified saved sign-ins, addresses, bookmarks, reading list, open tabs, own history and authorization exclusions, delivery and lock")
        return true
    }

    #if os(macOS)
    private func checkChrome(pages: [Tab], original: [CGRect]) async throws {
        func extent(_ frames: [CGRect]) -> CGRect { frames.reduce(CGRect.null) { $0.union($1) } }
        func wait(_ label: String, _ matches: (CGRect) -> Bool) async throws {
            var frame = CGRect.zero
            for _ in 0..<100 {
                frame = extent(pages.map { $0.view.convert($0.view.bounds, to: nil) })
                if pages.allSatisfy({ $0.view.window != nil }), matches(frame) { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Failed to lay out \(label) at \(frame), initial \(extent(original)), address \(focusAddress)")
            throw CocoaError(.fileReadUnknown)
        }
        let initial = extent(original)
        func tracker(_ parent: NSView) -> ChromePointer.TrackingView? {
            if let view = parent as? ChromePointer.TrackingView { return view }
            for child in parent.subviews {
                if let found = tracker(child) { return found }
            }
            return nil
        }
        func move(_ x: CGFloat, _ y: CGFloat) throws {
            guard let window = nativeWindow, let root = window.contentView, let view = tracker(root),
                  view.bounds.width >= initial.width, view.bounds.height >= initial.height - 6,
                  let event = NSEvent.mouseEvent(with: .mouseMoved,
                      location: view.convert(CGPoint(x: x, y: y), to: nil), modifierFlags: [],
                      timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                      context: nil, eventNumber: 1, clickCount: 0, pressure: 0) else {
                print("The chrome tracker does not cover the panes")
                throw CocoaError(.fileReadUnknown)
            }
            view.mouseMoved(with: event)
        }
        compactMode = true
        guard core.compactMode, !showTop, !showSide, edge(at: CGPoint(x: 2, y: 30), width: 900) == .side,
              edge(at: CGPoint(x: 6, y: 6), width: 900) == nil else { throw CocoaError(.fileReadUnknown) }
        try await wait("Compact Mode") { $0.width > initial.width + 100 }
        try move(3, 80)
        try move(60, 80)
        try await Task.sleep(for: .milliseconds(220))
        guard revealed.isEmpty else { throw CocoaError(.fileReadUnknown) }
        try move(3, 80)
        try await wait("left edge") { $0.width == initial.width && revealed.contains(.side) }
        resetChrome()
        try await wait("concealed sidebar") { $0.width > initial.width + 100 }
        let documents = pages.map(\.document)
        tabCommands(for: active, compact: false)["sidebar-side"]?()
        guard sidebarRight, edge(at: CGPoint(x: 2, y: 30), width: 900) == nil,
              edge(at: CGPoint(x: 898, y: 30), width: 900) == .side,
              let content = nativeWindow?.contentView, let tracking = tracker(content) else { throw CocoaError(.fileReadCorruptFile) }
        try move(tracking.bounds.width - 3, 80)
        try await wait("right edge") { $0.width == initial.width && $0.minX < initial.minX - 100 && revealed.contains(.side) }
        guard pages.map(\.document) == documents else { throw CocoaError(.fileReadCorruptFile) }
        sidebarRight = false
        try await wait("concealed right sidebar") { $0.width > initial.width + 100 }
        print("Compact Mode revealed both sidebar edges without reloading the grid")
        focusAddress = true
        func acceptingInput() -> Bool {
            guard let editor = nativeWindow?.firstResponder as? NSTextView else { return false }
            return editor.isFieldEditor && editor.string == core.display(active.address)
        }
        try await wait("sidebar address") { $0.width == initial.width && acceptingInput() }
        focusMode = true
        guard !addressOnSide, !showSide, edge(at: CGPoint(x: 2, y: 30), width: 900) == nil,
              edge(at: CGPoint(x: 30, y: 2), width: 900) == .top else { throw CocoaError(.fileReadUnknown) }
        try await wait("Focus Mode") { $0.width > initial.width + 100 && abs($0.height - initial.height) < 6 }
        try move(80, 3)
        try await wait("top edge") { $0.height < initial.height - 20 && revealed.contains(.top) && !showSide }
        resetChrome()
        try await wait("concealed toolbar") { abs($0.height - initial.height) < 6 }
        focusAddress = true
        try await wait("top address") { $0.width > initial.width + 100 && $0.height < initial.height - 20 && acceptingInput() }
        focusMode = false
        guard compactMode, !showSide else { throw CocoaError(.fileReadUnknown) }
        compactMode = false
        try await wait("restored sidebar") { $0 == initial }
        guard !core.compactMode, paneTabs == pages, pages.enumerated().allSatisfy({ index, page in
            page.view.title == "Page \(index + 1)" && !page.view.isLoading
        }) else { throw CocoaError(.fileReadUnknown) }
        print("Compact and Focus modes resized four live panes and revealed the correct address field")
    }

    private func checkMeter(_ page: Tab, panes: [Tab]) async throws {
        guard let root = page.view.window?.contentView else { throw CocoaError(.fileReadUnknown) }
        let probe = TabProbe(tab: page, part: .meter)
        let views = panes.map(\.view)
        func frames() -> [CGRect] { views.map { $0.convert($0.bounds, to: nil) } }
        let initial = frames()
        let progress = page.progress
        defer { page.loading = false; page.progress = progress }
        for value in [0.25, 0.8, 1.0] {
            page.progress = value
            page.loading = value < 1
            for _ in 0..<60 {
                if (probe.find(root)?.visibleRect.isEmpty == false) == page.loading { break }
                try await Task.sleep(for: .milliseconds(30))
            }
            try await Task.sleep(for: .milliseconds(80))
            let marker = probe.find(root)
            guard frames() == initial, (marker != nil) == (value < 1) else {
                print("Loading meter changed the viewport or failed to toggle", value, initial, frames())
                throw CocoaError(.fileReadCorruptFile)
            }
            if let marker {
                let rect = marker.convert(marker.bounds, to: page.view)
                guard page.view.bounds.contains(rect), rect.height == 3,
                      abs(rect.width - page.view.bounds.width) < 1,
                      (page.view.isFlipped ? rect.minY : page.view.bounds.maxY - rect.maxY) <= 2.5 else {
                    print("Meter outside the top of its own page", rect, page.view.bounds)
                    throw CocoaError(.fileReadCorruptFile)
                }
            }
        }
        print("Loading meter overlaid its page without moving", panes.count, "web views")
    }

    private func clickStripButton(_ tab: Tab, modifiers: NSEvent.ModifierFlags, expecting selected: [Tab]) async throws {
        let probe = TabProbe(tab: tab, part: .button)
        guard let window = nativeWindow, let root = window.contentView else { throw CocoaError(.fileReadUnknown) }
        for _ in 0..<60 {
            if let marker = probe.find(root), !marker.visibleRect.isEmpty {
                let point = marker.convert(CGPoint(x: marker.bounds.midX, y: marker.bounds.midY), to: nil)
                for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
                    guard let event = NSEvent.mouseEvent(with: type, location: point, modifierFlags: modifiers,
                        timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                        context: nil, eventNumber: 1, clickCount: 1, pressure: type == .leftMouseDown ? 1 : 0)
                        else { throw CocoaError(.fileReadUnknown) }
                    NSApp.postEvent(event, atStart: false)
                }
                for _ in 0..<60 {
                    if selection(at: active) == selected { return }
                    try await Task.sleep(for: .milliseconds(50))
                }
                print("Tab strip click expected \(selected.count) selected tabs, found \(selection(at: active).count)")
                throw CocoaError(.fileReadCorruptFile)
            }
            try await Task.sleep(for: .milliseconds(50))
        }
        print("No visible tab button for the selection check")
        throw CocoaError(.fileReadUnknown)
    }

    private func clickLink(in view: WKWebView, modifiers: NSEvent.ModifierFlags = [], line: Int = #line) async throws {
        // Selecting a tab schedules SwiftUI to attach it. Evaluating a script
        // can already succeed while the view is still off screen.
        for _ in 0..<100 {
            if view.window != nil, !view.visibleRect.isEmpty { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard let window = view.window, !view.visibleRect.isEmpty else {
            print("Link test at line \(line) has no visible web view")
            throw CocoaError(.fileReadUnknown)
        }
        let point = view.convert(CGPoint(x: view.bounds.midX, y: view.bounds.midY), to: nil)
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
            guard let event = NSEvent.mouseEvent(with: type, location: point, modifierFlags: modifiers,
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                context: nil, eventNumber: 1, clickCount: 1, pressure: type == .leftMouseDown ? 1 : 0) else {
                throw CocoaError(.fileReadUnknown)
            }
            if type == .leftMouseDown { view.mouseDown(with: event) }
            else { view.mouseUp(with: event) }
            try await Task.sleep(for: .milliseconds(120))
        }
    }

    private func checkLinkedTabs(port: UInt16) async throws {
        let start = active!
        let opener = newTab(hidden: true)
        let end = newTab(hidden: true, background: true)
        let web = opener.view
        core.returnToOpener = true
        core.newTabsNextToCurrent = true
        defer {
            core.returnToOpener = false
            core.newTabsNextToCurrent = false
            focusMode = false
            select(start)
            for tab in tabs where tab !== start { close(tab) }
        }
        func wait(_ label: String, until ready: () -> Bool) async throws {
            for _ in 0..<300 {
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Link test timed out at " + label + ", tabs " + String(describing: tabs.map(\.label)))
            throw CocoaError(.fileReadUnknown)
        }
        newBlankTab(hidden: true)
        guard tabs[2] === active && tabs.last === end else { throw CocoaError(.fileReadUnknown) }
        close(active)
        guard active === opener else { throw CocoaError(.fileReadUnknown) }
        focusMode = true
        opener.open("http://127.0.0.1:\(port)/tile/1")
        try await wait("opener") { web.window != nil && web.title == "Page 1" && !web.isLoading }
        _ = try await web.evaluateJavaScript("""
            const link = document.createElement('a');
            link.style.cssText = 'display:block;position:fixed;inset:0';
            document.body.appendChild(link);
            true;
            """)
        for n in 2...4 {
            let target = n == 3 ? "_blank" : "_self"
            _ = try await web.evaluateJavaScript("link.href='/tile/\(n)'; link.target='\(target)';")
            try await clickLink(in: web, modifiers: n == 4 ? [.command, .shift] : [.command])
            if n == 2 { try await wait("background notice") { backgroundMessage != nil } }
            let position = n == 4 ? 2 : n
            try await wait("modified click \(n)") {
                tabs.count == n + 2 && tabs[position].existingView?.title == "Page \(n)"
            }
            let child = tabs[position]
            guard child.hidden, child.space == opener.space, child.container == opener.container,
                  child.view.configuration.websiteDataStore === web.configuration.websiteDataStore,
                  web.title == "Page 1", tabs.last === end, active === (n == 4 ? child : opener) else {
                throw CocoaError(.fileReadUnknown)
            }
        }
        close(active)
        guard active === opener, backgroundMessage == nil, tabs[2].view.title == "Page 2",
              tabs[3].view.title == "Page 3", core.windows.isEmpty else { throw CocoaError(.fileReadUnknown) }
        print("Modified clicks kept private tabs in order, Shift selected the new page and closing returned to its opener")
    }

    private func checkCapture(_ tab: Tab) async throws {
        let web = tab.view
        guard let window = web.window else { throw CocoaError(.fileReadUnknown) }
        let scale = window.backingScaleFactor
        let original = try await web.evaluateJavaScript("document.querySelector('h1').outerHTML") as? String
        // Put different colors on opposite sides of the tile boundaries.
        // A blank offscreen snapshot can still have the right dimensions.
        _ = try await web.evaluateJavaScript("""
            (() => {
                const style = document.createElement('style');
                style.id = 'bands';
                style.textContent = 'body {margin:0;height:5000px;background:linear-gradient(red 500px,lime 500px,lime 3500px,blue 3500px)} h1 {position:fixed;top:0}';
                document.head.append(style);
                scrollTo(0, 700);
            })()
            """)
        func verify(_ image: CGImage, row: Int, channel: Int) throws {
            let rep = NSBitmapImageRep(cgImage: image)
            let color = rep.colorAt(x: rep.pixelsWide / 2, y: row)?.usingColorSpace(.sRGB)
            guard let color, [color.redComponent, color.greenComponent, color.blueComponent][channel] > 0.85,
                  color.redComponent + color.greenComponent + color.blueComponent < 1.4 else {
                print("Capture row \(row) unexpected color \(String(describing: color))")
                throw CocoaError(.fileReadCorruptFile)
            }
        }
        let visible = try await tab.picture(.visible)
        try verify(visible.image, row: 40, channel: 1)
        guard abs(visible.image.height - Int(web.bounds.height * scale)) <= 2,
              visible.filename.hasSuffix(".png"), try visible.png().starts(with: [137, 80, 78, 71]) else {
            throw CocoaError(.fileReadCorruptFile)
        }
        let full = try await tab.picture(.full)
        guard full.image.height == Int(5000 * scale) else {
            print("Unexpected document capture height \(full.image.height)")
            throw CocoaError(.fileReadCorruptFile)
        }
        try verify(full.image, row: 100, channel: 0)
        try verify(full.image, row: full.image.height / 2, channel: 1)
        try verify(full.image, row: full.image.height - 80, channel: 2)
        func checkRestored() async throws {
            let restored = "scrollY === 700 && getComputedStyle(document.querySelector('h1')).position === 'fixed'"
            guard try await web.evaluateJavaScript(restored) as? Bool == true,
                  try await web.evaluateJavaScript("document.querySelector('h1').outerHTML") as? String == original else {
                print("Capture changed the original header or scroll position")
                throw CocoaError(.fileReadUnknown)
            }
        }
        try await checkRestored()

        let area = Task { try await tab.picture(.area) }
        defer { area.cancel() }
        for _ in 0..<60 {
            if try await web.evaluateJavaScript("!!document.querySelector('[popover]')") as? Bool == true { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard try await web.evaluateJavaScript("!!document.querySelector('[popover]')") as? Bool == true
            else {
                area.cancel()
                print("Area picker did not appear")
                _ = try await area.value
                throw CocoaError(.fileReadUnknown)
            }
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseDragged, .leftMouseUp] {
            let point = type == .leftMouseDown ? CGPoint(x: 30, y: 50) : CGPoint(x: 150, y: 130)
            guard let event = NSEvent.mouseEvent(with: type, location: web.convert(point, to: nil), modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                context: nil, eventNumber: 1, clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)
                else { throw CocoaError(.fileReadUnknown) }
            if type == .leftMouseDown { web.mouseDown(with: event) }
            else if type == .leftMouseDragged { web.mouseDragged(with: event) }
            else { web.mouseUp(with: event) }
            try await Task.sleep(for: .milliseconds(120))
        }
        for _ in 0..<60 {
            if try await web.evaluateJavaScript("!document.querySelector('[popover]')") as? Bool == true { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        if try await web.evaluateJavaScript("!!document.querySelector('[popover]')") as? Bool == true {
            print("Area drag left the picker open")
            area.cancel()
        }
        let crop = try await area.value
        guard crop.image.width == Int(120 * scale), crop.image.height == Int(80 * scale) else {
            print("Unexpected capture area \(crop.image.width) by \(crop.image.height)")
            throw CocoaError(.fileReadUnknown)
        }
        try verify(crop.image, row: 20, channel: 1)
        let interrupted = Task { try await tab.picture(.full) }
        try await Task.sleep(for: .milliseconds(120))
        interrupted.cancel()
        do {
            _ = try await interrupted.value
            throw CocoaError(.fileReadUnknown)
        } catch is CancellationError { }
        try await checkRestored()
        _ = try await web.evaluateJavaScript("document.querySelector('#bands').remove(); scrollTo(0,0)")
        print("Page capture verified PNG, visible and offscreen colors, dragged area, cancellation and scroll restoration")
    }

    private func linkMenu(in web: WKWebView) async throws -> [NSMenuItem] {
        guard let window = web.window else { throw CocoaError(.fileReadUnknown) }
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(web)
        // Wait for the frame tree and any new split to be presented
        // before using view coordinates for the next mouse event.
        try await Task.sleep(for: .milliseconds(350))
        guard let tab = web.uiDelegate as? Tab else { throw CocoaError(.fileReadUnknown) }
        var items: [NSMenuItem]?
        tab.inspectLinkMenu = { items = $0.items }
        defer { tab.inspectLinkMenu = nil }
        let point = web.convert(CGPoint(x: web.bounds.midX, y: web.bounds.midY), to: nil)
        for type in [NSEvent.EventType.rightMouseDown, .rightMouseUp] {
            guard let event = NSEvent.mouseEvent(with: type, location: point, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                context: nil, eventNumber: 1, clickCount: 1, pressure: type == .rightMouseDown ? 1 : 0)
                else { throw CocoaError(.fileReadUnknown) }
            if type == .rightMouseDown { web.rightMouseDown(with: event) }
            else { web.rightMouseUp(with: event) }
            try await Task.sleep(for: .milliseconds(120))
        }
        for _ in 0..<100 {
            if let items { return items }
            try await Task.sleep(for: .milliseconds(50))
        }
        print("No native context menu for the test link", web.bounds, web.title ?? "", window.isKeyWindow)
        throw CocoaError(.fileReadUnknown)
    }

    private func checkSmallWindows(port: UInt16) async throws {
        func failure(_ line: Int = #line) -> CocoaError {
            print("Unexpected small window state at line", line)
            return CocoaError(.fileReadUnknown)
        }
        func wait(_ label: String, _ condition: () -> Bool) async throws {
            for _ in 0..<240 {
                if condition() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Small window timeout at " + label)
            throw failure()
        }
        func address(_ index: Int) -> URL { URL(string: "http://127.0.0.1:\(port)/tile/\(index)")! }
        let start = active!
        let prior = core.smallWindowsAbove
        defer { core.smallWindowsAbove = prior }
        core.smallWindowsAbove = true
        let small = openSmallWindow()
        let page = small.active!
        try await wait("window attachment") { small.nativeWindow != nil }
        guard let window = small.nativeWindow else { throw failure() }
        small.bringForward()
        try await wait("empty address field") {
            (window.firstResponder as? NSTextView)?.isFieldEditor == true
        }
        guard small.keptAbove, window.level == .floating,
              window.collectionBehavior.contains(.canJoinAllSpaces), !small.verticalTabs, !small.autoHide,
              small.tabs == [page], !peers(for: start).contains(small) else {
            print("Small window", small.keptAbove, window.level.rawValue, window.collectionBehavior.rawValue,
                  window.isKeyWindow, NSApp.isActive, small.verticalTabs, small.autoHide)
            throw failure()
        }
        small.keptAbove = false
        guard window.level == .normal, !window.collectionBehavior.contains(.canJoinAllSpaces),
              core.smallWindowsAbove else { throw failure() }
        core.smallWindowsAbove = false
        small.submitAddress(address(1).absoluteString)
        let web = page.view
        try await wait("first page") { web.window === window && web.title == "Page 1" && !web.isLoading }
        small.save()
        mergeWindows()
        guard core.windows.isEmpty, small.tabs == [page], tabs == [start], small.nativeWindow === window,
              !transfer([start], to: small) else { throw failure() }
        small.openExternal(address(2))
        try await wait("external link") { self.active.existingView?.title == "Page 2" }
        guard small.active === page, tabs.count == 2 else { throw failure() }
        let mainPage = active!
        page.toggleSiteMute()
        guard web.summitMutedState() & 1 != 0, mainPage.view.summitMutedState() & 1 != 0,
              mainPage.sound.siteMuted, mainPage.setTabMuted(false) else { throw failure() }
        mainPage.open(address(3).absoluteString)
        try await wait("site mute exception") { mainPage.view.title == "Page 3" && !mainPage.view.isLoading }
        guard mainPage.sound.siteMuted, !mainPage.sound.muted, mainPage.view.summitMutedState() & 1 == 0,
              page.sound.muted, web.summitMutedState() & 1 != 0 else { throw failure() }
        let privateAudioTab = newTab(hidden: true)
        privateAudioTab.open(address(2).absoluteString)
        try await wait("private site mute") { privateAudioTab.view.title == "Page 2" && !privateAudioTab.view.isLoading }
        privateAudioTab.toggleSiteMute()
        guard privateAudioTab.sound.siteMuted, privateAudioTab.view.summitMutedState() & 1 != 0,
              privateAudioTab.setTabMuted(false), core.siteMuted(page.address), page.sound.muted else { throw failure() }
        tabCommands(for: privateAudioTab, compact: false)["mute-all-tabs"]?()
        guard page.sound.muted, !page.sound.mutedByAll, mainPage.sound.mutedByAll, privateAudioTab.sound.mutedByAll,
              mainPage.view.summitMutedState() & 1 != 0, privateAudioTab.setTabMuted(false),
              privateAudioTab.setTabMuted(true) else { throw failure() }
        small.toggleAllTabSound()
        guard page.sound.muted, privateAudioTab.sound.muted, !privateAudioTab.sound.mutedByAll, !mainPage.sound.muted,
              mainPage.view.summitMutedState() & 1 == 0 else { throw failure() }
        print("Mute All Tabs preserved prior and later mutes across regular, private and small windows")
        close(privateAudioTab)
        select(mainPage)
        let unloaded = Tab(self, hidden: false)
        unloaded.address = page.address
        guard unloaded.sound.muted, unloaded.setTabMuted(false) else { throw failure() }
        unloaded.address = "https://example.org/"
        unloaded.address = page.address
        guard unloaded.sound.muted, core.unmuteHost("127.0.0.1", privateMode: false) else { throw failure() }
        BrowserProfile.shared.soundRulesChanged()
        guard !page.sound.siteMuted, !mainPage.sound.siteMuted, web.summitMutedState() & 1 == 0,
              !page.sound.muted, !mainPage.sound.muted else { throw failure() }
        print("Site mute verified across windows, navigation, private tabs and unloaded tabs")
        close(active)
        small.bringForward()
        _ = try await web.evaluateJavaScript("""
            document.body.innerHTML = '<a target="_blank" href="/tile/3" style="position:fixed;inset:0">Child</a>';
            true
            """)
        try await clickLink(in: web)
        let windows = BrowserProfile.shared
        try await wait("new small browsing context") {
            windows.browsers.contains { $0.smallWindow && $0 !== small && $0.nativeWindow != nil
                && $0.active.existingView?.title == "Page 3" }
        }
        guard let child = windows.browsers.first(where: { $0.smallWindow && $0 !== small }),
              child.tabs.count == 1, !child.keptAbove, core.windows.isEmpty, tabs == [start] else {
            throw failure()
        }
        child.close(child.active)
        try await wait("child close") { child.nativeWindow == nil }
        small.bringForward()
        page.open(address(4).absoluteString)
        try await wait("back history") { web.title == "Page 4" && web.canGoBack && !web.isLoading }
        _ = try await web.evaluateJavaScript("document.body.dataset.unsaved = 'small draft'")
        let document = page.document
        small.smallWindowCommand()
        try await wait("move to main") { small.nativeWindow == nil && web.window === self.nativeWindow }
        guard active === page, page.document == document, page.existingView === web, core.windows.count == 1,
              try await web.evaluateJavaScript("document.body.dataset.unsaved") as? String == "small draft",
              web.goBack() != nil else { throw CocoaError(.fileReadCorruptFile) }
        try await wait("Back after moving") { web.title == "Page 1" && !web.isLoading }
        close(page)
        let leader = newTab()
        leader.open(address(1).absoluteString)
        let host = leader.view
        try await wait("context menu page") { host.window != nil && host.title == "Page 1" && !host.isLoading }
        _ = try await host.evaluateJavaScript("""
            const frame = document.createElement('iframe');
            frame.style = 'position:fixed;inset:0;width:100%;height:100%;border:0';
            frame.srcdoc = '<a href="/tile/2" style="position:fixed;inset:0">First link</a>';
            document.body.replaceChildren(frame);
            true
            """)
        for _ in 0..<60 {
            if try await host.evaluateJavaScript("!!document.querySelector('iframe').contentDocument.links.length") as? Bool == true { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        func invoke(_ title: String, in items: [NSMenuItem]) throws {
            guard let item = items.first(where: { $0.title == title }), item.isEnabled,
                  let action = item.action, item.target != nil,
                  NSApp.sendAction(action, to: item.target, from: item) else {
                print("Missing link action", title, items.map(\.title))
                throw failure()
            }
        }
        print("Testing framed link menu")
        let first = try await linkMenu(in: host)
        guard first.filter({ $0.title == "Open Link in New Window" }).count == 1,
              first.contains(where: { $0.title == "Copy Link" }) else {
            print("Native menu conflict", first.map(\.title))
            throw failure()
        }
        try invoke("Open Link in Tiled Follower Tab", in: first)
        try await wait("new follower") { self.follower(of: leader)?.existingView?.title == "Page 2" }
        guard let target = follower(of: leader), active === leader, paneTabs.count == 2 else {
            throw failure()
        }
        _ = try await host.evaluateJavaScript("document.querySelector('iframe').contentDocument.links[0].href = '/tile/3'")
        print("Testing follower menu")
        let second = try await linkMenu(in: host)
        try invoke("Open Link in Follower Tile", in: second)
        try await wait("reuse follower") { target.existingView?.title == "Page 3" }
        leader.open(address(4).absoluteString)
        try await wait("menu invalidation") { host.title == "Page 4" && !host.isLoading }
        try invoke("Open Link in New Tab", in: second)
        guard active === leader, tabs.count == 3, follower(of: leader) === target else {
            throw failure()
        }
        close(target)
        close(leader)
        print("Native link menu verified frame target, follower creation and reuse, and stale action rejection")
        let origin = newTab(hidden: true)
        let secret = openSmallWindow(url: address(1))
        let privatePage = secret.active!
        let privateWeb = privatePage.view
        try await wait("private window") { privateWeb.window != nil && privateWeb.title == "Page 1" && !privateWeb.isLoading }
        _ = try await privateWeb.evaluateJavaScript("""
            document.body.innerHTML = '<a href="/tile/2" style="position:fixed;inset:0">Open in main</a>';
            true
            """)
        try await clickLink(in: privateWeb, modifiers: .command)
        try await wait("private background link") { self.tabs.last?.existingView?.title == "Page 2" }
        guard active === origin, tabs.count == 3, let linked = tabs.last, linked.hidden,
              linked.view.configuration.websiteDataStore === privateWeb.configuration.websiteDataStore,
              secret.tabs == [privatePage], privatePage.hidden, core.windows.isEmpty else {
            throw CocoaError(.fileReadNoPermission)
        }
        close(linked)
        print("Testing private link menu")
        let commands = try await linkMenu(in: privateWeb)
        guard commands.contains(where: { $0.title == "Open Link in Small Window" }),
              commands.contains(where: { $0.title == "Open Link in New Private Window" }),
              !commands.contains(where: { $0.title == "Open Link in New Window" || $0.title == "Open Link in Tiled Tab" }) else {
            print("Missing small-window commands in", commands.map(\.title))
            throw failure()
        }
        try invoke("Open Link in New Tab", in: commands)
        try await wait("private context link") { self.tabs.last?.existingView?.title == "Page 2" }
        guard active === origin, tabs.count == 3, let contextTab = tabs.last, contextTab.hidden,
              contextTab.view.configuration.websiteDataStore === privateWeb.configuration.websiteDataStore else {
            throw CocoaError(.fileReadNoPermission)
        }
        close(contextTab)
        close(origin)
        guard !active.hidden, !secret.transfer([privatePage], to: self) else { throw CocoaError(.fileReadNoPermission) }
        secret.smallWindowCommand()
        try await wait("new private main") {
            secret.nativeWindow == nil && privatePage.browser?.nativeWindow != nil &&
                privateWeb.window === privatePage.browser?.nativeWindow
        }
        guard let main = privatePage.browser, main.privateWindow, !main.smallWindow, main.tabs == [privatePage],
              tabs == [start], core.windows.isEmpty else { throw CocoaError(.fileReadNoPermission) }
        main.nativeWindow?.close()
        try await wait("private main close") { main.nativeWindow == nil }
        bringForward()
        print("Small windows verified focus, pin, session exclusion, new contexts, live move, history and private routing")
    }

    private func checkResponsiveDesign(port: UInt16) async throws {
        let start = active!
        let previous = lastViewport
        let page = newTab()
        let web = page.view
        defer {
            select(start)
            close(page)
            lastViewport = previous
        }
        func waitForPage(after old: UUID? = nil) async throws -> String {
            for _ in 0..<250 {
                if web.window != nil, web.title == "Viewport", page.canEnterViewport, !web.isLoading,
                   page.document != old, let agent = try? await web.evaluateJavaScript("""
                    navigator.userAgent === document.querySelector("p").textContent ? navigator.userAgent : ""
                    """) as? String, !agent.isEmpty { return agent }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Responsive page and request identity did not agree", web.title ?? "-", page.loading)
            throw CocoaError(.fileReadCorruptFile)
        }
        func verifySize(_ width: Int, _ height: Int) async throws {
            for _ in 0..<100 {
                if try await web.evaluateJavaScript("""
                    innerWidth === \(width) && innerHeight === \(height) &&
                    matchMedia('(width: \(width)px) and (height: \(height)px)').matches
                    """) as? Bool == true { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Responsive size mismatch", width, height, web.bounds)
            throw CocoaError(.fileReadCorruptFile)
        }
        lastViewport = SummitViewport()
        page.open("http://127.0.0.1:\(port)/viewport")
        let normal = try await waitForPage()
        let initial = page.document
        let full = web.bounds.size
        page.toggleViewport()
        let phone = try await waitForPage(after: initial)
        guard phone.contains("iPhone"), let preset = page.viewport,
              preset.width == 393, preset.height == 852, preset.userAgent == phone else {
            throw CocoaError(.fileReadCorruptFile)
        }
        let loaded = page.document
        guard let phoneIndex = SummitViewport.agents().indices.first(where: {
            preset.choosingAgent($0).sized(247, 173).userAgent == phone
        }) else { throw CocoaError(.fileReadCorruptFile) }
        let custom = preset.choosingAgent(phoneIndex).sized(247, 173)
        guard custom.device == -1, custom.userAgent == phone, custom.sized(0, 9999).height == 8192,
              custom.sized(0, 9999).width == 50, preset.sized(852, 393).device == preset.device else {
            throw CocoaError(.fileReadCorruptFile)
        }
        page.applyViewport(custom)
        try await verifySize(247, 173)
        page.applyViewport(custom.sized(173, 247))
        try await verifySize(173, 247)
        select(start)
        guard start.viewport == nil, lastViewport.width == 173, !page.canEnterViewport else {
            throw CocoaError(.fileReadCorruptFile)
        }
        select(page)
        try await verifySize(173, 247)
        guard page.document == loaded else { throw CocoaError(.fileReadCorruptFile) }
        page.toggleViewport()
        let restored = try await waitForPage(after: loaded)
        guard normal == restored, page.viewport == nil else { throw CocoaError(.fileReadCorruptFile) }
        try await verifySize(Int(full.width), Int(full.height))
        _ = try await web.evaluateJavaScript("document.forms[0].submit()")
        for _ in 0..<250 {
            if web.title == "Viewport form result" && page.postPage && page.canEnterViewport { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard page.postPage, page.canEnterViewport else { throw CocoaError(.fileReadUnknown) }
        let result = page.document
        page.toggleViewport()
        try await verifySize(173, 247)
        page.toggleViewport()
        try await verifySize(Int(full.width), Int(full.height))
        guard page.document == result, resend == nil, !web.isLoading else { throw CocoaError(.fileReadNoPermission) }
        print("Responsive Design verified request and page agents, media queries, rotation, tab isolation, exit and POST")
    }

    private func checkInspector(port: UInt16) async throws {
        let start = active!
        let page = newTab()
        defer {
            if tabs.contains(page) {
                select(start)
                close(page)
            }
            bringForward()
        }
        try await inspectPage(page, returningTo: start, port: port)
        let retained = { [weak web = page.existingView] in web != nil }
        // Queue an earlier round trip through the same content processes.
        // The tab must detach immediately but its view must outlive this reply.
        var aliveAtReply: Bool?
        page.existingView?.pauseAllMediaPlayback { aliveAtReply = retained() }
        close(page)
        guard page.existingView == nil else { throw CocoaError(.fileReadUnknown) }
        for _ in 0..<100 {
            if aliveAtReply != nil, !retained() { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard aliveAtReply == true, !retained() else {
            print("Inspector release check failed. Alive at reply:", aliveAtReply as Any, "still alive:", retained())
            throw CocoaError(.fileReadUnknown)
        }
        print("Local Web Inspector opened without remote inspection, protected its tab and released the view after disconnect")
    }

    private func inspectPage(_ page: Tab, returningTo start: Tab, port: UInt16) async throws {
        let web = page.view
        web.isInspectable = false // Exercise the Release configuration.
        page.open("http://127.0.0.1:\(port)/tile/1")
        for _ in 0..<240 {
            if web.window != nil, web.title == "Page 1", page.canExport { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard page.canInspect, page.canExport, let inspector = web.summitInspector,
              !inspector.isConnected, web.summitMainFrame != nil else { throw CocoaError(.fileReadUnknown) }
        let document = page.document
        page.inspect(.source)
        for _ in 0..<300 {
            if inspector.isVisible { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard inspector.isVisible, inspector.isConnected, !web.isInspectable, page.document == document else {
            print("Local inspector failed to show the main resource", inspector.isVisible, inspector.isConnected)
            throw CocoaError(.fileReadCorruptFile)
        }
        let parent = web.superview
        guard let parent, parent.window != nil else { throw CocoaError(.fileReadUnknown) }
        page.inspect(.console)
        select(start)
        for _ in 0..<100 {
            if web.window == nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard !page.canInspect, !canUnload(page) else { throw CocoaError(.fileReadCorruptFile) }
        select(page)
        for _ in 0..<100 {
            if web.window != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard web.window != nil, web.superview === parent, inspector.isConnected, inspector.isVisible else {
            print("Inspector or inspected page lost its host across a tab switch")
            throw CocoaError(.fileReadCorruptFile)
        }
        inspector.close()
        select(start)
        for _ in 0..<100 {
            if !inspector.isConnected && canUnload(page) { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard !inspector.isConnected, canUnload(page) else { throw CocoaError(.fileReadCorruptFile) }
    }

    private func checkWindowTransfers(port: UInt16) async throws {
        func waitFor(_ label: String, _ condition: () -> Bool) async throws {
            for _ in 0..<300 {
                if condition() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Window transfer timed out waiting for " + label)
            throw CocoaError(.fileReadUnknown)
        }

        func page(_ index: Int) -> Tab {
            let configuration = WKWebViewConfiguration()
            configuration.websiteDataStore = .nonPersistent()
            let tab = newTab(configuration: configuration)
            tab.load(URLRequest(url: URL(string: "http://127.0.0.1:\(port)/tile/\(index)")!))
            return tab
        }

        guard let originalWindow = nativeWindow, let start = active, requestWindow != nil else {
            throw CocoaError(.fileReadUnknown)
        }
        let a = page(1), b = page(2), c = page(3)
        try await waitFor("three local pages") { [a, b, c].allSatisfy { !$0.view.isLoading && $0.view.title != nil } }
        let web = b.view
        customize(b, name: "Document in progress", icon: "📝")
        b.load(URLRequest(url: URL(string: "http://127.0.0.1:\(port)/tile/4")!))
        try await waitFor("back history") { web.canGoBack && web.title == "Page 4" && !web.isLoading }
        _ = try await web.evaluateJavaScript("document.body.dataset.unsaved = 'draft'")
        let store = web.configuration.websiteDataStore
        let document = b.document
        add(a, to: 0, title: "Stay")
        add(b, to: layout.groupOf(a.number))
        tile([a, b], as: "side-by-side")
        select(b)
        try await waitFor("original split") { web.window === originalWindow && a.view.window === originalWindow }
        // Reproduce completion with no focus change. File and Edit observe
        // Browser, so a change sent by Tab alone leaves their items disabled.
        b.loading = true
        guard !b.canExport else { throw CocoaError(.fileReadUnknown) }
        var menuUpdated = false
        let observation = objectWillChange.sink { if b.canExport { menuUpdated = true } }
        b.webView(web, didFinish: nil)
        observation.cancel()
        guard menuUpdated else { throw CocoaError(.fileReadUnknown) }
        var repeats = 0
        let repeated = b.objectWillChange.sink { repeats += 1 }
        b.webView(web, didFinish: nil)
        repeated.cancel()
        guard repeats == 0 else {
            print("Unchanged WebKit state published \(repeats) tab changes")
            throw CocoaError(.fileReadUnknown)
        }
        print("WebKit completion updated menu validation without republishing unchanged tab state")
        let html = try await b.exportPage(.html)
        let text = try await b.exportPage(.txt)
        let archive = try await b.exportPage(.archive)
        let pdf = try await b.exportPage(.pdf)
        guard String(decoding: html, as: UTF8.self).contains("<h1>Page 4</h1>"),
              String(decoding: text, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines) == "Page 4",
              let contents = try PropertyListSerialization.propertyList(from: archive, format: nil) as? [String: Any],
              let resource = contents["WebMainResource"] as? [String: Any],
              resource["WebResourceURL"] as? String == b.address,
              PDFDocument(data: pdf)?.string?.contains("Page 4") == true, !a.canExport else {
            throw CocoaError(.fileReadCorruptFile)
        }
        print("Verified web archive main resource, HTML, text and PDF for the focused pane")
        try await checkCapture(b)
        _ = try await web.evaluateJavaScript("getSelection().selectAllChildren(document.querySelector('h1'))")
        guard await b.highlightedLink() == b.address + "#:~:text=Page%204" else { throw CocoaError(.fileReadCorruptFile) }
        guard await b.useSelection(jump: false), b.findText == "Page 4", await b.useSelection(jump: true),
              a.findText.isEmpty else { throw CocoaError(.fileReadCorruptFile) }
        _ = try await web.evaluateJavaScript("getSelection().removeAllRanges()")
        guard await b.highlightedLink() == nil else { throw CocoaError(.fileReadCorruptFile) }
        print("Generated a text fragment for the selected heading and rejected an empty selection")
        _ = try await web.evaluateJavaScript("""
            const draft = document.createElement("textarea");
            draft.id = "draft";
            draft.value = "pine Pine alpine pine";
            document.body.append(draft);
            draft.focus();
            draft.setSelectionRange(0, 4);
            """)
        beginReplacing()
        guard let editor = pageEditor else { throw CocoaError(.fileReadUnknown) }
        try await waitFor("active field") { !editor.busy }
        guard editor.ready, editor.query == "pine" else { throw CocoaError(.fileReadUnknown) }
        editor.matchCase = true
        editor.wholeWord = true
        editor.replacement = "oak"
        editor.start(.replaceAll)
        try await waitFor("Replace All") { !editor.busy }
        let draft = "document.querySelector('#draft')"
        guard editor.canUndo, editor.replaced == 2,
              try await web.evaluateJavaScript(draft + ".value") as? String == "oak Pine alpine oak" else {
            print("Unexpected replacement result", editor.status, editor.replaced)
            throw CocoaError(.fileReadCorruptFile)
        }
        editor.start(.undoAll)
        try await waitFor("Undo Replace All") { !editor.busy }
        guard try await web.evaluateJavaScript(draft + ".value") as? String == "pine Pine alpine pine" else {
            throw CocoaError(.fileReadCorruptFile)
        }
        editor.close()
        _ = try await web.evaluateJavaScript("""
            const secret = document.createElement("input");
            secret.type = "password";
            secret.value = "fixture";
            document.body.append(secret);
            secret.focus();
            secret.select();
            """)
        beginReplacing()
        try await waitFor("protected field") { pageEditor?.busy == false }
        guard pageEditor?.ready == false, pageEditor?.query.isEmpty == true,
              !(await b.useSelection(jump: false)), b.findText == "Page 4" else { throw CocoaError(.fileReadNoPermission) }
        pageEditor?.close()
        _ = try await web.evaluateJavaScript(draft + ".focus()")
        beginReplacing()
        try await waitFor("reopened replace bar") { pageEditor?.ready == true }
        print("Selection, jump, whole-word and case-sensitive replacements, undo and password exclusion passed")
        moveToNewWindow(b)
        try await waitFor("new native window") {
            b.browser !== self && b.browser?.nativeWindow != nil && web.window === b.browser?.nativeWindow
        }
        guard let other = b.browser, other.nativeWindow !== originalWindow, other.active === b, other.tabs == [b],
              active === a, paneTabs.isEmpty, other.layout.groupOf(b.number) == 0,
              web === b.existingView, web.configuration.websiteDataStore === store, b.document == document,
              try await web.evaluateJavaScript("document.body.dataset.unsaved") as? String == "draft" else {
            throw CocoaError(.fileReadCorruptFile)
        }
        guard pageEditor == nil, other.pageEditor == nil, !editor.current,
              try await web.evaluateJavaScript(draft + ".value") as? String == "pine Pine alpine pine" else {
            throw CocoaError(.fileReadCorruptFile)
        }
        print("Live move retained document, unsaved edits and store, selected the neighboring pane")
        let elsewhere = URL(string: b.address)!
        core.switchToOpen = "window"
        guard !goToOpenTab(elsewhere, container: b.container) else { throw CocoaError(.fileReadNoPermission) }
        core.switchToOpen = "all"
        guard goToOpenTab(elsewhere, container: b.container), b.document == document, other.active === b,
              web === b.existingView else { throw CocoaError(.fileReadUnknown) }
        let hidden = newTab(hidden: true)
        guard !goToOpenTab(elsewhere, container: b.container),
              !transfer([hidden], to: other), !other.transfer([b], to: self),
              hidden.browser === self && b.browser === other else { throw CocoaError(.fileReadNoPermission) }
        core.switchToOpen = "off"
        close(hidden)
        select(a)
        guard other.dropped([TabDrag(id: c.dragID)], on: b, stripPosition: 0.9), c.browser === other,
              other.tabs == [b, c], active === a else { throw CocoaError(.fileReadUnknown) }
        other.add(b, to: 0, title: "Work")
        let group = other.layout.groupOf(b.number)
        other.add(c, to: group)
        other.add(c, to: 0, title: "Drafts", parent: group)
        other.layout.collapse(group, state: true)
        other.layoutChanged()
        let placeholder = other.newTab(background: true)
        other.tile([b, c], as: "side-by-side")
        other.select(c)
        let drag = StripDrop.group(other.groupDrag(group))
        guard dropOnStrip([drag], target: a, position: 1), active === c, paneTabs == [b, c],
              other.tabs == [placeholder], !dropOnStrip([drag], target: a, position: 0),
              layout.groups(tabs.numbers).contains(where: { $0.path == "Work" && $0.collapsed }) else {
            throw CocoaError(.fileReadUnknown)
        }
        try await waitFor("group moved with both views") { web.window === originalWindow && c.view.window === originalWindow }
        guard web === b.existingView, web.configuration.websiteDataStore === store, b.document == document,
              try await web.evaluateJavaScript(draft + ".value") as? String == "pine Pine alpine pine",
              other.dropOnStrip([.group(groupDrag(layout.groupOf(b.number)))], target: placeholder, position: 0),
              other.active === c, other.paneTabs == [b, c], other.tabs == [b, c, placeholder] else {
            throw CocoaError(.fileReadCorruptFile)
        }
        try await waitFor("group returned") { web.window === other.nativeWindow && c.view.window === other.nativeWindow }
        other.close(placeholder)
        select(a)
        print("Group transfer verified both live panes, draft, active tab, nested groups, folded state and cookie store")
        guard core.windows.count == 2 else { throw CocoaError(.fileReadUnknown) }
        mergeWindows()
        try await waitFor("merge") { other.nativeWindow == nil && b.browser === self && c.browser === self }
        guard active === a, tabs.contains(b), tabs.contains(c), b.tabName == "Document in progress",
              b.tabIcon == "📝", b.document == document, web === b.existingView,
              layout.groups(tabs.numbers).contains(where: { $0.path == "Work / Drafts" }),
              core.windows.count == 1, core.windows[0].tabs.count == 3 else { throw CocoaError(.fileReadCorruptFile) }
        select(b)
        try await waitFor("reattached page") { web.window === originalWindow }
        guard try await web.evaluateJavaScript("document.body.dataset.unsaved") as? String == "draft",
              web.goBack() != nil else { throw CocoaError(.fileReadCorruptFile) }
        try await waitFor("working Back after merge") { web.title == "Page 2" && !web.isLoading }
        select(start)
        for tab in [a, b, c] { close(tab) }
        guard tabs == [start], core.windows.isEmpty else { throw CocoaError(.fileReadCorruptFile) }
        print("Window merge retained nested groups, selection, name, icon and working back history")
        let downloading = newTab(hidden: true)
        let download = URL(string: "http://127.0.0.1:\(port)/move-download")!
        downloading.load(URLRequest(url: download))
        try await waitFor("private download to start") { visibleTransfers.count == 1 }
        moveToNewWindow(downloading)
        try await waitFor("private transfer") {
            downloading.browser !== self && downloading.browser?.visibleTransfers.count == 1
        }
        guard let destination = downloading.browser, destination.privateWindow, transfers.isEmpty,
              !active.hidden, destination.newTab().hidden, core.windows.isEmpty else {
            throw CocoaError(.fileReadNoPermission)
        }
        destination.close(destination.active)
        _ = try await URLSession.shared.data(from: URL(string: "http://127.0.0.1:\(port)/finish-move")!)
        try await waitFor("private download to finish in the new window") { !destination.downloads.isEmpty }
        guard let file = destination.downloads.first, file.lastPathComponent == "moved.bin",
              try Data(contentsOf: file) == Data(String(repeating: "Summit", count: 8192).utf8),
              core.downloadNames().isEmpty, downloads.isEmpty else { throw CocoaError(.fileReadCorruptFile) }
        destination.panel = nil
        let local = newTab(hidden: true)
        mergeWindows()
        guard active === local, downloading.browser === self, downloads == [file], core.windows.isEmpty else {
            throw CocoaError(.fileReadNoPermission)
        }
        close(downloading)
        close(local)
        guard tabs == [start], downloads.isEmpty else { throw CocoaError(.fileReadUnknown) }
        print("Private transfer kept active download, isolated new tabs and excluded private session data")
    }

    private func checkPinnedTabs(port: UInt16) async throws {
        let start = active!
        let policy = core.pinnedClose
        let base = "http://127.0.0.1:\(port)/tile/"
        let tab = newTab()
        func arrived(_ number: Int) async throws {
            for _ in 0..<300 {
                if tab.existingView?.title == "Page \(number)", !tab.loading,
                   tab.existingView?.isLoading == false { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Pinned tab expected \(number), got \(tab.label), \(tab.failure ?? "no failure")")
            throw CocoaError(.fileReadUnknown)
        }
        tab.open(base + "1")
        try await arrived(1)
        pin(tab, favorite: false)
        let id = tab.pinID
        defer {
            core.pinnedClose = policy
            select(start)
            for item in tabs where item !== start { close(item) }
            if !id.isEmpty { pinChanged(core.unpin(id)) }
            clearHistory()
        }
        guard let pin = savedPin(tab) else { throw CocoaError(.fileReadCorruptFile) }
        core.pinnedClose = "reset"
        _ = try await tab.view.evaluateJavaScript("""
            const link = document.createElement('a');
            link.style.cssText = 'display:block;position:fixed;inset:0';
            link.href = 'http://localhost:\(port)/tile/4';
            document.body.appendChild(link);
            document.title = '(12) Inbox';
            """)
        for _ in 0..<200 {
            if tab.title == "(12) Inbox", tab.existingView?.window != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard let label = core.pinLabel(id, title: tab.title), label.title == "Inbox", label.count == 12 else {
            print("Pin title did not reflect unread count")
            throw CocoaError(.fileReadCorruptFile)
        }
        try await clickLink(in: tab.view)
        for _ in 0..<200 {
            // WebKit's title can arrive before the tab observer publishes it.
            if active !== tab, active.existingView?.title == "Page 4", active.title == "Page 4" { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard active !== tab, active !== start, active.existingView?.title == "Page 4",
              active.title == "Page 4", active.pinID.isEmpty,
              active.container == tab.container, tab.address == pin.page.address else {
            print("Cross-site pin check failed, new tab=\(active !== tab && active !== start), "
                  + "view title=\(active.existingView?.title == "Page 4"), tab title=\(active.title == "Page 4"), "
                  + "unpinned=\(active.pinID.isEmpty), same container=\(active.container == tab.container), "
                  + "pin unchanged=\(tab.address == pin.page.address)")
            throw CocoaError(.fileReadCorruptFile)
        }
        userClose(active)
        select(tab)
        _ = try await tab.view.evaluateJavaScript("link.href='/tile/2';")
        try await clickLink(in: tab.view)
        try await arrived(2)
        print("Pinned link stayed on site, opened another site beside it and showed the live unread count")
        let other = newTab(source: tab, background: true)
        other.open(base + "3")
        tile([tab, other], as: "side-by-side")
        guard paneTabs.contains(tab), paneTabs.contains(other) else {
            print("Could not tile the pinned tab")
            throw CocoaError(.fileReadUnknown)
        }
        userClose(tab)
        guard active !== tab, paneTabs.isEmpty, tab.unloaded, tab.existingView == nil,
              tab.address == pin.page.address, savedPin(tab) != nil else {
            print("Closing the pin did not leave the split and reset its address")
            throw CocoaError(.fileReadCorruptFile)
        }
        openPin(pin)
        try await arrived(1)
        guard active === tab, !tab.view.canGoBack else { throw CocoaError(.fileReadUnknown) }
        tab.open(base + "2")
        try await arrived(2)
        core.pinnedClose = "unload"
        userClose(tab)
        guard tab.unloaded, tab.address == base + "2" else { throw CocoaError(.fileReadCorruptFile) }
        select(tab)
        try await arrived(2)
        let live = tab.view
        separateFromPin(tab)
        guard active === tab, tab.pinID.isEmpty, live === tab.existingView, live.canGoBack,
              let replacement = tabs.first(where: { $0.pinID == id }), replacement.unloaded,
              replacement.address == base + "1", replacement.existingView == nil else {
            print("Separating the pin did not preserve the original view and back list")
            throw CocoaError(.fileReadCorruptFile)
        }
        guard changePin(pin, name: "News", address: base + "3"), replacement.unloaded,
              replacement.address == base + "3", replacement.existingView == nil,
              tab.view === live, tab.address == base + "2", !changePin(pin, name: "Stale", address: base + "4") else {
            print("Pin edit lost the current page, missed a dormant pin or accepted a stale edit")
            throw CocoaError(.fileReadCorruptFile)
        }
        userClose(replacement)
        guard !tabs.contains(replacement), core.pins.contains(where: { $0.page.pinID == id }) else {
            throw CocoaError(.fileReadUnknown)
        }
        core.pinnedClose = "close"
        openPin(pin)
        let reopened = active!
        userClose(reopened)
        guard !tabs.contains(reopened), core.pins.contains(where: { $0.page.pinID == id }) else {
            throw CocoaError(.fileReadUnknown)
        }
        print("Pinned tabs reset out of a split, unloaded in place, separated with history and survived closing")
    }

    private func checkTabActions(port: UInt16) async throws {
        let start = active!
        let previouslyClosed = canReopen
        let left = newTab(hidden: true)
        let middle = newTab(hidden: true)
        let right = newTab(hidden: true)
        defer {
            select(start)
            for tab in tabs where tab !== start { close(tab) }
        }
        let base = "http://127.0.0.1:\(port)/tile/"
        left.open(base + "1")
        middle.open(base + "2")
        right.open(base + "1")
        for _ in 0..<300 {
            if [left, middle, right].allSatisfy({ canUnload($0) || ($0 === active && !$0.loading) }),
               [left, middle, right].map({ $0.existingView?.title }) == ["Page 1", "Page 2", "Page 1"] { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard batchTargets(.left, at: middle) == [left], batchTargets(.right, at: middle) == [right],
              batchTargets(.others, at: middle) == [left, right],
              batchTargets(.duplicates, at: right) == [left] else { throw CocoaError(.fileReadCorruptFile) }
        let choices = tabCommands(for: right, compact: false)
        guard choices["pin-tab"] == nil, choices["move-to-space"] == nil, choices["new-space"] == nil,
              choices["space-1"] == nil, choices["new-pin-folder"] == nil, choices["close-other-tabs"] != nil,
              choices["unload-tab"] != nil, replacementForUnload(right) === middle,
              tabCommands(for: middle, compact: false).isEmpty,
              addressCommands("Close Duplicate Tabs", for: right, compact: false).first?.identifier == "close-duplicate-tabs"
        else { throw CocoaError(.fileReadNoPermission) }
        let stale = TabBatch(.left, middle, [left])
        await applyBatch(TabBatch(.unload, right, [left]))
        guard left.unloaded, left.existingView == nil else { throw CocoaError(.fileReadUnknown) }
        await applyBatch(stale)
        guard tabs.contains(left) else { throw CocoaError(.fileReadNoPermission) }
        await applyBatch(TabBatch(.duplicates, right, batchTargets(.duplicates, at: right)))
        guard tabs == [start, middle, right] else { throw CocoaError(.fileReadCorruptFile) }
        let others = TabBatch(.others, middle, batchTargets(.others, at: middle))
        let late = newTab(hidden: true, background: true)
        await applyBatch(others)
        guard tabs == [start, middle, late], active === middle, canReopen == previouslyClosed, recentClose == nil,
              core.windows.isEmpty else { throw CocoaError(.fileReadNoPermission) }
        duplicate(middle)
        guard tabs.count == 4, tabs[2] === active, active.hidden, active.address == middle.address,
              tabs[3] === late else { throw CocoaError(.fileReadCorruptFile) }
        // Deferred regular pages in another store must not match a pin
        // with exactly the same address.
        let saved = SummitPage(address: base + "2", title: "Page 2")
        saved.space = start.space
        let pin = Tab(self, restored: saved)
        pin.pinID = "fixture"
        let other = Tab(self, restored: saved)
        other.container = pin.container + 1
        tabs.append(contentsOf: [pin, other])
        guard batchTargets(.duplicates, at: pin).isEmpty,
              !batchTargets(.others, at: other).contains(pin) else { throw CocoaError(.fileReadNoPermission) }
        other.container = pin.container
        guard batchTargets(.duplicates, at: pin) == [other] else { throw CocoaError(.fileReadUnknown) }
        tabs.removeAll { $0 === pin || $0 === other }
        print("Tab actions preserved regular, changed and newly opened tabs, unloaded a page and closed its duplicate")
    }
    #endif

    #if os(macOS)
    private func checkSubmittedFocus(port: UInt16) async throws {
        let start = active!
        defer { select(start) }
        // AppKit can begin editing before SwiftUI's focus binding catches
        // up. Submit as soon as the field editor is available, repeatedly.
        for index in 1...4 {
            let tab = newTab(hidden: true)
            defer { close(tab) }
            for _ in 0..<100 {
                if (nativeWindow?.firstResponder as? NSTextView)?.isFieldEditor == true { break }
                try await Task.sleep(for: .milliseconds(20))
            }
            guard (nativeWindow?.firstResponder as? NSTextView)?.isFieldEditor == true else {
                print("The address field did not receive focus on attempt \(index)")
                throw CocoaError(.fileReadUnknown)
            }
            submitAddress("http://127.0.0.1:\(port)/tile/\(index)")
            for _ in 0..<200 {
                if tab.view.title == "Page \(index)", !tab.loading, nativeWindow?.firstResponder === tab.view { break }
                try await Task.sleep(for: .milliseconds(25))
            }
            guard tab.view.title == "Page \(index)", !tab.loading, nativeWindow?.firstResponder === tab.view,
                  !focusAddress else {
                print("Address handoff failed on attempt \(index), address \(focusAddress), attached \(tab.view.window === nativeWindow)")
                throw CocoaError(.fileReadUnknown)
            }
        }
        print("Address submission focused four consecutive new web views")
    }
    #endif

    #if os(iOS)
    private func checkMobileFind(port: UInt16) async throws {
        let original = active!
        let tab = newTab(hidden: true)
        let web = tab.view
        defer { select(original); close(tab) }
        func wait(_ step: String, _ ready: () -> Bool) async throws {
            for _ in 0..<200 {
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Find failed", step, finding, web.findInteraction?.activeFindSession?.resultCount ?? -1)
            throw CocoaError(.fileReadUnknown)
        }
        tab.open("http://127.0.0.1:\(port)/find")
        try await wait("load") {
            web.window?.isKeyWindow == true && web.title == "On the trail" && !web.isLoading
                && UIApplication.shared.applicationState == .active
        }
        print("Opening the Find navigator")
        startFind()
        try await wait("open") { finding && web.findInteraction?.activeFindSession != nil }
        guard let find = web.findInteraction, let session = find.activeFindSession else {
            throw CocoaError(.fileReadUnknown)
        }
        print("Searching visible text and stepping through matches")
        session.performSearch(query: "ridge", options: nil)
        try await wait("visible text") { session.resultCount == 2 }
        if session.highlightedResultIndex == NSNotFound { find.findNext() }
        try await wait("highlight") { (0..<2).contains(session.highlightedResultIndex) }
        let first = session.highlightedResultIndex
        find.findNext()
        try await wait("next") { session.highlightedResultIndex == 1 - first }
        find.findPrevious()
        try await wait("previous") { session.highlightedResultIndex == first }
        print("Checking Find dismissal on navigation and tab change")
        tab.open("http://127.0.0.1:\(port)/tile/2")
        try await wait("navigation") { web.title == "Page 2" && !web.isLoading && web.findInteraction == nil }
        startFind()
        try await wait("new page") { finding && web.findInteraction?.activeFindSession != nil }
        select(original)
        guard !finding, web.findInteraction == nil else { throw CocoaError(.fileReadNoPermission) }
        print("Find on Page verified visible matches, next, previous, navigation and tab switch")
    }

    private func checkMobileCapture(port: UInt16) async throws {
        let start = active!
        let tab = newTab(hidden: true)
        let web = tab.view
        defer {
            captureTask?.cancel()
            captured = nil
            select(start)
            close(tab)
        }
        func wait(_ step: String, _ ready: () -> Bool) async throws {
            for _ in 0..<300 {
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Mobile capture timed out at \(step), \(notice ?? "-")")
            throw CocoaError(.fileReadUnknown)
        }
        func commands(_ text: String) -> [String] {
            addressCommands(text, for: tab, compact: true).map(\.identifier)
        }
        guard !commands("capture").contains("capture-page"), commands("history").contains("show-history"),
              commands("private").contains("new-private-window"), !commands("extensions").contains("extensions"),
              commands("new doc").contains("https://doc.new"), commands("42 * 3") == ["="] else {
            print("Unexpected commands for a private new tab")
            throw CocoaError(.fileReadNoPermission)
        }
        tab.open("http://127.0.0.1:\(port)/history/1")
        try await wait("load") { web.window != nil && web.title == "History 1" && tab.canExport }
        // Exercise the menu with the address keyboard up. A direct capture
        // after preview dismissal should have the same unobstructed height.
        focusAddress = true
        try await Task.sleep(for: .milliseconds(500))
        guard Set(commands("capture")) == ["capture-page", "capture-visible"],
              commands("copy address").contains("copy-address"), commands("pdf").contains("save-pdf"),
              commands("https://example.org/").isEmpty else {
            print("Unexpected page commands", commands("capture"), commands("copy address"), commands("pdf"))
            throw CocoaError(.fileReadCorruptFile)
        }
        print("Mobile commands verified new tab, private exclusions, calculator, quick create and page actions")
        _ = try await web.evaluateJavaScript("""
            document.body.innerHTML = '<header>Top</header>';
            document.body.style.cssText = 'margin:0;height:3600px;background:linear-gradient(red 500px,lime 500px,lime 2800px,blue 2800px)';
            document.querySelector('header').style.cssText = 'position:fixed;top:0';
            scrollTo(0, 800);
            """)
        // WebKit and the enclosing UIScrollView commit a scroll on different
        // frames. Require both to settle, including after reattaching the tab.
        func restored(_ step: String) async throws {
            var last = ""
            var settled = false
            for _ in 0..<60 {
                try await Task.sleep(for: .milliseconds(50))
                let answer = try await web.evaluateJavaScript("""
                    [scrollY, getComputedStyle(document.querySelector('header')).position]
                    """) as? [Any]
                let scroll = web.scrollView
                let y = scroll.contentOffset.y + scroll.adjustedContentInset.top
                last = "DOM \(String(describing: answer)), native y \(y), bounds \(web.bounds)"
                if web.window != nil, let top = answer?.first as? NSNumber, abs(top.doubleValue - 800) < 2,
                   abs(y - 800) < 2, answer?.last as? String == "fixed" {
                    if settled { return }
                    settled = true
                } else { settled = false }
            }
            print("Mobile capture failed at \(step): \(last)")
            throw CocoaError(.fileReadUnknown)
        }
        try await restored("setup")
        func check(_ image: CGImage, fraction: CGFloat, channel: Int) throws {
            let x = image.width / 2, y = Int(CGFloat(image.height) * fraction)
            var pixel = [UInt8](repeating: 0, count: 4)
            let valid = pixel.withUnsafeMutableBytes { buffer -> Bool in
                guard let crop = image.cropping(to: CGRect(x: x, y: y, width: 1, height: 1)),
                      let context = CGContext(data: buffer.baseAddress, width: 1, height: 1, bitsPerComponent: 8,
                        bytesPerRow: 4, space: CGColorSpaceCreateDeviceRGB(),
                        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
                context.draw(crop, in: CGRect(x: 0, y: 0, width: 1, height: 1))
                return true
            }
            guard valid, pixel[channel] > 200, pixel[(channel + 1) % 3] < 70, pixel[(channel + 2) % 3] < 70 else {
                print("Capture row \(y) of \(image.height) expected channel \(channel), got \(pixel)")
                throw CocoaError(.fileReadCorruptFile)
            }
        }
        guard let root = web.window?.rootViewController else { throw CocoaError(.fileReadUnknown) }
        capture(.visible)
        guard !focusAddress, capturingFromAddress, !commands("capture").contains("capture-visible") else {
            throw CocoaError(.fileReadUnknown)
        }
        try await wait("preview") { captured != nil && captureTask == nil }
        guard !capturingFromAddress else { throw CocoaError(.fileReadUnknown) }
        let previewHeight = captured?.image.height ?? 0
        try await wait("present preview") { root.presentedViewController != nil }
        try await Task.sleep(for: .milliseconds(450))
        captured = nil
        try await wait("dismiss preview") { root.presentedViewController == nil }
        try await restored("preview")
        let visible = try await tab.picture(.visible)
        guard visible.filename == "Private page.png", visible.privatePage,
              abs(CGFloat(visible.image.width) - web.bounds.width * web.traitCollection.displayScale) <= 2,
              try visible.png().starts(with: [137, 80, 78, 71]) else { throw CocoaError(.fileReadCorruptFile) }
        try check(visible.image, fraction: 0.5, channel: 1)
        try await restored("visible")
        guard previewHeight == visible.image.height else {
            print("Visible capture changed height after address entry: \(visible.image.height) to \(previewHeight)")
            throw CocoaError(.fileReadCorruptFile)
        }
        let full = try await tab.picture(.full)
        guard abs(CGFloat(full.image.height) - 3600 * web.traitCollection.displayScale) <= 2,
              let preview = full.thumbnail(), preview.height == 2048 else {
            print("Mobile capture size \(full.image.width) × \(full.image.height)")
            throw CocoaError(.fileReadCorruptFile)
        }
        try check(full.image, fraction: 0.05, channel: 0)
        try check(full.image, fraction: 0.5, channel: 1)
        try check(full.image, fraction: 0.95, channel: 2)
        try await restored("full")
        _ = try await web.evaluateJavaScript("document.body.style.height='35000px'")
        capture(.full)
        try await wait("partial warning") { capturePrompt != nil }
        capturePrompt?.allowed = false
        try await wait("declined") { captureTask == nil }
        guard captured == nil, capturePrompt == nil else { throw CocoaError(.fileReadNoPermission) }
        try await restored("declined")
        capture(.full)
        try await wait("scroll before cancellation") { web.scrollView.contentOffset.y > 1000 }
        select(start)
        try await wait("tab switch") { captureTask == nil }
        guard captured == nil, capturePrompt == nil else { throw CocoaError(.fileReadUnknown) }
        select(tab)
        try await restored("tab switch")
        print("Mobile capture verified private PNG, visible and full colors, thumbnail, truncation prompt, cancellation and scroll")
    }

    private func checkPrinting(port: UInt16) async throws {
        let original = active!
        let page = newTab(hidden: true)
        let web = page.view
        var previews = 0
        var valid = false
        defer {
            MobilePrintJob.inspectPreview = nil
            select(original)
            close(page)
        }
        let expected = CGSize(width: 792, height: 612)
        MobilePrintJob.inspectPreview = { controller, paper in
            previews += 1
            valid = paper == expected && controller.printInfo?.jobName == "Private page"
                && controller.printInfo?.orientation == .landscape
                && (controller.printFormatter as? UIViewPrintFormatter)?.view === web
                && controller.printFormatter?.perPageContentInsets.left == 36
        }
        page.open("http://127.0.0.1:\(port)/print")
        for _ in 0..<300 {
            if web.window != nil, web.title == "Trip / Plan", page.canExport { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard page.canExport, MobilePrintJob.jobName(page) == "Private page" else {
            print("Print fixture was not ready")
            throw CocoaError(.fileReadUnknown)
        }
        if UIPrintInteractionController.isPrintingAvailable {
            for _ in 0..<100 {
                if previews > 0 { break }
                try await Task.sleep(for: .milliseconds(50))
            }
            guard previews == 1, valid else {
                print("Expected one print request on load", previews, valid)
                throw CocoaError(.fileReadCorruptFile)
            }
            _ = try await web.evaluateJavaScript("window.print()")
            try await Task.sleep(for: .milliseconds(200))
            guard previews == 1, valid else {
                print("Print request failed or repeated", previews, valid, web.window?.isKeyWindow == true)
                throw CocoaError(.fileReadCorruptFile)
            }
        }
        let hint = try await web.evaluateJavaScript(SummitCore.paperScript(), in: nil, contentWorld: .defaultClient)
        let size = SummitCore.paperSize(hint as? String ?? "", fallback: CGSize(width: 595, height: 842))
        guard size == expected, let data = MobilePrintJob.pdf(web, size: size),
              let pdf = PDFDocument(data: data) else {
            print("Print paper or PDF failed", size, hint ?? "-")
            throw CocoaError(.fileReadCorruptFile)
        }
        guard pdf.pageCount == 2, pdf.page(at: 0)?.bounds(for: .mediaBox).size == size,
              pdf.page(at: 0)?.string?.contains("North") == true,
              pdf.page(at: 1)?.string?.contains("South") == true,
              pdf.string?.contains("ScreenOnly") == false else {
            print("Expected two landscape sheets with text", pdf.pageCount, pdf.string ?? "-")
            throw CocoaError(.fileReadCorruptFile)
        }
        MobilePrintJob.begin(page, save: true)
        select(original)
        try await Task.sleep(for: .milliseconds(200))
        guard printedPDF == nil, !page.canExport else { throw CocoaError(.fileReadNoPermission) }
        print("Paginated PDF verified text, print CSS, paper size, private title and tab switch, previews", previews)
    }
    #endif

    #if os(macOS)
    // Exercise the native field editor inside the isolated test window. A
    // normal Tab traverses focus, so a change of first responder is a failure.
    private func checkSiteKeys() async throws {
        guard profile.isolated, let window = nativeWindow else { throw CocoaError(.fileReadUnknown) }
        let tab = newTab(hidden: true)
        defer { close(tab) }
        func waitForText(_ text: String) async throws -> NSTextView {
            for _ in 0..<60 {
                if let editor = window.firstResponder as? NSTextView, editor.isFieldEditor,
                   editor.string == text, focusAddress { return editor }
                try await Task.sleep(for: .milliseconds(25))
            }
            print("Site search expected", text.count, "characters, got",
                  (window.firstResponder as? NSTextView)?.string.count ?? -1, "focused", focusAddress)
            throw CocoaError(.fileReadUnknown)
        }
        let editor = try await waitForText("")
        try await Task.sleep(for: .milliseconds(100))
        editor.insertText("google.com", replacementRange: NSRange(location: 0, length: 0))
        _ = try await waitForText("google.com")
        for (code, key, expected) in [(48, "\t", ""), (51, "\u{7f}", "google.com"),
                                       (48, "\t", ""), (53, "\u{1b}", "google.com")] {
            try await Task.sleep(for: .milliseconds(100))
            guard window.firstResponder === editor,
                  let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                      timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                      context: nil, characters: key, charactersIgnoringModifiers: key, isARepeat: false,
                      keyCode: UInt16(code)) else { throw CocoaError(.fileReadUnknown) }
            window.sendEvent(event)
            _ = try await waitForText(expected)
        }
        print("Site search kept focus through Tab, Backspace and Escape in the address field")
    }
    #endif

    private func checkLiveFolders(port: UInt16) async throws {
        let start = active!
        let original = tabs
        let service = profile.liveFolders
        let previous = (verticalTabs, core.verticalTabsCollapsed, core.switchToOpen, core.refreshLiveFolders)
        let tab = newTab(container: 0)
        let folder = SummitLiveFolder(original: nil, name: "", gitLab: false, host: "", issues: false,
                                      filter: .reviews, query: "", space: "")
        let project = SummitLiveFolder(original: nil, name: "Web issues", gitLab: true, host: "forge.test",
                                       issues: true, filter: .query, query: "team/web", space: "")
        func fail(_ step: String) -> CocoaError {
            print("Live folders failed at", step, service.list(folder, in: 0).message)
            return CocoaError(.fileReadUnknown)
        }
        guard isolatedProfile, core.liveFolders.isEmpty else { throw fail("profile") }
        defer {
            liveDraft = nil
            service.testPort = nil
            for entry in core.liveFolders { _ = core.removeLiveFolder(entry) }
            core.refreshLiveFolders = previous.3
            service.changed()
            verticalTabs = previous.0
            changeSidebar(collapsed: previous.1)
            core.switchToOpen = previous.2
            select(start)
            for item in tabs where !original.contains(item) { close(item) }
        }
        func wait(_ step: String, until ready: () -> Bool) async throws {
            for _ in 0..<320 {
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            throw fail(step)
        }
        _ = tab.view
        tab.open("http://127.0.0.1:\(port)/live/start")
        try await wait("local site") { tab.view.title == "Folder account" && tab.hasReadableDocument }
        guard addressCommands("New Live Folder", for: tab, compact: true).contains(where: { $0.identifier == "new-live-folder" }),
              await service.checkLimits(port: port) else { throw fail("command or limits") }
        core.refreshLiveFolders = false
        service.testPort = port
        guard saveLiveFolder(folder, replacing: nil).isEmpty, saveLiveFolder(project, replacing: nil).isEmpty,
              !service.refresh(folder, in: self, manual: true) else { throw fail("connection switch") }
        #if os(macOS)
        guard showSide, !core.verticalTabsCollapsed else { throw fail("sidebar") }
        #else
        panel = .tabs
        #endif
        core.refreshLiveFolders = true
        service.changed()
        try await wait("automatic refresh") {
            service.list(folder, in: 0).items.count == 2 && service.list(project, in: 0).items.count == 1
        }
        let result = service.list(folder, in: 0)
        let item = result.items[0]
        guard result.more == 3, item.state == "Draft", item.comments == 3,
              item.address == "https://github.com/trail/browser/pull/41",
              service.list(project, in: 0).items[0].address == "https://forge.test/team/web/-/issues/12",
              !service.refresh(folder, in: self, manual: true) else { throw fail("rows or cooldown") }
        panel = nil
        // Two local documents stand in for an open result and its opener.
        // A hit must select the original view without a network navigation.
        let document = tab.document
        let address = tab.address
        tab.address = item.address
        let source = newTab(container: 0)
        let count = tabs.count
        core.switchToOpen = "window"
        openLiveItem(item.address, from: folder, container: 0)
        tab.address = address
        guard active === tab, document == tab.document, tabs.count == count else { throw fail("reuse") }
        select(source)
        let separate = profile.freshContainer(temporary: false)
        _ = newTab(container: separate)
        guard service.list(folder, in: separate).items.isEmpty else { throw fail("container separation") }
        #if os(iOS)
        panel = .tabs
        #endif
        _ = service.refresh(folder, in: self, manual: true)
        try await wait("separate store") { service.list(folder, in: separate).message.contains("Sign in") }
        panel = nil
        let hidden = newTab(hidden: true)
        guard !canShowLiveFolders, !service.refresh(folder, in: self, manual: true),
              !addressCommands("New Live Folder", for: hidden, compact: false).contains(where: { $0.identifier == "new-live-folder" })
        else { throw fail("private") }
        _ = newTab(container: profile.freshContainer(temporary: true))
        guard !canShowLiveFolders, !service.refresh(folder, in: self, manual: true) else { throw fail("temporary") }
        select(tab)
        guard core.collapseLiveFolder(folder, collapsed: true) else { throw fail("collapse") }
        service.changed()
        guard !service.refresh(folder, in: self), core.liveFolders[0].collapsed else { throw fail("collapsed refresh") }
        guard core.removeLiveFolder(project) else { throw fail("remove") }
        service.changed()
        guard service.list(project, in: 0).items.isEmpty, service.list(folder, in: 0).items.count == 2
        else { throw fail("cache removal") }
        print("Live folders verified: GitHub and GitLab fixtures, refresh, limits, shared tab selection, sign-out, privacy and container isolation")
    }

    private func checkFeeds(port: UInt16) async throws {
        let original = active!
        let tab = newTab()
        let base = "http://127.0.0.1:\(port)"
        let address = base + "/trail.rss"
        let post = "https://trail.test/river"
        defer {
            feedSheet = nil
            core.removeReading(post)
            select(original)
            close(tab)
        }
        func fail(_ step: String) -> CocoaError {
            print("Feeds failed at", step, feedSheet?.status ?? "")
            return CocoaError(.fileReadUnknown)
        }
        func wait(_ step: String, _ ready: () -> Bool) async throws {
            for _ in 0..<240 {
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            throw fail(step)
        }
        _ = tab.view
        tab.open(base + "/feed-offer")
        try await wait("discovery") { tab.feedOffers.count == 1 }
        guard tab.feedOffers.first?.id == address, let store = core.feeds, !store.follows(address),
              addressCommands("Show Feeds", for: tab, compact: true).contains(where: { $0.identifier == "feeds" }),
              let request = SummitFeedRequest.preview(address) else { throw fail("offer") }
        core.refreshFeeds = false
        showFeeds(preview: request)
        let refused = feedSheet == nil && notice != nil
        core.refreshFeeds = true
        notice = nil
        guard refused else { throw fail("connection switch") }
        showFeeds(preview: request)
        guard let sheet = feedSheet else { throw fail("sheet") }
        let web = sheet.web
        func check(_ step: String, _ expression: String) async throws {
            for _ in 0..<160 {
                if (try? await web.evaluateJavaScript(expression)) as? Bool == true { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Feeds reader title", web.title ?? "", web.bounds.size)
            throw fail(step)
        }
        func run(_ script: String) async throws {
            _ = try await web.evaluateJavaScript("(() => { \(script) })()")
        }
        try await check("preview", "!!document.querySelector('form.follow') && document.body.innerText.includes('River crossing')")
        guard !store.follows(address), !web.configuration.websiteDataStore.isPersistent else { throw fail("isolation") }
        try await run("document.querySelector('[name=folder]').value='Local news'; document.querySelector('form.follow').requestSubmit()")
        try await check("follow", "!!document.querySelector('#posts .post') && document.querySelector('nav').textContent.includes('Local news')")
        guard store.follows(address) else { throw fail("subscription") }
        try await check("toolbar", """
            !!document.querySelector('#actions') && document.querySelector('header').scrollWidth <= innerWidth + 1 &&
            (innerWidth > 930 ? document.querySelector('nav').clientWidth > 0 : document.querySelector('#panes').clientWidth > 0)
            """)
        try await run("document.querySelector('.post').click()")
        try await check("read", "!!document.querySelector('.post.read') && document.querySelector('#reader').textContent.includes('north route') && document.title === 'Feeds'")
        try await run("for(const b of document.querySelectorAll('#reader button')) if(['Star','Save to Reading List'].includes(b.textContent)) b.click()")
        try await wait("Reading List") { self.core.unread(post) }
        try await run("if (innerWidth <= 930) document.querySelector('#actions').click()")
        try await check("refresh visible", "document.querySelector('header>a.button').clientWidth > 0")
        try await run("document.querySelector('a[href^=\"summit-feeds:refresh\"]').click()")
        try await wait("conditional refresh") { sheet.status == "Feed unchanged." }
        try await run("document.querySelector('a[href*=\"view=starred\"]').click()")
        try await check("starred", "document.querySelector('#list strong')?.textContent === 'Starred' && !!document.querySelector('.post.read')")
        try await run("document.querySelector('nav a.in').click()")
        try await check("settings", "!!document.querySelector('form.settings')")
        try await run("document.querySelector('[name=interval]').value='0'; document.querySelector('form.settings').requestSubmit()")
        try await check("manual interval", "document.querySelector('[name=interval]')?.value === '0' && !!document.querySelector('[value=\"0\"][selected]')")
        try await run("document.querySelector('[name=q]').value='north route'; document.querySelector('header form').requestSubmit()")
        try await check("search", "document.querySelector('#list strong')?.textContent === 'Search: north route' && !!document.querySelector('.post')")
        try await run("document.querySelector('nav a.in').click()")
        try await check("feed selection", "!!document.querySelector('form.settings')")
        try await run("document.querySelector('a[href^=\"summit-feeds:unfollow\"]').click()")
        try await wait("confirmation") { sheet.removal != nil }
        guard let key = sheet.removal?["id"], sheet.removal?["count"] == "1", store.follows(address) else { throw fail("count") }
        sheet.removal = nil
        sheet.unfollow(key)
        guard store.follows(address) else { throw fail("cancelled removal") }
        try await run("document.querySelector('a[href^=\"summit-feeds:unfollow\"]').click()")
        try await wait("confirm again") { sheet.removal?["id"] == key }
        sheet.unfollow(key)
        try await check("unfollow", "document.body.textContent.includes('You follow no feeds yet')")
        guard !store.follows(address) else { throw fail("removal") }
        feedSheet = nil
        let hidden = newTab(hidden: true)
        defer { close(hidden) }
        _ = hidden.view
        hidden.open(base + "/feed-offer")
        try await wait("private") { hidden.hasReadableDocument && hidden.view.title == "Trail News" }
        showFeeds()
        guard hidden.feedOffers.isEmpty, feedSheet == nil, !hidden.allowsFeeds else { throw fail("private discovery") }
        print("Feeds verified: RSS discovery, preview, folder, read, star, Reading List, 304, unfollow and private exclusion")
    }

    private func checkPageTweaks(port: UInt16) async throws {
        let original = active!
        let tab = newTab()
        let regular = "http://127.0.0.1:\(port)/appearance"
        let other = "http://localhost:\(port)/appearance"
        func fail(_ step: String) -> CocoaError {
            print("Page Tweaks failed at", step)
            return CocoaError(.fileReadUnknown)
        }
        func load(_ target: Tab, _ address: String) async throws {
            let stamp = target.document
            let web = target.view
            if web.url?.absoluteString == address { target.reload() } else { target.open(address) }
            for _ in 0..<400 {
                if web.title == "Appearance", target.document != stamp, target.hasReadableDocument { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            throw fail("navigation")
        }
        func check(_ target: Tab, _ stage: String, _ expression: String) async throws {
            for _ in 0..<80 {
                if (try? await target.view.evaluateJavaScript(expression)) as? Bool == true { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Page Tweaks script result", target.tweaks.error)
            throw fail(stage)
        }
        guard profile.isolated, let initial = core.tweak(for: regular), initial.empty else { throw fail("test profile") }
        defer {
            if let value = core.tweak(for: regular) { _ = core.save(initial, replacing: value, privateMode: false) }
            select(original)
            close(tab)
        }
        try await load(tab, regular)
        guard let value = tab.tweak, addressCommands("Page Tweaks", for: tab, compact: true)
            .contains(where: { $0.identifier == "page-tweaks" }) else { throw fail("command") }
        let panel = TweakPanel(tab: tab, value: value)
        panel.look(dark: true, font: "Georgia", size: 125, sticky: true, copy: true,
                   css: ":root { --summit-test: active !important; }")
        guard panel.notice.isEmpty else { throw fail("save") }
        let styled = "getComputedStyle(document.documentElement).getPropertyValue('--summit-test').trim() === 'active'"
        let clean = "getComputedStyle(document.documentElement).getPropertyValue('--summit-test').trim() === ''"
        let untouched = "!document.documentElement.dataset.runs"
        try await check(tab, "current style", styled)
        try await check(tab, "font and header", """
            getComputedStyle(document.body).fontFamily.includes('Georgia') &&
                getComputedStyle(document.querySelector('header')).position === 'static'
            """)
        #if os(macOS)
        guard tab.view.summitTextZoom == 1.25, tab.view.pageZoom == 1 else { throw fail("text zoom") }
        // WebCore omits -apple-color-filter from computed style. Check
        // the actual page pixels and that removing the sheet restores them.
        func checkPaper(dark: Bool) async throws {
            for _ in 0..<12 {
                try await Task.sleep(for: .milliseconds(70))
                let image = try await tab.view.takeSnapshot(configuration: nil)
                guard let picture = image.cgImage(forProposedRect: nil, context: nil, hints: nil) else { continue }
                let rep = NSBitmapImageRep(cgImage: picture)
                guard let pixel = rep.colorAt(x: rep.pixelsWide / 2, y: rep.pixelsHigh / 2)?.usingColorSpace(.sRGB),
                      pixel.alphaComponent > 0.95 else { continue }
                let brightness = (pixel.redComponent + pixel.greenComponent + pixel.blueComponent) / 3
                if dark ? brightness < 0.4 : brightness > 0.9 { return }
            }
            throw fail(dark ? "dark paper" : "light paper")
        }
        try await checkPaper(dark: true)
        panel.look(dark: false)
        try await checkPaper(dark: false)
        panel.look(dark: true)
        #else
        try await check(tab, "mobile text size", """
            getComputedStyle(document.body).getPropertyValue('-webkit-text-size-adjust') === '125%'
            """)
        try await check(tab, "mobile dark style and media", """
            CSS.supports('-apple-color-filter','apple-invert-lightness()') ||
            (getComputedStyle(document.documentElement).filter.includes('invert') &&
                ['img','video','canvas'].every(tag => getComputedStyle(document.querySelector(tag)).filter.includes('invert')))
            """)
        #endif
        guard await panel.toggleEditing() == true, await panel.toggleEditing() == false else { throw fail("edit text") }
        await panel.applyProgram("throw Error('test message')", approved: true, inPrivate: false)
        guard panel.notice.contains("test message") else { throw fail("script diagnostics") }
        let source = "const d = document.documentElement.dataset; d.runs = String(Number(d.runs || 0) + 1);"
        await panel.applyProgram(source, approved: false, inPrivate: true)
        try await check(tab, "disabled script", untouched)
        await panel.applyProgram(source, approved: true, inPrivate: false)
        let ran = "document.documentElement.dataset.runs === '1'"
        try await check(tab, "approved script", ran)
        try await load(tab, regular)
        try await check(tab, "reload script", ran)
        let early = "document.documentElement.dataset.early === 'active' && document.documentElement.dataset.cancelled === 'false'"
        try await check(tab, "document start", early)
        guard !panel.save(initial) else { throw fail("stale panel") }
        let second = newTab(hidden: true)
        defer { close(second) }
        try await load(second, regular)
        try await check(second, "private style", early)
        try await check(second, "private exclusion", untouched)
        guard let privateValue = second.tweak, !TweakPanel(tab: second, value: privateValue).save(initial) else {
            throw fail("private write")
        }
        select(tab)
        guard let live = tab.tweak else { throw fail("return to page") }
        let restored = TweakPanel(tab: tab, value: live)
        await restored.applyProgram(source, approved: true, inPrivate: true)
        select(second)
        try await load(second, regular)
        try await check(second, "private opt-in", ran)
        select(tab)
        guard restored.save(initial, reset: true), let undo = restored.undo else { throw fail("reset") }
        try await check(tab, "reset current page", clean)
        try await check(second, "reset another page", clean)
        guard restored.save(undo) else { throw fail("undo") }
        try await check(tab, "undo current page", styled)
        try await load(tab, other)
        try await check(tab, "other host", clean + " && " + untouched + " && document.documentElement.dataset.cancelled === 'true'")
        #if os(macOS)
        guard tab.view.summitTextZoom == 1 else { throw fail("zoom reset") }
        #endif
        print("Page Tweaks verified live styles, text size, document start, editing, script approval, private tabs, reset, undo and host isolation")
    }

    private func checkSearchEngine(port: UInt16) async throws {
        let original = active!
        let tab = newTab()
        let web = tab.view
        defer { select(original); close(tab) }
        let count = core.customEngines.count
        tab.open("http://127.0.0.1:\(port)/search-offer")
        for _ in 0..<400 {
            if web.title == "Site Search", tab.hasReadableDocument { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard let source = EngineSource(tab),
              addressCommands("Add Search Engine", for: tab, compact: true).contains(where: { $0.identifier == "add-search-engine" }),
              let engine = await source.offer(in: self), engine.name == "Summit Maps",
              engine.address == "https://maps.test/find?q=%s", core.customEngines.count == count else {
            print("OpenSearch page offer failed")
            throw CocoaError(.fileReadUnknown)
        }
        _ = try await web.evaluateJavaScript("document.querySelector('link').href = '/large.xml'")
        guard await source.offer(in: self) == nil else {
            print("OpenSearch accepted an oversized document")
            throw CocoaError(.fileReadUnknown)
        }
        _ = try await web.evaluateJavaScript("document.querySelector('link').href = '/engine.xml'")
        select(original)
        guard await source.offer(in: self) == nil else { throw CocoaError(.fileReadUnknown) }
        print("OpenSearch verified session, isolated lookup, bounded response, no automatic save and tab switch")
    }

    private func checkSpeech(port: UInt16) async throws {
        let original = active!
        let tab = newTab(hidden: true)
        let web = tab.view
        defer { stopReading(); select(original); close(tab) }
        tab.open("http://127.0.0.1:\(port)/tile/1")
        for _ in 0..<400 {
            if web.window != nil, web.title == "Page 1", tab.hasReadableDocument { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard EngineSource(tab) == nil,
              !addressCommands("Add Search Engine", for: tab, compact: false).contains(where: { $0.identifier == "add-search-engine" }),
              tab.hasReadableDocument, addressCommands("Read Aloud", for: tab, compact: true)
            .contains(where: { $0.identifier == "start-speaking" }) else {
            print("Read Aloud unavailable on the test page")
            throw CocoaError(.fileReadUnknown)
        }
        _ = try await web.evaluateJavaScript("""
            document.documentElement.lang = 'en';
            document.body.innerHTML = '<nav>Skip</nav><main lang="fr_CA">Bonjour <span lang="es">mundo</span>' +
                '<span hidden>hidden</span><textarea>private</textarea><input type="password" value="secret"></main>';
            window.getSelection = () => 'forged by the page';
            true;
            """)
        let article = await tab.spokenText(selectionOnly: false)
        guard article?.text.split(separator: " ") == ["Bonjour", "mundo"], article?.language == "fr-CA",
              await tab.spokenText(selectionOnly: true) == nil else {
            print("Read Aloud article or language mismatch")
            throw CocoaError(.fileReadUnknown)
        }
        _ = try await web.evaluateJavaScript("""
            const range = document.createRange();
            range.selectNodeContents(document.querySelector('span'));
            document.getSelection().removeAllRanges();
            document.getSelection().addRange(range);
            """)
        let selection = await tab.spokenText(selectionOnly: true)
        guard selection?.text == "mundo", selection?.language == "es" else {
            print("Read Aloud missed the selection")
            throw CocoaError(.fileReadUnknown)
        }
        _ = try await web.evaluateJavaScript("""
            document.getSelection().removeAllRanges();
            const password = document.querySelector('input');
            password.focus(); password.select();
            """)
        guard await tab.spokenText(selectionOnly: false) == nil else {
            print("Read Aloud did not exclude a password field")
            throw CocoaError(.fileReadNoPermission)
        }
        let text = String(repeating: "hello 👨‍👦 ", count: 1024)
        var rest = text[...], rebuilt = ""
        while !rest.isEmpty {
            let part = ReadAloud.takePart(&rest)
            guard !part.isEmpty, part.count <= 3000 else { throw CocoaError(.fileReadUnknown) }
            rebuilt += part
        }
        guard rebuilt == text else { throw CocoaError(.fileReadCorruptFile) }
        readAloud(tab)
        guard let first = speech, first.current,
              !addressCommands("Read Aloud", for: tab, compact: true).contains(where: { $0.identifier == "start-speaking" })
        else { throw CocoaError(.fileReadUnknown) }
        select(original)
        guard speech == nil, !first.current else { throw CocoaError(.fileReadUnknown) }
        select(tab)
        let pending = ReadAloud(tab)
        speech = pending
        tab.open("http://127.0.0.1:\(port)/tile/2")
        for _ in 0..<400 {
            if web.title == "Page 2", tab.hasReadableDocument, speech == nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard web.title == "Page 2", speech == nil, !pending.current else { throw CocoaError(.fileReadUnknown) }
        print("Read Aloud verified selection, article, language, password exclusion, long text, tab switch and navigation")
        #if os(macOS)
        // Exercise a local voice without sending audio to the user's output.
        if let voice = ReadAloud.installedVoice("en-US", privateMode: true) {
            guard voice.identifier.hasPrefix("com.apple.") else { throw CocoaError(.fileReadNoPermission) }
            let speaker = AVSpeechSynthesizer()
            let phrase = AVSpeechUtterance(string: "Summit")
            phrase.voice = voice
            let (frames, output) = AsyncStream<Int>.makeStream()
            speaker.write(phrase) { buffer in
                let count = (buffer as? AVAudioPCMBuffer)?.frameLength ?? 0
                if count > 0 { output.yield(Int(count)) }
                else { output.finish() }
            }
            let deadline = Task {
                try? await Task.sleep(for: .seconds(15))
                output.finish()
            }
            var count = 0
            for await size in frames { count += size }
            deadline.cancel()
            speaker.stopSpeaking(at: .immediate)
            guard count > 0 else {
                print("The installed voice did not synthesize a sample")
                throw CocoaError(.fileReadUnknown)
            }
            print("Local speech voice rendered \(count) frames in memory")
        } else { print("No installed English voice for audio rendering") }
        #endif
    }

    private func checkFormResend(port: UInt16) async throws {
        let start = active!
        let tab = newTab(hidden: true)
        defer { select(start); close(tab) }
        func wait(_ step: String, _ ready: () -> Bool) async throws {
            for _ in 0..<400 {
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Form test timed out at \(step), title=\(tab.label), loading=\(tab.loading), POST=\(tab.postPage), prompt=\(resend != nil)")
            throw CocoaError(.fileReadUnknown)
        }
        submitAddress("http://127.0.0.1:\(port)/form")
        try await wait("form") { tab.view.title == "Test form" && !tab.loading }
        #if os(iOS)
        try await wait("attached form") { tab.view.window != nil }
        guard let pull = tab.pull else { throw CocoaError(.fileReadUnknown) }
        let original = tab.document
        _ = try await tab.view.evaluateJavaScript("document.querySelector('input').value = 'pear'; document.documentElement.style.overscrollBehaviorY = 'contain';")
        await pull.finish(original)
        guard tab.dialog == nil && !tab.view.isLoading else { throw CocoaError(.fileReadNoPermission) }
        _ = try await tab.view.evaluateJavaScript("""
            document.documentElement.style.overscrollBehaviorY = 'auto';
            const scroller = document.createElement('div');
            scroller.id = 'nested';
            scroller.style.cssText = 'position:fixed;inset:0;overflow-y:scroll';
            scroller.innerHTML = '<p style="height:300vh">Scroll here</p>';
            document.body.append(scroller);
            scroller.scrollTop = 60;
            """)
        await pull.finish(original)
        guard tab.dialog == nil && !tab.view.isLoading else { throw CocoaError(.fileReadNoPermission) }
        _ = try await tab.view.evaluateJavaScript("""
            document.getElementById('nested').remove();
            document.getSelection().selectAllChildren(document.querySelector('button'));
            """)
        await pull.finish(original)
        guard tab.dialog == nil && !tab.view.isLoading else { throw CocoaError(.fileReadNoPermission) }
        _ = try await tab.view.evaluateJavaScript("document.getSelection().removeAllRanges()")
        await pull.finish(original)
        guard let warning = tab.dialog, warning.confirm == "Reload" else { throw CocoaError(.fileReadUnknown) }
        tab.dialog = nil
        warning.answer(nil)
        guard try await tab.view.evaluateJavaScript("document.querySelector('input').value") as? String == "pear",
              tab.document == original else { throw CocoaError(.fileReadNoPermission) }
        _ = try await tab.view.evaluateJavaScript("document.forms[0].reset()")
        core.pullToReload = false
        await pull.finish(original)
        guard tab.dialog == nil, tab.document == original, !tab.view.isLoading else { throw CocoaError(.fileReadNoPermission) }
        core.pullToReload = true
        await pull.finish(original)
        try await wait("pull reload") { tab.document != original && tab.view.title == "Test form" && !tab.loading }
        await pull.finish(original)
        guard tab.dialog == nil && !tab.view.isLoading else { throw CocoaError(.fileReadNoPermission) }
        print("Pull reload verified overscroll policy, a changed form, cancellation, settings and a real reload")
        #endif
        _ = try await tab.view.evaluateJavaScript("document.forms[0].submit()")
        try await wait("initial POST") { tab.view.title == "Received 1" && tab.postPage && !tab.loading }
        #if os(macOS)
        tab.toggleViewport()
        guard tab.viewport == nil else { throw CocoaError(.fileReadNoPermission) } // Private tab.
        #endif
        tab.reloadAfterSettingChange()
        guard resend == nil, !tab.view.isLoading else { throw CocoaError(.fileReadNoPermission) }
        tab.reload()
        try await wait("first question") { resend?.tab === tab }
        guard let first = resend, first.question.message.contains("127.0.0.1:\(port)") else {
            throw CocoaError(.fileReadCorruptFile)
        }
        first.answer(false)
        try await wait("cancel") { !tab.loading && !tab.view.isLoading && resend == nil }
        tab.reload()
        try await wait("second question") { resend?.tab === tab }
        first.answer(true)
        guard resend?.tab === tab else { throw CocoaError(.fileReadNoPermission) }
        resend?.answer(true)
        try await wait("confirmed resend") { tab.view.title == "Received 2" && !tab.loading }
        tab.reload()
        try await wait("last question") { resend?.tab === tab }
        let stale = resend
        select(start)
        stale?.answer(true)
        guard resend == nil else { throw CocoaError(.fileReadNoPermission) }
        print("Form resubmission verified explicit confirmation, cancellation, stale replies and tab switch")
    }

    private func checkOpenLinks(port: UInt16) async throws {
        let start = active!
        let original = tabs
        let mode = core.switchToOpen
        defer {
            core.switchToOpen = mode
            select(start)
            for tab in tabs where !original.contains(tab) { close(tab) }
            clearHistory()
        }
        let base = "http://127.0.0.1:\(port)/history/"
        let url = URL(string: base + "2")!
        let destination = newTab()
        destination.open(url.absoluteString)
        let source = newTab()
        source.open(base + "1")
        for _ in 0..<300 {
            if source.view.title == "History 1", destination.view.title == "History 2",
               !destination.loading, !source.loading, source.view.window != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard source.view.title == "History 1", destination.view.title == "History 2",
              !goToOpenTab(url, container: source.container, from: source) else { throw CocoaError(.fileReadUnknown) }
        let document = destination.document
        _ = try await destination.view.evaluateJavaScript("document.querySelector('textarea').value = 'Keep me'")
        core.switchToOpen = "window"
        guard !goToOpenTab(url, container: source.container &+ 1),
              !goToOpenTab(URL(string: base + "1")!, container: source.container, from: source)
        else { throw CocoaError(.fileReadNoPermission) }
        let count = tabs.count
        #if os(macOS)
        _ = try await source.view.evaluateJavaScript("""
            const link = document.createElement('a');
            link.href = '/history/2#paragraph';
            link.target = '_blank';
            link.style.cssText = 'position:fixed;inset:0;display:block';
            document.body.appendChild(link);
            true;
            """)
        try await clickLink(in: source.view)
        #else
        _ = try await source.view.evaluateJavaScript("""
            const link = document.createElement('a');
            link.href = '/history/2#paragraph';
            document.body.appendChild(link);
            link.click();
            """)
        #endif
        for _ in 0..<200 {
            if active === destination && destination.view.url?.fragment == "paragraph" { break }
            try await Task.sleep(for: .milliseconds(40))
        }
        guard tabs.count == count, active === destination, destination.document == document,
              destination.view.url?.fragment == "paragraph", source.view.title == "History 1",
              try await destination.view.evaluateJavaScript("document.querySelector('textarea').value") as? String == "Keep me"
        else {
            print("Open link left \(tabs.count - count) additional tabs, selected \(active.label), destination \(destination.address)")
            throw CocoaError(.fileReadCorruptFile)
        }
        select(source)
        openExternal(url)
        guard active === destination, tabs.count == count, destination.document == document else {
            throw CocoaError(.fileReadCorruptFile)
        }
        print("Open links preserved the draft and document, navigated the fragment and respected container boundaries")
    }

    #if os(macOS)
    private func checkBusyTabs(port: UInt16) async throws {
        let original = active!
        let power = profile.power
        let enabled = core.busyTabWarnings
        let sites = core.keepAwakeSites
        let page = newTab()
        let other = newTab(hidden: true)
        defer {
            power.enable(enabled)
            _ = core.saveKeepAwakeSites(sites.joined(separator: ", "))
            select(original)
            close(page)
            close(other)
            bringForward()
        }
        func failure(_ line: Int = #line) -> CocoaError {
            print("Background power warning failed at line", line)
            return CocoaError(.fileReadUnknown)
        }
        power.enable(false)
        power.enable(true)
        _ = core.saveKeepAwakeSites("")
        let url = "http://127.0.0.1:\(port)/history/3"
        page.open(url)
        other.open(url)
        for _ in 0..<360 {
            if page.hasReadableDocument && other.hasReadableDocument { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard page.hasReadableDocument, other.hasReadableDocument else { throw failure() }
        select(original)
        let pid = page.view.summitProcessID()
        let start = TabUse.now
        let saved = page.use.lastUsed
        var readPrivate = false
        func sample(_ offset: Int64) {
            power.check(at: start + offset) { process in
                if process == other.view.summitProcessID() { readPrivate = true }
                return process == pid ? 800 * offset : 0
            }
        }
        // Feed deterministic CPU totals into the normal monitor while the
        // real pages and the window state come from the local test profile.
        for tick in 0...11 { sample(Int64(tick) * 10000) }
        guard powerWarning == nil else { throw failure() }
        sample(120000)
        guard let warning = powerWarning, warning.site == "127.0.0.1", warning.cpu == "80 %",
              power.current(warning, in: self) == [page], !readPrivate else { throw failure() }
        await power.answer(.keep, warning: warning, in: self)
        sample(240000)
        guard powerWarning == nil else { throw failure() }
        sample(7400000)
        guard let renewed = powerWarning else { throw failure() }
        await power.answer(.always, warning: renewed, in: self)
        sample(15000000)
        guard powerWarning == nil, core.keepAwake(url) else { throw failure() }
        _ = core.saveKeepAwakeSites("")
        sample(15010000)
        sample(15130000)
        guard let next = powerWarning else { throw failure() }
        select(page)
        await power.answer(.unload, warning: next, in: self)
        guard !page.unloaded else { throw failure() }
        sample(15140000)
        guard powerWarning == nil else { throw failure() }
        select(original)
        page.use.lastUsed = saved
        sample(23000000)
        sample(23120000)
        guard let final = powerWarning else { throw failure() }
        await power.answer(.unload, warning: final, in: self)
        guard page.unloaded, !other.unloaded, powerWarning == nil else { throw failure() }
        power.enable(false)
        sample(31000000)
        guard powerWarning == nil else { throw failure() }
        print("Background power warnings verified timing, privacy, quiet period, site exemptions, visibility and unloading with simulated CPU totals")
    }

    private func checkTaskManager(port: UInt16) async throws {
        func failure(_ line: Int = #line) -> CocoaError {
            print("Task Manager failed at line", line)
            return CocoaError(.fileReadUnknown)
        }
        let host = TaskManagerWindow.shared
        let original = active!
        let a = newTab(), b = newTab(hidden: true)
        defer {
            host.window?.close()
            select(original)
            close(a)
            close(b)
            bringForward()
        }
        let base = "http://127.0.0.1:\(port)/history/"
        func ready(_ tab: Tab, _ number: Int, after: UUID? = nil) async throws {
            for _ in 0..<360 {
                if tab.document != after, !tab.loading, tab.existingView?.isLoading == false,
                   tab.title == "History \(number)", tab.hasReadableDocument { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            throw failure()
        }
        a.open(base + "1")
        b.open(base + "2")
        try await ready(a, 1)
        try await ready(b, 2)
        guard addressCommands("Task Manager", for: b, compact: false).contains(where: { $0.identifier == "task-manager" }),
              profile.isolated else { throw failure() }
        bringForward()
        guard let menu = NSApp.mainMenu, let nativeWindow,
              let key = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .shift,
                  timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: nativeWindow.windowNumber,
                  context: nil, characters: "\u{1b}", charactersIgnoringModifiers: "\u{1b}", isARepeat: false, keyCode: 53),
              menu.performKeyEquivalent(with: key) else {
            print("Task Manager shortcut did not reach the Window menu")
            throw failure()
        }
        for _ in 0..<60 {
            if host.model != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard let model = host.model, let window = host.window else { throw failure() }
        host.show()
        guard host.window === window, host.model === model else { throw failure() }
        for _ in 0..<100 {
            if !model.entries.isEmpty { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard window.isVisible, let summit = model.entries.first, summit.row.role == "browser",
              summit.row.pid == ProcessInfo.processInfo.processIdentifier, !summit.canEnd,
              summit.row.memory != "–", !model.entries.contains(where: { $0.row.title.contains("History 2") }),
              model.entries.contains(where: { $0.row.role == "network" }),
              model.entries.contains(where: { $0.row.role == "gpu" }) else {
            print("Task Manager process roles", model.entries.map { $0.row.role })
            throw failure()
        }
        func lookup(_ tab: Tab) throws -> TaskManager.Entry {
            guard let item = model.entries.first(where: { $0.row.tabs.contains(tab.dragID.uuidString) }) else { throw failure() }
            return item
        }
        let first = try lookup(a), secret = try lookup(b)
        guard first.row.title.contains("History 1"), secret.row.title.contains("Private tab"),
              first.canUnload, !secret.canUnload, secret.row.pid == b.view.summitProcessID() else { throw failure() }
        model.selection = first.id
        for _ in 0..<100 {
            if model.selected?.row.cpu != "–" { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard model.selected?.id == first.id, model.selected?.row.cpu != "–",
              !(await model.perform(.end, on: summit)) else { throw failure() }
        let previous = a.document
        guard await model.perform(.reload, on: first) else { throw failure() }
        try await ready(a, 1, after: previous)
        guard !(await model.perform(.unload, on: first)), !a.unloaded else { throw failure() }
        _ = try await a.view.evaluateJavaScript("document.querySelector('textarea').value = 'draft'; true")
        guard !(await model.perform(.unload, on: try lookup(a))), !a.unloaded else { throw failure() }
        _ = try await a.view.evaluateJavaScript("document.querySelector('textarea').value = ''; true")
        guard await model.perform(.unload, on: try lookup(a)), a.unloaded else { throw failure() }
        let unloaded = try lookup(a)
        guard unloaded.row.role == "unloaded", !unloaded.canEnd, unloaded.row.pid == 0,
              await model.perform(.reload, on: unloaded) else { throw failure() }
        try await ready(a, 1)
        model.refresh()
        guard await model.perform(.show, on: try lookup(a)), active === a else { throw failure() }

        // Only terminate our isolated private fixture's web process. Never
        // target the browser, a shared tab process or a system service.
        let fixture = try lookup(b)
        guard fixture.row.role == "web", fixture.targets.count == 1, fixture.canEnd,
              fixture.row.pid == b.view.summitProcessID(), fixture.row.pid != a.view.summitProcessID(),
              await model.perform(.end, on: fixture) else { throw failure() }
        for _ in 0..<200 {
            if b.failure != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard b.failure != nil, a.hasReadableDocument, !(await model.perform(.end, on: fixture)) else { throw failure() }
        select(b)
        b.reload()
        try await ready(b, 2)
        window.close()
        guard host.window == nil, host.model == nil else { throw failure() }
        print("Task Manager verified Shift-Escape, live CPU, memory, engine roles, private labels, reload, draft protection, unload, show, stale targets and process recovery")
    }
    #endif

    private func checkMemorySaver(port: UInt16) async throws {
        let start = active!
        let base = "http://127.0.0.1:\(port)/history/"
        let mode = core.memorySaver
        let sites = core.keepAwakeSites
        defer {
            core.memorySaver = mode
            _ = core.saveKeepAwakeSites(sites.joined(separator: ", "))
            select(start)
            for item in tabs where item !== start { close(item) }
            clearHistory()
        }
        func wait(_ page: Tab, _ number: Int) async throws {
            for _ in 0..<300 {
                if page.existingView?.title == "History \(number)", !page.loading, page.existingView?.isLoading == false { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Memory Saver expected page \(number), got \(page.label), \(page.failure ?? "no failure")")
            throw CocoaError(.fileReadUnknown)
        }
        let page = newTab()
        for number in 1...3 {
            page.open(base + String(number))
            try await wait(page, number)
        }
        page.view.goBack()
        try await wait(page, 2)
        guard page.view.canGoBack, page.view.canGoForward else { throw CocoaError(.fileReadUnknown) }
        // Switching between progress and a divider must not reflow the
        // document during navigation or session restoration.
        try await Task.sleep(for: .milliseconds(250))
        #if os(macOS)
        try await checkMeter(page, panes: [page])
        #else
        let idle = page.view.convert(page.view.bounds, to: nil)
        page.loading = true
        try await Task.sleep(for: .milliseconds(250))
        let busy = page.view.convert(page.view.bounds, to: nil)
        page.loading = false
        guard busy == idle, idle.height > 0 else {
            print("Progress changed the page frame from \(idle) to \(busy)")
            throw CocoaError(.fileReadCorruptFile)
        }
        #endif
        _ = try await page.view.evaluateJavaScript("scrollTo(0, 712)")
        try await Task.sleep(for: .milliseconds(350))
        guard let savedY = try await page.view.evaluateJavaScript("window.scrollY") as? NSNumber,
              abs(savedY.doubleValue - 712) < 2 else {
            print("Page did not settle at the requested scroll position")
            throw CocoaError(.fileReadUnknown)
        }
        let edited = newTab()
        edited.open(base + "1")
        try await wait(edited, 1)
        _ = try await edited.view.evaluateJavaScript("document.querySelector('textarea').value = 'Keep my draft'")
        let visible = newTab()
        visible.open(base + "3")
        try await wait(visible, 3)
        let saver = MemorySaver(profile: .shared)
        #if os(macOS)
        guard let memory = await cards.memoryText(page) else {
            print("No memory reading for a loaded web process")
            throw CocoaError(.fileReadUnknown)
        }
        print("Tab details measured \(memory)")
        #endif
        for item in [page, edited, visible] { item.use.lastUsed = TabUse.now - 120000 }
        core.memorySaver = "off"
        await saver.check(warning: 2)
        guard !page.unloaded else { throw CocoaError(.fileReadNoPermission) }
        core.memorySaver = "balanced"
        guard core.saveKeepAwakeSites("127.0.0.1") else { throw CocoaError(.fileWriteUnknown) }
        await saver.check(warning: 2)
        guard !page.unloaded, core.saveKeepAwakeSites("") else { throw CocoaError(.fileReadNoPermission) }
        await saver.check(warning: 2)
        guard page.unloaded, page.existingView == nil, !visible.unloaded, !edited.unloaded,
              try await edited.view.evaluateJavaScript("document.querySelector('textarea').value") as? String == "Keep my draft"
        else {
            print("Memory Saver results idle=\(page.unloaded), visible=\(visible.unloaded), edited=\(edited.unloaded)")
            print("Idle page eligible=\(canUnload(page)), protected=\(page.use.protectedUntil > 0), last used \(TabUse.now - page.use.lastUsed) ms ago, failure=\(page.failure ?? "none")")
            #if os(iOS)
            print("Application state \(UIApplication.shared.applicationState.rawValue)")
            #endif
            throw CocoaError(.fileReadNoPermission)
        }
        select(page)
        try await wait(page, 2)
        try await Task.sleep(for: .milliseconds(350))
        let scroll = try await page.view.evaluateJavaScript("window.scrollY") as? NSNumber
        guard page.view.canGoBack, page.view.canGoForward, page.use.reopened > 0,
              abs((scroll?.doubleValue ?? 0) - savedY.doubleValue) < 2 else {
            print("Restored history back=\(page.view.canGoBack), forward=\(page.view.canGoForward), scroll=\(scroll?.doubleValue ?? -1), expected=\(savedY)")
            throw CocoaError(.fileReadCorruptFile)
        }
        page.view.goForward()
        try await wait(page, 3)
        page.view.goBack()
        try await wait(page, 2)
        page.view.goBack()
        try await wait(page, 1)
        add(page, to: 0, title: "Idle tabs")
        let group = layout.groupOf(page.number)
        add(edited, to: group)
        add(visible, to: group)
        let action = TabBatch.Action.group(group)
        let targets = batchTargets(action, at: page)
        guard Set(targets) == Set([edited, visible]) else { throw CocoaError(.fileReadCorruptFile) }
        await applyBatch(TabBatch(action, page, targets))
        guard !page.unloaded, !edited.unloaded, visible.unloaded else { throw CocoaError(.fileReadNoPermission) }
        notice = nil
        print("Memory Saver preserved a draft, visible and exempt pages, restored history and scroll, and navigated both directions")

        // The edited page stays outside the close, even when its two
        // neighbors disappear along with their group and split.
        layout.ungroup(edited.number)
        layoutChanged()
        page.tabName = "One"
        tile([page, visible], as: "side-by-side")
        let order = tabs.numbers
        let previouslyClosed = canReopen
        closeTogether(groupMembers(group))
        guard let batch = undoableClose, batch.tabs.count == 2, groupMembers(group).isEmpty,
              tabs.contains(edited), canReopen else { throw CocoaError(.fileReadCorruptFile) }
        let extra = newTab(background: true)
        undoClose(batch.id)
        guard recentClose == nil, canReopen == previouslyClosed, tabs.contains(extra),
              tabs.filter({ $0 !== extra }).numbers == order,
              groupMembers(group).numbers == [page, visible].numbers,
              active.number == page.number, active !== page, active.tabName == "One",
              paneTabs.numbers == [page, visible].numbers else { throw CocoaError(.fileReadCorruptFile) }
        try await wait(active, 1)
        guard active.view.canGoForward else { throw CocoaError(.fileReadUnknown) }
        select(edited)
        await applyBatch(TabBatch(.others, edited, groupMembers(group) + [extra]))
        guard let second = undoableClose, tabs == [start, edited] else { throw CocoaError(.fileReadCorruptFile) }
        undoClose(batch.id)
        guard tabs == [start, edited] else { throw CocoaError(.fileReadCorruptFile) }
        clearHistory()
        undoClose(second.id)
        guard !canReopen, recentClose == nil, tabs == [start, edited] else { throw CocoaError(.fileReadNoPermission) }
        print("Undo restored a closed group, split, selection and history, kept a later tab and rejected stale requests")
    }

    private func checkBookmarks(port: UInt16) async throws {
        let start = active!
        let folder = core.saveBookmark(0, folder: true, parent: bar.number, title: "Maps",
            address: "", tags: "", keywords: "", notes: "")
        guard folder != 0 else { throw CocoaError(.fileWriteUnknown) }
        defer {
            select(start)
            for item in tabs where item !== start { close(item) }
            _ = core.deleteBookmark(folder)
            bookmarksChanged()
        }
        let one = "http://127.0.0.1:\(port)/tile/1"
        let two = "http://127.0.0.1:\(port)/tile/2"
        let tab = newTab(hidden: true)
        tab.open(two)
        let drop = BookmarkDrop.tab(tab.dragID)
        select(start)
        guard !drop.place(in: self, parent: folder, position: -1) else { throw CocoaError(.fileWriteUnknown) }
        select(tab)
        guard drop.place(in: self, parent: folder, position: -1),
              BookmarkDrop.link(one).place(in: self, parent: folder, position: 0),
              !BookmarkDrop.link("javascript:void(0)").place(in: self, parent: folder, position: 0),
              let item = bar.children.first(where: { $0.number == folder }),
              item.children.map(\.address) == [one, two] else { throw CocoaError(.fileWriteUnknown) }
        // The iOS star defaults to the bar for new pages. Tapping it for
        // a saved page must open the editor without changing its folder.
        bookmark(SummitPage(address: one, title: "Duplicate"), onBar: true)
        guard bookmarkEditor?.number == item.children[0].number,
              core.bookmark(at: one)?.parent == folder else { throw CocoaError(.fileWriteUnknown) }
        bookmarkEditor = nil
        openFolder(item.children)
        let opened = Array(tabs.suffix(2))
        for _ in 0..<300 {
            if opened.allSatisfy({ !$0.loading && $0.existingView?.isLoading == false }),
               opened.map({ $0.existingView?.title }) == ["Page 1", "Page 2"] { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard tabs.count == 4, active === opened.first, opened.allSatisfy({ $0.hidden }),
              opened.map({ $0.view.title }) == ["Page 1", "Page 2"],
              core.windows.isEmpty else {
            print("Opening a folder left \(tabs.count) tabs, first selected \(active === opened.first), "
                + "titles \(opened.map { $0.view.title ?? "-" }), saved windows \(core.windows.count)")
            throw CocoaError(.fileReadUnknown)
        }
        guard core.deleteBookmark(folder), !core.bookmarked(one), core.undoBookmarkDeletion(), core.bookmarked(one)
            else { throw CocoaError(.fileWriteUnknown) }
        print("Bookmark drops, duplicate editing, private Open All in Tabs, folder removal and undo passed")
    }

    private func checkContainers(port: UInt16) async throws {
        let before = Set(tabs), saved = Set(core.spaces.map(\.identifier))
        let start = active!, previous = core.newTabContainer
        let origin = "http://127.0.0.1:\(port)"
        var pinID = ""
        defer {
            core.newTabContainer = previous
            select(start)
            for tab in tabs where !before.contains(tab) { close(tab) }
            if !pinID.isEmpty { pinChanged(core.unpin(pinID)) }
            for space in core.spaces where !saved.contains(space.identifier) && space.identifier != "home" {
                deleteSpace(space)
            }
            clearHistory()
        }
        func wait(_ tab: Tab, _ title: String) async throws {
            for _ in 0..<400 {
                if tab.existingView?.title == title && !tab.loading && tab.existingView?.isLoading == false { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("Container load expected \(title), got \(tab.label), \(tab.failure ?? "timeout")")
            throw CocoaError(.fileReadUnknown)
        }
        addSpace("Lab", separate: true)
        let named = activeSpace
        guard named.container != 0, active.container == named.container else { throw CocoaError(.fileReadUnknown) }
        addSpace("Shared", separate: false)
        let shared = activeSpace
        guard shared.container == named.container, core.useContainer(0, space: named.identifier),
              core.containers.contains(where: { $0.container == named.container }) else {
            throw CocoaError(.fileReadNoPermission)
        }
        spacesChanged()
        let source = active!
        source.open(origin + "/set")
        try await wait(source, "Set")
        source.open(origin + "/container-form")
        try await wait(source, "Container form")
        _ = try await source.view.evaluateJavaScript("document.forms[0].submit()")
        try await wait(source, "Container POST")
        let store = source.view.configuration.websiteDataStore
        let other = newTab(background: true)
        add([source, other], to: 0, title: "Stores")
        let group = layout.groupOf(source.number)
        tile([source, other], as: "side-by-side")
        guard source.postPage, source.view.canGoBack, let temporary = reopen(source, inContainer: nil),
              source.existingView == nil, active === temporary, temporary.temporary,
              temporary.space == shared.identifier, layout.groupOf(temporary.number) == group,
              paneTabs == [temporary, other], reopen(source, inContainer: nil) == nil else {
            throw CocoaError(.fileReadCorruptFile)
        }
        try await wait(temporary, "Absent")
        let temporaryStore = temporary.view.configuration.websiteDataStore
        guard !temporaryStore.isPersistent, temporaryStore !== store, !temporary.view.canGoBack, !temporary.postPage,
              temporary.page?.temporary == true, core.windows.flatMap(\.tabs).contains(where: {
                  $0.temporary && $0.container == temporary.container
              }) else { throw CocoaError(.fileReadNoPermission) }
        temporary.open(origin + "/set")
        try await wait(temporary, "Set")
        let child = newTab(source: temporary)
        child.open(origin + "/check")
        try await wait(child, "Present")
        guard child.view.configuration.websiteDataStore === temporaryStore, inheritedContainer == 0 else {
            throw CocoaError(.fileReadNoPermission)
        }
        close(child)
        reopen()
        let reopened = active!
        try await wait(reopened, "Present")
        guard reopened.view.configuration.websiteDataStore === temporaryStore else { throw CocoaError(.fileReadNoPermission) }
        newContainerTab(nil)
        let fresh = active!
        fresh.open(origin + "/check")
        try await wait(fresh, "Absent")
        guard fresh.container != temporary.container, fresh.view.configuration.websiteDataStore !== temporaryStore,
              let namedTab = reopen(reopened, inContainer: named.container), active === fresh else {
            throw CocoaError(.fileReadNoPermission)
        }
        try await wait(namedTab, "Present")
        guard namedTab.view.configuration.websiteDataStore === store, !namedTab.view.canGoBack else {
            throw CocoaError(.fileReadNoPermission)
        }
        pin(namedTab, favorite: false)
        pinID = namedTab.pinID
        guard !pinID.isEmpty, let reset = reopen(namedTab, inContainer: 0), reset.pinID == pinID,
              core.pins.first(where: { $0.page.pinID == pinID })?.page.container == 0 else {
            throw CocoaError(.fileReadUnknown)
        }
        let secret = newTab(hidden: true)
        guard reopen(secret, inContainer: nil) == nil, secret.container == 0 else { throw CocoaError(.fileReadNoPermission) }
        close(secret)
        core.newTabContainer = -1
        select(temporary)
        newBlankTab()
        guard active.container == named.container else { throw CocoaError(.fileReadUnknown) }
        select(start)
        newBlankTab()
        guard active.temporary, active.container != temporary.container else { throw CocoaError(.fileReadNoPermission) }
        let freshID = fresh.container
        close(fresh)
        guard profile.temporary.contains(freshID) else { throw CocoaError(.fileReadNoPermission) }
        clearHistory()
        guard !profile.temporary.contains(freshID), temporary.temporary,
              temporary.view.configuration.websiteDataStore === temporaryStore else {
            throw CocoaError(.fileReadNoPermission)
        }
        print("Containers verified fresh GET after POST, cookie and Back isolation, temporary reopen and cleanup, group, split, background, pin, private and default choices")
    }

    private func checkContainerHistory(port: UInt16) async throws {
        let before = Set(tabs), start = active!
        let origin = "http://127.0.0.1:\(port)/history/"
        clearHistory()
        addSpace("Journal", separate: true)
        let owner = activeSpace, id = owner.container
        defer {
            select(start)
            for tab in tabs where !before.contains(tab) { close(tab) }
            if core.hasOwnHistory(id) { _ = setOwnHistory(id, enabled: false) }
            deleteSpace(owner)
            clearHistory()
        }
        guard id != 0, setOwnHistory(id, enabled: true).isEmpty,
              ownsSeparateHistory(owner), !core.removeSpace(owner.identifier) else {
            throw CocoaError(.fileWriteUnknown)
        }
        func load(_ tab: Tab, _ number: String) async throws {
            let url = origin + number
            tab.open(url)
            for _ in 0..<400 {
                if !tab.loading, tab.existingView?.title == "History " + number,
                   core.history(in: tab.container).contains(where: { $0.address == url }) { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            throw CocoaError(.fileReadUnknown)
        }
        let journal = active!
        try await load(journal, "1")
        let regular = newTab(container: 0)
        try await load(regular, "2")
        guard core.history.map(\.address) == [origin + "2"],
              core.history(in: id).map(\.address) == [origin + "1"] else {
            throw CocoaError(.fileReadNoPermission)
        }
        select(start)
        close(regular)
        close(journal)
        clearOwnHistory(id)
        guard core.history(in: id).isEmpty, core.hasOwnHistory(id), canReopen else {
            throw CocoaError(.fileReadNoPermission)
        }
        reopen()
        guard active.container == 0, !canReopen else { throw CocoaError(.fileReadNoPermission) }
        let fresh = newTab(container: id)
        try await load(fresh, "3")
        guard setOwnHistory(id, enabled: false, merge: true).isEmpty,
              Set(core.history.map(\.address)) == Set([origin + "2", origin + "3"]),
              !core.hasOwnHistory(id) else { throw CocoaError(.fileReadNoPermission) }
        print("Own history verified separate visits, scoped clearing, closed tabs, owner protection and merge")
    }

    private func checkSpaceTheme(_ space: SummitSpace) throws {
        let choice = SummitSpaceTheme(colors: [0xff0000, 0x0000ff], angle: 90, strength: 80, grain: 30)
        guard core.changeSpaceTheme(space.identifier, theme: choice),
              let theme = core.spaces.first(where: { $0.identifier == space.identifier })?.theme else {
            throw CocoaError(.fileWriteUnknown)
        }
        spacesChanged()
        for dark in [false, true] {
            let paint = theme.paint(dark: dark, accent: 0x0088cc)
            let renderer = ImageRenderer(content: SidebarGradient(paint: paint).frame(width: 160, height: 90))
            var pixels = [UInt8](repeating: 0, count: 8)
            guard let image = renderer.cgImage, pixels.withUnsafeMutableBytes({ buffer -> Bool in
                guard let context = CGContext(data: buffer.baseAddress, width: 2, height: 1, bitsPerComponent: 8,
                        bytesPerRow: 8, space: CGColorSpaceCreateDeviceRGB(),
                        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
                context.interpolationQuality = .high
                context.draw(image, in: CGRect(x: 0, y: 0, width: 2, height: 1))
                return true
            }), pixels[0] > pixels[2], pixels[6] > pixels[4] else {
                print("Unexpected sidebar gradient in dark mode=\(dark) \(pixels)")
                throw CocoaError(.fileReadCorruptFile)
            }
        }
        print("Sidebar gradient rendered in light and dark modes")
    }

    private func checkSpaces(port: UInt16) async throws {
        let start = active!
        let original = Set(tabs)
        let saved = Set(core.spaces.map(\.identifier))
        var pinID = ""
        defer {
            select(start)
            for tab in tabs where !original.contains(tab) { close(tab) }
            if !pinID.isEmpty { pinChanged(core.unpin(pinID)) }
            for space in core.spaces where !saved.contains(space.identifier) && space.identifier != "home" {
                deleteSpace(space)
            }
            clearHistory()
        }
        let page = newTab()
        let web = page.view
        let store = web.configuration.websiteDataStore
        let container = page.container
        for index in 1...2 {
            page.open("http://127.0.0.1:\(port)/history/\(index)")
            for _ in 0..<300 {
                if !web.isLoading && web.title == "History \(index)" && !page.loading { break }
                try await Task.sleep(for: .milliseconds(50))
            }
            guard web.title == "History \(index)" else { throw CocoaError(.fileReadUnknown) }
        }
        _ = try await web.evaluateJavaScript("document.querySelector('textarea').value='work in progress'")
        let document = page.document
        let other = newTab()
        add([page, other], to: 0, title: "Projects")
        let group = layout.groupOf(page.number)
        tile([page, other], as: "side-by-side")
        select(page)
        layout.clearChanges()
        addSpace("Study", separate: true, icon: "S", moving: page)
        guard let study = core.spaces.first(where: { $0.name == "Study" }),
              study.container != 0, study.mark == "S", active !== page, active.space == start.space,
              page.space == study.identifier, !visibleTabs.contains(page), layout.tiles(page.number).isEmpty,
              groupMembers(group) == [other], layout.undoName == "Move Tab to Space" else {
            print("Space move did not keep the source visible or leave the split")
            throw CocoaError(.fileReadUnknown)
        }
        let home = activeSpace
        restoreLayout(redo: false)
        guard page.space == home.identifier, layout.tiles(page.number) == [page, other].numbers,
              groupMembers(group) == [page, other] else { throw CocoaError(.fileReadCorruptFile) }
        restoreLayout(redo: true)
        guard page.space == study.identifier, layout.tiles(page.number).isEmpty else { throw CocoaError(.fileReadCorruptFile) }
        guard let index = core.spaces.firstIndex(where: { $0.identifier == study.identifier }),
              addressCommands("Go to Space \(index + 1)", for: active, compact: false).first?.identifier == "space-\(index + 1)" else {
            throw CocoaError(.fileReadCorruptFile)
        }
        tabCommands(for: active, compact: false)["space-\(index + 1)"]?()
        guard active === page, web === page.existingView, page.document == document, web.canGoBack,
              page.container == container, web.configuration.websiteDataStore === store,
              try await web.evaluateJavaScript("document.querySelector('textarea').value") as? String == "work in progress"
            else { throw CocoaError(.fileReadCorruptFile) }
        try checkSpaceTheme(study)
        let local = newTab()
        guard local.container == study.container, local.view.configuration.websiteDataStore !== store else {
            throw CocoaError(.fileReadNoPermission)
        }
        // Last selection wins, even if a different tab was opened later in
        // the background. Switching spaces never reveals a private page.
        let background = newTab(background: true)
        let secret = newTab(hidden: true)
        move(secret, toSpace: home.identifier)
        guard secret.space == study.identifier else { throw CocoaError(.fileReadNoPermission) }
        showSpace(home)
        cycleSpace(previous: false)
        guard active === local, !active.hidden else { throw CocoaError(.fileReadNoPermission) }
        close(secret)
        move(background, toSpace: home.identifier)
        guard active === local, background.space == home.identifier, !visibleTabs.contains(background) else {
            throw CocoaError(.fileReadCorruptFile)
        }
        select(page)
        pin(page, favorite: true)
        pinID = page.pinID
        guard !pinID.isEmpty else { throw CocoaError(.fileWriteUnknown) }
        showSpace(home)
        showSpace(study)
        guard active === local else { throw CocoaError(.fileReadUnknown) }
        move(page, toSpace: home.identifier)
        guard page.space == home.identifier, page.document == document,
              core.pins.contains(where: { $0.page.pinID == pinID && !$0.favorite && $0.page.space == home.identifier }),
              core.windows.contains(where: { window in window.tabs.contains {
                  $0.pinID == pinID && $0.space == home.identifier && $0.container == container
              } }) else { throw CocoaError(.fileReadCorruptFile) }
        deleteSpace(study)
        guard local.space == home.identifier, local.container == study.container,
              background.container == study.container, page.document == document else { throw CocoaError(.fileReadNoPermission) }
        print("Spaces verified live draft, Back history, isolated stores, selection, privacy, group, split undo, pins and deletion")
    }

    private func checkTabLabels() throws {
        let selected = active!
        let page = newTab(background: true)
        defer {
            close(page)
            layout.clearChanges()
        }
        page.title = "Page title"
        layout.clearChanges()
        customize(page, name: page.title, icon: "")
        guard layout.undoName.isEmpty, page.tabName.isEmpty else { throw CocoaError(.fileReadUnknown) }
        customize(page, name: "  Lab   notes ", icon: "📝")
        guard page.label == "Lab notes", page.tabIcon == "📝", layout.undoName == "Rename Tab" else {
            throw CocoaError(.fileReadUnknown)
        }
        page.title = "Updated title"
        let later = newTab(background: true)
        defer { close(later) }
        restoreLayout(redo: false)
        guard page.label == "Updated title", page.tabIcon.isEmpty, layout.redoName == "Rename Tab",
              tabs.contains(later), selected === active else { throw CocoaError(.fileReadUnknown) }
        customize(page, name: "", icon: "")
        restoreLayout(redo: true)
        guard page.label == "Lab notes", page.title == "Updated title", page.tabIcon == "📝" else {
            throw CocoaError(.fileReadUnknown)
        }
        customize(page, name: page.tabName, icon: "AB")
        guard layout.undoName == "Change Tab Icon", page.tabIcon == "AB" else { throw CocoaError(.fileReadUnknown) }
        restoreLayout(redo: false)
        guard page.label == "Lab notes", page.tabIcon == "📝" else { throw CocoaError(.fileReadUnknown) }
        restoreLayout(redo: false)
        guard page.label == "Updated title", page.tabName.isEmpty, page.tabIcon.isEmpty,
              tabs.contains(later), selected === active else { throw CocoaError(.fileReadUnknown) }
        print("Tab label undo verified name, icon, changed page title, selection, later tab and redo after a no-op")
    }

    private func checkGroupDrops() async throws {
        func decode<T: Transferable>(_ item: T) async throws -> StripDrop {
            let provider = NSItemProvider()
            provider.register(item)
            return try await withCheckedThrowingContinuation { continuation in
                _ = provider.loadTransferable(type: StripDrop.self) { continuation.resume(with: $0) }
            }
        }
        let start = active!
        let a = newTab(background: true), b = newTab(background: true), c = newTab(background: true)
        let d = newTab(background: true), e = newTab(background: true)
        let secret = newTab(hidden: true, background: true)
        defer {
            select(start)
            for tab in [a, b, c, d, e, secret] { close(tab) }
            layout.clearChanges()
        }
        add([a, b], to: 0, title: "Collection")
        let outer = layout.groupOf(a.number)
        add(b, to: 0, title: "Child", parent: outer)
        let child = layout.groupOf(b.number)
        add(d, to: 0, title: "Desk")
        let desk = layout.groupOf(d.number)
        layout.collapse(child, state: true)
        layoutChanged()
        let stale = groupDrag(outer)
        let tab = try await decode(TabDrag(id: c.dragID))
        guard dropOnHeader([tab], group: child, position: 0.5), groupMembers(child) == [b, c],
              !dropOnStrip([.group(stale)], target: e, position: 1) else { throw CocoaError(.fileReadUnknown) }
        let group = try await decode(groupDrag(outer))
        // The shared undo stack combines actions within 100 ms. Separate
        // the setup from the one drag whose undo state we want to check.
        layout.clearChanges()
        guard !dropOnStrip([group], target: secret, position: 0),
              !dropOnHeader([group], group: child, position: 0.5),
              dropOnHeader([group], group: desk, position: 0.9),
              Array(tabs.suffix(6)) == [d, a, b, c, e, secret], layout.undoName == "Move Group" else {
            throw CocoaError(.fileReadNoPermission)
        }
        restoreLayout(redo: false)
        guard Array(tabs.suffix(6)) == [a, b, c, d, e, secret] else { throw CocoaError(.fileReadUnknown) }
        restoreLayout(redo: true)
        guard Array(tabs.suffix(6)) == [d, a, b, c, e, secret],
              dropOnHeader([group], group: desk, position: 0.5),
              layout.groups(tabs.numbers).contains(where: { $0.path == "Desk / Collection / Child" && $0.collapsed }),
              dropOnStrip([group], target: e, position: 1),
              groupMembers(desk) == [d], groupMembers(outer) == [a, b, c], active === start else {
            throw CocoaError(.fileReadCorruptFile)
        }
        print("Group drag verified tab and group providers, nesting, order, undo, redo, stale membership and private boundaries")
        #if os(macOS)
        // A group list includes children of folded subgroups, even when
        // name and icon were set before the first page loaded.
        customize(b, name: "Field notes", icon: "FN")
        customize(c, name: "Lab notes", icon: "")
        add(secret, to: 0, title: "Private")
        cards.showGroup(layout.groupOf(secret.number), in: self)
        guard cards.group == nil, groupPages(outer, matching: "  ") == [a, b, c],
              groupPages(outer, matching: "NOTES") == [b, c],
              groupPages(outer, matching: "notes field") == [b],
              groupPages(outer, matching: "absent").isEmpty else { throw CocoaError(.fileReadUnknown) }
        cards.showGroup(outer, in: self)
        guard cards.group == outer, cards.locked, active === start else { throw CocoaError(.fileReadUnknown) }
        func searchField(_ view: NSView) -> GroupSearchField? {
            if let field = view as? GroupSearchField { return field }
            for child in view.subviews {
                if let field = searchField(child) { return field }
            }
            return nil
        }
        guard let root = nativeWindow?.contentView else { throw CocoaError(.fileReadUnknown) }
        for _ in 0..<60 {
            if searchField(root)?.currentEditor() != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard let field = searchField(root), let editor = field.currentEditor() as? NSTextView,
              nativeWindow?.firstResponder === editor, let delegate = field.delegate else {
            print("Group filter focus failed, presented=\(cards.group == outer), locked=\(cards.locked), "
                  + "attached=\(searchField(root)?.window != nil), key=\(nativeWindow?.isKeyWindow == true), "
                  + "editing=\(searchField(root)?.currentEditor() != nil), "
                  + "responder=\(String(describing: nativeWindow?.firstResponder.map { type(of: $0) }))")
            throw CocoaError(.fileReadUnknown)
        }
        editor.insertText("notes", replacementRange: editor.selectedRange())
        try await Task.sleep(for: .milliseconds(150))
        guard editor.string == "notes",
              delegate.control?(field, textView: editor, doCommandBy: #selector(NSResponder.moveDown(_:))) == true else {
            throw CocoaError(.fileReadUnknown)
        }
        try await Task.sleep(for: .milliseconds(150))
        guard delegate.control?(field, textView: editor, doCommandBy: #selector(NSResponder.insertNewline(_:))) == true else {
            throw CocoaError(.fileReadUnknown)
        }
        guard cards.group == nil, !cards.locked, active === c,
              stripRows.contains(where: { $0.header && $0.number == child && $0.collapsed }) else {
            throw CocoaError(.fileReadUnknown)
        }
        print("Group list verified folded children, blank tabs, private exclusion, filter focus, word matching, Down and Return")
        #endif
    }

    // Verify the actual web views in the scene, not just the layout model.
    private func checkTabLayouts(port: UInt16) async throws {
        #if os(iOS)
        guard UIDevice.current.userInterfaceIdiom == .pad else { return }
        #else
        verticalTabs = true
        defer {
            core.addressInSidebar = false
            changeSidebar(collapsed: false)
            verticalTabs = false
        }
        // The start page has no live web view to take first responder
        // between repeated uses of Open Location.
        focusMode = true
        for _ in 0..<2 {
            try await Task.sleep(for: .milliseconds(200))
            focusAddress = true
            for _ in 0..<50 {
                if (nativeWindow?.firstResponder as? NSTextView)?.isFieldEditor == true { break }
                try await Task.sleep(for: .milliseconds(50))
            }
            guard (nativeWindow?.firstResponder as? NSTextView)?.isFieldEditor == true else {
                print("Open Location revealed the field but did not focus it on the start page")
                throw CocoaError(.fileReadUnknown)
            }
            resetChrome()
        }
        focusMode = false
        core.addressInSidebar = true
        #endif
        let start = active!
        let pages = (1...4).map { index in
            let configuration = WKWebViewConfiguration()
            configuration.websiteDataStore = .nonPersistent()
            let tab = newTab(configuration: configuration)
            tab.load(URLRequest(url: URL(string: "http://127.0.0.1:\(port)/tile/\(index)")!))
            return tab
        }
        defer {
            select(start)
            for tab in pages { close(tab) }
        }
        #if os(macOS)
        try await clickStripButton(pages[1], modifiers: .command, expecting: [pages[1], pages[3]])
        guard active === pages[3], selection(at: pages[1]) == [pages[1], pages[3]],
              selection(at: pages[0]) == [pages[0]],
              selectedAddresses(at: pages[3]) == pages[1].address + "\n" + pages[3].address else {
            throw CocoaError(.fileReadCorruptFile)
        }
        let other = newTab(hidden: true, background: true)
        highlight(other, selected: true)
        guard !stripSelection(other), selection(at: other) == [other] else { throw CocoaError(.fileReadNoPermission) }
        close(other)
        let disposable = newTab(background: true)
        disposable.space = "another-space"
        highlight(disposable, selected: true)
        guard !stripSelection(disposable) else { throw CocoaError(.fileReadNoPermission) }
        close(disposable)
        clickTab(pages[3], modifiers: .command)
        guard active === pages[1] && highlighted.isEmpty else { throw CocoaError(.fileReadUnknown) }
        clickTab(pages[3], modifiers: [])
        try await clickStripButton(pages[0], modifiers: .shift, expecting: pages)
        add(selection(at: active), to: 0, title: "Research")
        let temporary = newTab()
        highlight(pages[3], selected: true)
        highlight(pages[1], selected: true)
        guard selectedAddresses(at: temporary) == pages[1].address + "\n" + pages[3].address else {
            throw CocoaError(.fileReadCorruptFile)
        }
        close(temporary)
        guard active === pages[1], selection(at: active) == [pages[1], pages[3]] else { throw CocoaError(.fileReadUnknown) }
        tile(selection(at: active), as: "side-by-side")
        guard paneTabs == [pages[1], pages[3]] else { throw CocoaError(.fileReadUnknown) }
        separate(pages[1], all: true)
        // Tiling brings the two members together. Restore their original
        // order before testing subgroup positions below.
        layout.move(pages[2].number, relativeTo: pages[1].number, after: true)
        layoutChanged()
        select(pages[3])
        guard highlighted.isEmpty else { throw CocoaError(.fileReadUnknown) }
        print("Tab selection verified nonadjacent addresses, privacy, toggling, range selection and grouping")
        #else
        add(pages[0], to: 0, title: "Research")
        #endif
        let outer = layout.groupOf(pages[0].number)
        #if os(iOS)
        for tab in pages.dropFirst() { add(tab, to: outer) }
        #endif
        add(pages[2], to: 0, title: "Notes", parent: outer)
        let inner = layout.groupOf(pages[2].number)
        add(pages[3], to: inner)
        layout.collapse(inner, state: true)
        layoutChanged()
        guard outer != 0, inner != 0, outer != inner, groupMembers(outer) == pages,
              stripRows.contains(where: { $0.header && $0.path == "Research / Notes" }),
              !stripRows.contains(where: { $0.number == pages[2].number }),
              stripRows.contains(where: { $0.number == pages[3].number }) else {
            print("Tab group order or collapsed selection was lost")
            throw CocoaError(.validationMissingMandatoryProperty)
        }
        cycle(-1)
        guard active === pages[1] else { throw CocoaError(.fileReadUnknown) }
        #if os(macOS)
        clickTab(pages[0], modifiers: .shift)
        guard selection(at: active) == Array(pages.prefix(2)) else { throw CocoaError(.fileReadCorruptFile) }
        #endif
        layout.collapse(inner, state: false)
        selectNumber(9)
        guard active === pages[3] else { throw CocoaError(.fileReadUnknown) }
        tileGroup(outer)
        var previousFrames: [CGRect] = []
        var ready = false
        for _ in 0..<400 {
            let current = pages.map { $0.view.convert($0.view.bounds, to: nil) }
            // WebKit can finish before the change reaches the progress bar.
            // Only compare frames from two consecutive finished layouts.
            let loaded = pages.enumerated().allSatisfy { i, tab in
                tab.view.title == "Page \(i + 1)" && !tab.loading && !tab.view.isLoading
                    && tab.view.window != nil && tab.view.bounds.width > 40
            }
            if loaded && current == previousFrames { ready = true; break }
            previousFrames = loaded ? current : []
            try await Task.sleep(for: .milliseconds(50))
        }
        guard ready, paneTabs == pages, pages.allSatisfy({ $0.view.window != nil && !canUnload($0) }) else {
            print("Expected four attached web views. Selected \(active.number), panes \(paneTabs.numbers)")
            for tab in pages {
                print("Page \(tab.number) attached=\(tab.view.window != nil) frame=\(tab.view.frame) title=\(tab.view.title ?? "-") failure=\(tab.failure ?? "-")")
            }
            throw CocoaError(.fileReadUnknown)
        }
        var frames = [CGRect]()
        for (index, tab) in pages.enumerated() {
            let frame = previousFrames[index]
            let value = try await tab.view.evaluateJavaScript("document.querySelector('h1').textContent")
            guard value as? String == "Page \(index + 1)", frame.width > 40, frame.height > 40,
                  !frames.contains(where: { $0.intersects(frame) }) else {
                print("Unexpected tile \(index) at \(frame), existing frames \(frames)")
                throw CocoaError(.fileReadCorruptFile)
            }
            frames.append(frame)
        }
        print("Four live WebKit panes: \(frames)")
        #if os(macOS)
        try await checkMeter(pages[0], panes: pages)
        try await checkChrome(pages: pages, original: frames)
        #else
        // A sidebar must take space from the existing grid without
        // replacing its pages. Exercise the smallest and largest widths.
        let documents = pages.map(\.document)
        let originalWidth = frames[0].width
        func waitForWidth(_ step: String, _ matches: (CGFloat) -> Bool) async throws -> CGFloat {
            for _ in 0..<120 {
                let width = pages[0].view.bounds.width
                if matches(width), pages.map(\.document) == documents,
                   pages.allSatisfy({ $0.view.window != nil && abs($0.view.bounds.width - width) < 2 }) {
                    return width
                }
                try await Task.sleep(for: .milliseconds(50))
            }
            print("iPad sidebar failed at", step, originalWidth, pages.map { $0.view.bounds.width })
            throw CocoaError(.fileReadCorruptFile)
        }
        changeSidebar(collapsed: false, width: 150)
        verticalTabs = true
        let narrow = try await waitForWidth("show") { $0 < originalWidth - 65 }
        changeSidebar(collapsed: false, width: 480)
        let wide = try await waitForWidth("resize") { $0 < narrow - 30 && $0 > originalWidth * 0.46 }
        changeSidebar(collapsed: true)
        let folded = try await waitForWidth("collapse") { $0 > narrow + 30 && $0 < originalWidth - 15 }
        verticalTabs = false
        changeSidebar(collapsed: false, width: 0)
        _ = try await waitForWidth("restore") { abs($0 - originalWidth) < 2 }
        print("iPad vertical tabs kept four pages live through sidebar changes", originalWidth, narrow, wide, folded)
        #endif
        let expected = [("pane-left", 2), ("pane-up", 0), ("pane-right", 1), ("pane-down", 3)]
        guard pane(towards: "pane-down") == nil, pane(towards: "pane-right") == nil,
              tabCommands(for: active, compact: true)["pane-left"] == nil,
              addressCommands("Pane on the Left", for: active, compact: false).first?.identifier == "pane-left" else {
            throw CocoaError(.fileReadCorruptFile)
        }
        for (id, index) in expected {
            tabCommands(for: active, compact: false)[id]?()
            guard active === pages[index], paneTabs == pages else { throw CocoaError(.fileReadCorruptFile) }
        }
        print("Directional commands selected four adjacent panes without wrapping")
        selectPane(previous: false)
        guard active === pages.first else { throw CocoaError(.fileReadUnknown) }
        layout.follow(active.number)
        guard follower(of: active) === pages[1] else { throw CocoaError(.fileReadUnknown) }
        #if os(macOS)
        // Deliver input only to this test window, without moving the system pointer.
        let leader = pages[0].view
        guard let window = leader.window else { throw CocoaError(.fileReadUnknown) }
        try await Task.sleep(for: .milliseconds(180))
        let hit = try await leader.evaluateJavaScript("""
            const link = document.createElement('a');
            link.style.cssText = 'position:fixed;inset:0;display:block';
            link.href = '/tile/3';
            document.body.appendChild(link);
            document.elementFromPoint(innerWidth / 2, innerHeight / 2) === link;
            """)
        let point = leader.convert(CGPoint(x: leader.bounds.midX, y: leader.bounds.midY), to: nil)
        guard hit as? Bool == true, let target = window.contentView?.hitTest(point),
              target === leader || target.isDescendant(of: leader) else {
            print("The page below the tab switcher did not receive the hit")
            throw CocoaError(.fileReadUnknown)
        }
        try await clickLink(in: leader)
        for _ in 0..<120 {
            if pages[1].view.title == "Page 3" || leader.title != "Page 1" { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard active === pages[0], pages[1].view.title == "Page 3", leader.title == "Page 1" else {
            print("Follower click failed. Focused leader = \(active === pages[0]), titles \(pages.map { $0.view.title ?? "-" })")
            throw CocoaError(.fileReadUnknown)
        }
        print("Primary click navigated only the follower")
        core.recentTabOrder = true
        defer { core.recentTabOrder = false }
        cards.step(self, reverse: false)
        guard active === pages[0], layout.cycleCurrent == pages[3].number, !cards.switcher else {
            throw CocoaError(.fileReadUnknown)
        }
        for _ in 0..<60 {
            if cards.switcher { break }
            try await Task.sleep(for: .milliseconds(40))
        }
        guard cards.switcher else { throw CocoaError(.fileReadUnknown) }
        cards.finish(self, commit: false)
        guard !cards.switcher, active === pages[0] else { throw CocoaError(.fileReadUnknown) }
        cards.step(self, reverse: false)
        cards.finish(self, commit: true)
        guard active === pages[3], !cards.switcher else { throw CocoaError(.fileReadUnknown) }
        select(pages[0])
        print("Card switcher deferred selection, cancelled and selected by recency")
        #endif
        let privateTab = newTab(hidden: true)
        add(privateTab, to: outer)
        guard layout.groupOf(privateTab.number) == 0, !join(privateTab, to: pages[1]), paneTabs.isEmpty else {
            throw CocoaError(.fileReadNoPermission)
        }
        close(privateTab)
        select(pages[0])
        guard paneTabs == pages else { throw CocoaError(.fileReadUnknown) }
        save()
        guard let session = core.windows.first, session.tabs.count == 4,
              session.layout.groups(session.numbers).count == 2,
              session.layout.tiles(session.numbers[0].int64Value) == session.numbers else {
            print("Regular layout not restored from session")
            throw CocoaError(.fileReadUnknown)
        }
        separate(pages[2], all: false)
        close(pages[0])
        guard active === pages[1], paneTabs.count == 2 else { throw CocoaError(.fileReadUnknown) }
        let pair = paneTabs
        tile(pair, as: "stacked")
        #if os(macOS)
        changeSidebar(collapsed: true)
        #endif
        // Use the same splitter that a drag in the real pane area moves.
        let size = CGSize(width: 900, height: 720)
        guard let divider = layout.panes(active.number, size: size).first(where: { $0.splitter && $0.horizontal }) else {
            throw CocoaError(.fileReadUnknown)
        }
        layout.resize(active.number, splitter: divider.number, position: 245, size: size)
        layoutChanged()
        var resized = false
        for _ in 0..<120 {
            let a = pair[0].view.convert(pair[0].view.bounds, to: nil)
            let b = pair[1].view.convert(pair[1].view.bounds, to: nil)
            if pair.allSatisfy({ $0.view.window != nil }), !a.intersects(b), abs(a.minX - b.minX) < 2,
               a.width > frames[0].width, abs(a.width - b.width) < 2, a.height > 40, b.height > a.height * 1.25 {
                print("Two resized live WebKit panes: \(a), \(b)")
                resized = true
                break
            }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard resized else { throw CocoaError(.fileReadUnknown) }
        #if os(macOS)
        cards.hover(pages[2], inside: true)
        for _ in 0..<90 {
            if cards.detail == pages[2].number, cards.picture(pages[2]) != nil { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        guard cards.detail == pages[2].number, cards.picture(pages[2]) != nil,
              cards.picture(active) == nil else {
            print("Expected only the background page to have a preview")
            throw CocoaError(.fileReadUnknown)
        }
        cards.clear(self)
        guard cards.detail == nil, cards.picture(pages[2]) == nil else { throw CocoaError(.fileReadUnknown) }
        print("Background tab snapshot, visible page exclusion and preview clearing verified")
        #endif
        separate(active, all: true)
        guard paneTabs.isEmpty else { throw CocoaError(.fileReadUnknown) }
        print("Tab grouping, split focus, privacy, restore and untile passed")
    }

    private func checkCookies(_ tab: Tab, port: UInt16) async -> Bool {
        func load(_ path: String, in target: Tab, expecting title: String) async -> Bool {
            let address = "http://127.0.0.1:\(port)/\(path)"
            target.load(URLRequest(url: URL(string: address)!))
            for _ in 0..<600 {
                try? await Task.sleep(for: .milliseconds(100))
                if target.failure != nil { break }
                if target.view.title == title && !target.view.isLoading { return true }
            }
            print("Private navigation failed at \(path), got \(target.view.title ?? "no title"), \(target.failure ?? "timeout")")
            return false
        }
        guard await load("media", in: tab, expecting: "Encrypted playback verified") else { return false }
        pin(tab, favorite: true)
        guard tab.pinID.isEmpty, core.pins.isEmpty else { return false }
        print("Encrypted HLS playback verified")
        fflush(stdout)
        guard await load("set", in: tab, expecting: "Set") else { return false }
        #if os(iOS)
        // An EasyList script rule must block the third-party path only.
        // Load the control on the same loopback server to catch connection failures.
        let filtered = try? await tab.view.callAsyncJavaScript("""
            const load = url => new Promise(resolve => {
                const script = document.createElement('script');
                script.onload = () => resolve(true);
                script.onerror = () => resolve(false);
                script.src = url;
                document.head.append(script);
            });
            const thirdParty = 'http://localhost:' + location.port;
            return await load(thirdParty + '/control.js') && await load('/ads/custom_ads.js')
                && !(await load(thirdParty + '/ads/custom_ads.js'));
            """, arguments: [:], in: nil, contentWorld: .defaultClient)
        guard filtered as? Bool == true else {
            print("System WebKit failed third-party script filter check")
            return false
        }
        print("System WebKit blocked a third-party script and loaded both controls")
        #endif
        let second = newTab(hidden: true)
        #if os(macOS)
        await cards.capture(tab)
        guard cards.picture(tab) == nil else { return false }
        #endif
        #if targetEnvironment(simulator)
        // This isolated test tab only requests /check and /download from
        // the fixture. Simulator's Safe Browsing service can leave every
        // lookup unanswered, which holds a download indefinitely. Don't
        // depend on that external service for this offline test.
        second.view.configuration.preferences.isFraudulentWebsiteWarningEnabled = false
        #endif
        guard await load("check", in: second, expecting: "Present") else { return false }
        #if os(iOS)
        guard Self.downloadTooLarge(1025, available: 1024), !Self.downloadTooLarge(1024, available: 1024),
              !Self.downloadTooLarge(-1, available: 0), !Self.downloadTooLarge(1025, available: nil) else { return false }
        #endif
        // The navigation must become a download even for displayable HTML.
        #if os(iOS)
        guard let presenter = second.view.window?.rootViewController else {
            print("No attached window for the download test")
            return false
        }
        #endif
        let attachment = URL(string: "http://127.0.0.1:\(port)/download")!
        second.load(URLRequest(url: attachment))
        for _ in 0..<600 {
            if !downloads.isEmpty || !visiblePaused.isEmpty || notice != nil || second.failure != nil { break }
            try? await Task.sleep(for: .milliseconds(100))
        }
        guard let file = downloads.first, file.lastPathComponent == "summit-test.bin",
              file.path.hasPrefix(smokeProfileURL.path),
              (try? String(contentsOf: file, encoding: .utf8))?.contains("<title>Present</title>") == true,
              core.downloadNames().isEmpty else {
            print("Private attachment download failed, files=\(downloads.count) transfers=\(transfers.count) "
                  + "paused=\(paused.count) loading=\(second.view.isLoading) private=\(active.hidden), "
                  + (notice ?? second.failure ?? "no reported error"))
            return false
        }
        print("Private attachment file verified")
        #if os(iOS)
        // The delegate sets panel as it finishes the download. Wait for
        // UIKit to present the sheet before dismissing it or closing its tab.
        func downloadsSheet(visible: Bool) async -> Bool {
            for _ in 0..<200 {
                let sheet = presenter.presentedViewController
                if visible {
                    if let sheet, panel == .downloads, sheet.viewIfLoaded?.window != nil,
                       !sheet.isBeingPresented, sheet.transitionCoordinator == nil { return true }
                } else if sheet == nil && presenter.transitionCoordinator == nil { return true }
                try? await Task.sleep(for: .milliseconds(50))
            }
            print("Timed out waiting for Downloads to \(visible ? "appear" : "close")")
            return false
        }
        guard await downloadsSheet(visible: true) else { return false }
        print("Private Downloads sheet presented")
        #endif
        panel = nil
        #if os(iOS)
        guard await downloadsSheet(visible: false) else { return false }
        print("Private Downloads sheet dismissed")
        #endif
        select(tabs[0])
        guard !active.hidden && downloads.isEmpty && visibleTransfers.isEmpty && visiblePaused.isEmpty else { return false }
        select(second)
        guard downloads.first == file else { return false }
        close(second)
        close(tab)
        let fresh = newTab(hidden: true)
        guard downloads.isEmpty, FileManager.default.fileExists(atPath: file.path),
              await load("fresh", in: fresh, expecting: "Absent") else { return false }
        guard !(await fresh.saveOffline()), core.reading.isEmpty else { return false }
        print("Private download kept its file without a history entry")
        let previous = fresh.view
        guard !canUnload(fresh) else { return false }
        select(tabs[0])
        unload(fresh)
        guard fresh.unloaded, fresh.existingView == nil else { return false }
        select(fresh)
        for _ in 0..<300 {
            if fresh.view.title == "Absent" && !fresh.view.isLoading { break }
            try? await Task.sleep(for: .milliseconds(100))
        }
        guard fresh.view !== previous, !fresh.unloaded, fresh.view.title == "Absent",
              fresh.view.url?.path == "/fresh", !fresh.view.isLoading else { return false }
        print("Unloaded private tab reloaded in a fresh web view")
        close(fresh)
        print("Private tabs shared a cookie and discarded it on last close")
        guard core.history.isEmpty && core.windows.isEmpty else { return false }
        let configuration = WKWebViewConfiguration()
        configuration.websiteDataStore = .nonPersistent()
        let article = newTab(configuration: configuration)
        guard await load("offline", in: article, expecting: "Absent"),
              await article.saveOffline(), core.unread(article.address),
              let local = core.offlineFile(article.address) else {
            print("Offline save failed")
            return false
        }
        let address = article.address
        pin(article, favorite: true)
        guard let favorite = core.pins.first, favorite.favorite, favorite.available,
              !article.pinID.isEmpty, favorite.page.pinID == article.pinID else { return false }
        let count = tabs.count
        openPin(favorite)
        guard active === article, tabs.count == count else { return false }
        close(article)
        guard core.pins.count == 1, core.unpin(favorite.page.pinID), core.pins.isEmpty else { return false }
        print("Private pin refused, favorite reused its tab and survived closing it")
        guard let document = PDFDocument(url: local), document.pageCount > 0,
              document.string?.contains("Absent") == true else {
            print("Offline PDF could not be read after closing the tab")
            return false
        }
        core.removeReading(address)
        clearHistory()
        guard core.reading.isEmpty, !FileManager.default.fileExists(atPath: local.path) else { return false }
        print("Saved a regular page offline, read it after closing and removed its copy")
        return true
    }

    private func checkPlayer(_ tab: Tab) async throws {
        #if os(macOS)
        guard await tab.hasActivePlayback() else {
            print("Bulk cleanup did not recognize a playing video")
            throw CocoaError(.fileReadCorruptFile)
        }
        // A working picker alone is insufficient. Check the actual player
        // before intercepting the presentation calls below.
        guard try await tab.view.evaluateJavaScript("""
            document.querySelector('video').webkitSupportsPresentationMode('picture-in-picture')
            """) as? Bool == true else {
            print("The Mac video player does not support Picture in Picture")
            throw CocoaError(.fileReadCorruptFile)
        }
        // Exercise the shared picker on real video, intercepting only
        // presentation so a floating window cannot disrupt other tests.
        let picture = try await tab.view.callAsyncJavaScript("""
            const toggle = async () => { \(SummitCore.pictureScript()) };
            const video = document.querySelector('video');
            let current = null;
            Object.defineProperties(document, {
                pictureInPictureEnabled: { value: true },
                pictureInPictureElement: { get() { return current; } },
                exitPictureInPicture: { value: async () => { current = null; } }
            });
            video.requestPictureInPicture = async () => { current = video; };
            video.setAttribute('disablepictureinpicture', '');
            try { if (await toggle()) return false; }
            finally { video.removeAttribute('disablepictureinpicture'); }
            return await toggle() && current === video && await toggle() && current === null
                && !video.hasAttribute('data-summit-pip');
            """, arguments: [:], in: nil, contentWorld: .world(name: "works.airos.summit.testVideo"))
        guard picture as? Bool == true, tab.setTabMuted(true), tab.view.summitMutedState() & 1 != 0 else {
            print("Could not pick the playing video or mute its tab", picture as Any)
            throw CocoaError(.fileReadCorruptFile)
        }
        #endif
        let expected = tab.document
        guard mediaTabs.contains(tab), mediaTabs.allSatisfy(\.hidden),
              let playing = try await tab.player(.status, document: expected), !playing.paused, playing.muted,
              try await tab.player(.pause, document: UUID()) == nil,
              try await tab.player(.status, document: expected)?.paused == false,
              let paused = try await tab.player(.pause, document: expected), paused.paused, paused.seekable else {
            print("Could not isolate, read or pause the active player")
            throw CocoaError(.fileReadCorruptFile)
        }
        // Looping makes the pause position unpredictable. Avoid a no-op
        // seek to the frame already displayed. Require a real seeked
        // event, not just currentTime reflecting a pending seek.
        let seekValue = abs(paused.elapsed / paused.duration - 0.4) < 0.2 ? 7000 : 4000
        func verify(_ operation: String) async throws {
            print("Checking video \(operation) on the paused-frame fixture")
            fflush(stdout)
            _ = try await tab.view.callAsyncJavaScript("""
                const video = document.querySelector('video');
                if (!video) throw Error(operation + ': missing player');
                if (operation === 'pause') {
                    video.loop = false;
                    video.playbackRate = 1;
                }
                const target = seekValue / 10000;
                const ready = () => {
                    if (operation === 'play') return video.ended && video.currentTime > 0.8;
                    if (!video.paused || video.seeking || video.readyState < 2) return false;
                    if (operation === 'pause')
                        return video.seekable.length && video.seekable.end(video.seekable.length - 1) >= target * video.duration;
                    if (operation === 'seek') return video.dataset.seeked === 'yes' && Math.abs(video.currentTime / video.duration - target) < 0.1;
                    return video.muted === (operation === 'mute');
                };
                const start = performance.now();
                try {
                    while (!ready()) {
                        if (video.error || performance.now() - start > 20000)
                            throw Error(operation + ' failed: time=' + video.currentTime + '/' + video.duration +
                                ' from=' + video.dataset.from + ' target=' + target + ' seeked=' + video.dataset.seeked +
                                ' seeking=' + video.seeking + ' paused=' + video.paused + ' muted=' + video.muted +
                                ' ready=' + video.readyState + ' error=' + (video.error?.message || 'none'));
                        await new Promise(resolve => setTimeout(resolve, 50));
                    }
                    if (operation === 'pause') {
                        video.dataset.from = String(video.currentTime);
                        video.addEventListener('seeked', () => { video.dataset.seeked = 'yes'; }, {once: true});
                    }
                } finally {
                    if (operation === 'play') { URL.revokeObjectURL(video.src); video.remove(); }
                }
                """, arguments: ["operation": operation, "seekValue": seekValue], in: nil, contentWorld: .defaultClient)
        }
        try await verify("pause")
        for command in [PlayerCommand.seek, .unmute, .mute, .play] {
            let result = try await tab.player(command, document: expected, value: command == .seek ? seekValue : 0)
            guard let result, result.document == expected else {
                print("Lost the player during \(command.rawValue)")
                throw CocoaError(.fileReadCorruptFile)
            }
            try await verify(command.rawValue)
            #if os(macOS)
            guard tab.view.summitMutedState() & 1 != 0 else { throw CocoaError(.fileReadCorruptFile) }
            #endif
        }
        #if os(macOS)
        guard tab.setTabMuted(false), tab.view.summitMutedState() & 1 == 0 else {
            throw CocoaError(.fileReadCorruptFile)
        }
        print("Picture in Picture selection and independent tab and player mute verified")
        #endif
        guard try await tab.player(.status, document: expected) == nil else { throw CocoaError(.fileReadCorruptFile) }
        print("Media controls verified selection, stale command refusal, pause, seek, mute and resume")
        fflush(stdout)
    }

    // A fresh profile and nonpersistent data store. Exercise navigation in a
    // real web process without relying on a public site or a simulator login.
    func smokeTest() async {
        #if os(macOS)
        let process = ProcessInfo.processInfo
        let activity = process.beginActivity(options: .userInitiatedAllowingIdleSystemSleep, reason: "Summit browser tests")
        defer { process.endActivity(activity) }
        #endif
        // simctl attaches a pipe. Keep each completed step visible if the
        // process exits before it reaches the final result marker.
        setlinebuf(stdout)
        print("Testing private web process")
        fflush(stdout)
        #if os(iOS)
        // On a cold simulator, rule compilation and extension restoration
        // compete with the decoder and GPU. Exercise playback only once
        // the application is ready to show frames.
        await preparingRules?.value
        for _ in 0..<300 {
            if UIApplication.shared.applicationState == .active { break }
            try? await Task.sleep(for: .milliseconds(100))
        }
        guard UIApplication.shared.applicationState == .active, blockerStatus == "Summit lists ready" else {
            print("SUMMIT_SMOKE_FAILED Simulator not ready: \(UIApplication.shared.applicationState.rawValue), \(blockerStatus)")
            fflush(stdout)
            exit(1)
        }
        #endif
        let tab = newTab(hidden: true)
        let web = tab.view
        let regular = store(hidden: false, container: 0)
        let separate = store(hidden: false, container: 42)
        guard isolatedProfile, !regular.isPersistent, !separate.isPersistent,
              regular === store(hidden: false, container: 0),
              separate === store(hidden: false, container: 42),
              separate !== regular, regular !== web.configuration.websiteDataStore,
              separate !== web.configuration.websiteDataStore else {
            print("SUMMIT_SMOKE_FAILED Test site stores are not isolated")
            exit(1)
        }
        print("Temporary profile kept ordinary, named and private site stores separate")
        web.loadHTMLString("""
            <!doctype html><meta name="viewport" content="width=device-width">
            <title>Summit Test</title><h1 id="test">Summit</h1>
            <script>document.querySelector("h1").textContent += " WebKit"</script>
            """, baseURL: URL(string: "https://example.org/"))
        for _ in 0..<300 {
            try? await Task.sleep(for: .milliseconds(100))
            if web.title == "Summit Test" && !web.isLoading { break }
        }
        let value = try? await web.evaluateJavaScript("document.querySelector('h1').textContent")
        #if os(macOS)
        // Exercise a USE(SUMMIT) WebCore change in the child process as
        // well as checking the UI framework identity at startup.
        let reversed = try? await web.evaluateJavaScript("CSS.supports('counter-reset', 'reversed(section)')")
        let engineMatches = reversed as? Bool == true
        #else
        let path = Bundle(for: WKWebView.self).bundlePath
        let engineMatches = path.hasSuffix("/System/Library/Frameworks/WebKit.framework")
            && !path.hasPrefix(Bundle.main.bundlePath)
            && Bundle.main.object(forInfoDictionaryKey: "SummitEngineIdentity") == nil
        #endif
        let javascript = try? await web.evaluateJavaScript("""
            (() => {
                let result = 0;
                with ({}) { [result] = [7]; }
                const sorted = new Uint16Array([8, 7, 2]).toSorted();
                for (const language of [undefined, 'en-AU', 'fr-FR', 'en-US-u-ca-gregory-co-phonebk-nu-latn']) {
                    if (!new Intl.NumberFormat(language).format(1234.56)) return false;
                }
                return result === 7 && sorted[0] === 2 && Intl.getCanonicalLocales('iw-IL')[0] === 'he-IL'
                    && Intl.getCanonicalLocales('sh')[0] === 'sr-Latn'
                    && typeof new Intl.DateTimeFormat('zh-u-ca-chinese').format(0) === 'string';
            })()
            """)
        guard value as? String == "Summit WebKit", engineMatches,
              javascript as? Bool == true,
              !web.configuration.websiteDataStore.isPersistent,
              core.history.isEmpty, core.windows.isEmpty,
              core.resolve("example.org", privateMode: false)?.url?.scheme == "https" else {
            print("SUMMIT_SMOKE_FAILED")
            fflush(stdout)
            exit(1)
        }
        await tab.inspectMedia()
        print(tab.metrics)
        fflush(stdout)
        do {
            #if os(macOS)
            // Test the same capability with both forms of the shared
            // encryptionScheme field. No license challenge or network.
            if tab.metrics.contains("FairPlay: media keys available") {
                let schemes = try await web.callAsyncJavaScript("""
                    async function supports(encryptionScheme) {
                        try {
                            await navigator.requestMediaKeySystemAccess("com.apple.fps", [{
                                initDataTypes: ["sinf"],
                                videoCapabilities: [{contentType: 'video/mp4; codecs="avc1.42E01E"', encryptionScheme}]
                            }]);
                            return true;
                        } catch (error) {
                            if (error.name !== "NotSupportedError") throw error;
                            return false;
                        }
                    }
                    return [await supports("cbcs"), await supports("cenc")];
                    """, arguments: [:], in: nil, contentWorld: .defaultClient)
                guard schemes as? [Bool] == [true, false] else {
                    print("Unexpected FairPlay scheme support", schemes ?? "-")
                    throw CocoaError(.fileReadCorruptFile)
                }
                print("FairPlay accepted cbcs and declined cenc")
            }
            #endif
            guard let index = CommandLine.arguments.firstIndex(of: "--summit-smoke"),
                  CommandLine.arguments.indices.contains(index + 1) else { throw CocoaError(.fileNoSuchFile) }
            // Exercise the same silent H.264 clip as tests/windows/startup.html.
            let result = try await web.callAsyncJavaScript("""
                const gl = document.createElement('canvas').getContext('webgl2');
                if (!gl) throw Error('WebGL 2 unavailable');
                gl.clearColor(0, 1, 0, 1);
                gl.clear(gl.COLOR_BUFFER_BIT);
                const p = new Uint8Array(4);
                gl.readPixels(0, 0, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, p);
                if (p[0] > 10 || p[1] < 245 || p[2] > 10) throw Error('WebGL readback failed');
                const video = document.createElement('video');
                // A busy simulator can run the whole one-second clip before
                // its first compositor callback. Loop until a frame arrives.
                video.loop = video.muted = video.playsInline = true;
                video.defaultPlaybackRate = video.playbackRate = 0.5;
                document.body.prepend(video);
                const bytes = Uint8Array.from(atob(sample), c => c.charCodeAt(0));
                video.src = URL.createObjectURL(new Blob([bytes], {type:'video/mp4'}));
                try {
                    const failure = new Promise((_, reject) => {
                        video.onerror = () => reject(Error('H.264 decode failed'));
                        setTimeout(() => reject(Error('H.264 playback timed out')), 15000);
                    });
                    // AVFoundation may discard the last frame at end of stream.
                    // Sample the presented image before waiting for playback to end.
                    const frame = new Promise(resolve => video.requestVideoFrameCallback(() => {
                        const ctx = document.createElement('canvas').getContext('2d');
                        ctx.drawImage(video, 0, 0, 1, 1);
                        resolve(Array.from(ctx.getImageData(0, 0, 1, 1).data));
                    }));
                    const pixel = await Promise.race([video.play().then(() => frame), failure]);
                    const [r, g, b, a] = pixel;
                    // AVAssetImageGenerator converts this clip to sRGB (247,36,0).
                    // Accept that conversion and the (255,0,0) decoder output.
                    const red = r >= 235 && g <= 45 && b < 20 && a === 255;
                    if (video.videoWidth !== 160 || video.videoHeight !== 90 || !red)
                        throw Error('Unexpected video frame ' + video.videoWidth + 'x' + video.videoHeight + ' RGBA ' + pixel);
                    return true;
                } catch (error) { URL.revokeObjectURL(video.src); video.remove(); throw error; }
                """, arguments: ["sample": CommandLine.arguments[index + 1]], in: nil, contentWorld: .defaultClient)
            guard result as? Bool == true else { throw CocoaError(.fileReadCorruptFile) }
            print("WebGL 2 readback and H.264 frame verified")
            fflush(stdout)
            try await checkPlayer(tab)
            let gpu = try await web.callAsyncJavaScript("""
                if (!navigator.gpu) return 'WebGPU unavailable';
                const adapter = await navigator.gpu.requestAdapter();
                if (!adapter) return 'No WebGPU adapter';
                const device = await adapter.requestDevice();
                try {
                    const texture = device.createTexture({size:[1,1],format:'rgba8unorm',
                        usage:GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC});
                    const buffer = device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ});
                    const encoder = device.createCommandEncoder();
                    const pass = encoder.beginRenderPass({colorAttachments:[{
                        view:texture.createView(),loadOp:'clear',storeOp:'store',clearValue:[0,0,1,1]
                    }]});
                    pass.end();
                    encoder.copyTextureToBuffer({texture},{buffer,bytesPerRow:256},[1,1]);
                    device.queue.submit([encoder.finish()]);
                    await buffer.mapAsync(GPUMapMode.READ);
                    const [r,g,b,a] = new Uint8Array(buffer.getMappedRange());
                    if (r || g || b !== 255 || a !== 255) throw Error('WebGPU readback failed');
                    return 'WebGPU render pass and readback verified';
                } finally { device.destroy(); }
                """, arguments: [:], in: nil, contentWorld: .defaultClient)
            print(gpu as? String ?? "WebGPU status unknown")
        } catch {
            print("SUMMIT_SMOKE_FAILED \(error)")
            fflush(stdout)
            exit(1)
        }
        for _ in 0..<1500 {
            if !blockerStatus.hasPrefix("Preparing") { break }
            try? await Task.sleep(for: .milliseconds(100))
        }
        print("Rules: \(blockerStatus)")
        fflush(stdout)
        guard blockerStatus == "Summit lists ready", let port = UInt16(CommandLine.arguments.last ?? ""),
              await checkCookies(tab, port: port), tabs.count == 1, !active.hidden else {
            print("SUMMIT_SMOKE_FAILED")
            fflush(stdout)
            exit(1)
        }
        save()
        do {
            #if os(macOS)
            try await checkLinkedTabs(port: port)
            try await checkTabActions(port: port)
            try await checkPinnedTabs(port: port)
            try await checkSubmittedFocus(port: port)
            try await checkSiteKeys()
            #else
            print("Checking mobile printing")
            try await checkPrinting(port: port)
            print("Checking Find on Page")
            try await checkMobileFind(port: port)
            print("Checking mobile page capture")
            try await checkMobileCapture(port: port)
            #endif
            try await checkLiveFolders(port: port)
            try await checkFeeds(port: port)
            try await checkPageTweaks(port: port)
            try await checkSearchEngine(port: port)
            try await checkSpeech(port: port)
            try await checkBookmarks(port: port)
            try await checkFormResend(port: port)
            try await checkOpenLinks(port: port)
            try await checkMemorySaver(port: port)
            #if os(macOS)
            try await checkTaskManager(port: port)
            try await checkBusyTabs(port: port)
            #endif
            try await checkSpaces(port: port)
            try await checkContainers(port: port)
            try await checkContainerHistory(port: port)
            try checkTabLabels()
            try await checkGroupDrops()
            try await checkTabLayouts(port: port)
            #if os(macOS)
            try await checkWindowTransfers(port: port)
            try await checkSmallWindows(port: port)
            try await checkResponsiveDesign(port: port)
            for _ in 0..<3 { try await checkInspector(port: port) }
            #endif
        }
        catch {
            print("SUMMIT_SMOKE_FAILED Tab layouts \(error)")
            fflush(stdout)
            exit(1)
        }
        if #available(macOS 15.4, iOS 18.4, *) {
            do { try await checkExtensions() }
            catch {
                print("SUMMIT_SMOKE_FAILED Extension check failed \(error)")
                fflush(stdout)
                exit(1)
            }
        }
        if CommandLine.arguments.contains("--test-filters") {
            let converted = await checkFilterConversion()
            SummitFilters.stop()
            guard converted else {
                print("SUMMIT_SMOKE_FAILED")
                fflush(stdout)
                exit(1)
            }
            print("Offline filter service compiled all default groups")
        }
        if let index = CommandLine.arguments.firstIndex(of: "-SummitSyncPort") {
            guard CommandLine.arguments.indices.contains(index + 1), let port = UInt16(CommandLine.arguments[index + 1]),
                  await checkSync(port) else {
                print("SUMMIT_SMOKE_FAILED Sync")
                fflush(stdout)
                exit(1)
            }
        }
        let error = core.flush()
        guard core.warning.isEmpty, error.isEmpty else {
            print("SUMMIT_SMOKE_FAILED \(core.warning) \(error)")
            fflush(stdout)
            exit(1)
        }
        try? FileManager.default.removeItem(at: smokeProfileURL)
        print(blockerStatus == "Summit lists ready" ? "SUMMIT_SMOKE_PASSED" : "SUMMIT_SMOKE_FAILED")
        fflush(stdout)
        exit(blockerStatus == "Summit lists ready" ? 0 : 1)
    }
}
#endif

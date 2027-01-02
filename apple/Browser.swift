import SwiftUI
import WebKit

enum Panel: String, Identifiable, CaseIterable {
    case tabs = "Tabs", bookmarks = "Bookmarks", history = "History", reading = "Reading List"
    case savedDetails = "Saved Details"
    case spaces = "Spaces", extensions = "Extensions", sync = "Sync"
    case downloads = "Downloads", settings = "Settings", media = "Media and Graphics"
    var id: Self { self }
    var icon: String {
        switch self {
        case .spaces: "square.stack.3d.up"
        case .tabs: "square.on.square"
        case .bookmarks: "star"
        case .history: "clock"
        case .reading: "eyeglasses"
        case .extensions: "puzzlepiece.extension"
        case .downloads: "arrow.down.circle"
        case .settings: "gearshape"
        case .media: "play.tv"
        case .sync: "arrow.triangle.2.circlepath"
        case .savedDetails: "key"
        }
    }
}

// All windows share one profile lock and writer. Keep weak references so
// the registry never owns a closed window or keeps its private views alive.
@MainActor
final class BrowserProfile {
    static let shared = BrowserProfile()
    #if os(macOS)
    let power = BusyTabs()
    #endif
    lazy var liveFolders = LiveFolders(profile: self)
    lazy var reader = FeedService(profile: self)
    private lazy var saver = MemorySaver(profile: self)
    let core = openProfile()
    private struct Window { weak var browser: Browser? }
    private var entries: [Window] = []
    var browsers: [Browser] { entries.compactMap(\.browser) }
    private lazy var pending = core.windows
    // A restored temporary tab gets an empty, memory-only store. Only its
    // identifier and temporary flag are in the saved session.
    private(set) var temporary: Set<UInt32> = []
    private var started = false

    private init() {
        if !isolated { DeviceVault.configure(core) }
        temporary = Set(pending.flatMap(\.tabs).filter(\.temporary).map(\.container))
    }

    func attach(_ browser: Browser, restore: Bool) -> SummitWindow? {
        entries.removeAll { $0.browser == nil }
        entries.append(Window(browser: browser))
        saver.start()
        reader.start()
        #if os(macOS)
        power.start()
        #endif
        return !restore || pending.isEmpty ? nil : pending.removeFirst()
    }

    private weak var authorizing: Browser?
    private var pulse: Task<Void, Never>?

    func startSync() {
        #if os(macOS)
        core.startSync("macos", name: "Mac")
        #else
        let tablet = UIDevice.current.userInterfaceIdiom == .pad
        core.startSync(tablet ? "ipados" : "ios", name: tablet ? "iPad" : "iPhone")
        #endif
        runSync()
    }

    // Exactly one timer per profile. The service calculates its next
    // deadline. Only a live transfer needs pulses while the sheet is closed.
    func runSync(from owner: Browser? = nil) {
        if let owner, !owner.active.hidden { authorizing = owner }
        pulse?.cancel()
        pulse = nil
        let changed = core.processSync()
        if let browser = authorizing, !browser.active.hidden, browsers.contains(where: { $0 === browser }),
           let url = core.takeAuthorizationURL() {
            browser.newTab().load(URLRequest(url: url))
            authorizing = nil
        }
        if let browser = browsers.first(where: { !$0.smallWindow && $0.active != nil && !$0.active.hidden }) {
            let notice = core.openArrivals { page in
                page.space = browser.active.space
                let tab = Tab(browser, hidden: false, restored: page)
                browser.tabs.append(tab)
                if #available(macOS 15.4, iOS 18.4, *) { browser.extensions.controller.didOpenTab(tab) }
            }
            if !notice.isEmpty {
                save()
                browser.notice = notice
            }
        }
        let delay = core.nextSyncMilliseconds()
        if changed {
            browsers.first?.updateRules()
            browsers.first?.refreshTweaks()
            let pins = Dictionary(uniqueKeysWithValues: core.pins.map { ($0.page.pinID, $0) })
            for browser in browsers {
                browser.resolveSpaces()
                browser.reconcilePins(pins)
            }
        }
        if changed || owner != nil || delay != 0 {
            for browser in browsers { browser.objectWillChange.send() }
        }
        guard delay >= 0 else { return }
        pulse = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(max(delay, 100)))
            if !Task.isCancelled { self?.runSync() }
        }
    }

    func remainingWindows() -> Int {
        guard !started else { return 0 }
        started = true
        return pending.count
    }

    func freshContainer(temporary ephemeral: Bool) -> UInt32 {
        var used = Set(core.containers.map(\.container))
        used.formUnion(temporary)
        used.formUnion(containers.keys)
        used.formUnion(pending.flatMap(\.tabs).map(\.container))
        for window in browsers { used.formUnion(window.heldContainers) }
        var id: UInt32
        repeat { id = .random(in: 1...UInt32.max) } while used.contains(id)
        if ephemeral { temporary.insert(id) }
        return id
    }

    func releaseTemporaryStores() {
        guard !temporary.isEmpty else { return }
        var held = Set(pending.flatMap(\.tabs).map(\.container))
        for window in browsers { held.formUnion(window.heldContainers) }
        for id in temporary.subtracting(held) { containers[id] = nil }
        temporary.formIntersection(held)
    }

    private var releasePending = false
    func scheduleTemporaryCleanup() {
        // A window transfer or close batch can save halfway through. Wait
        // until both windows and the undo record have their final contents.
        guard !temporary.isEmpty, !releasePending else { return }
        releasePending = true
        Task { [weak self] in
            self?.releasePending = false
            self?.releaseTemporaryStores()
        }
    }

    func save() {
        scheduleTemporaryCleanup()
        core.saveWindows(browsers.filter { !$0.smallWindow }.map { $0.snapshot } + pending)
    }

    func detach(_ browser: Browser) {
        entries.removeAll { $0.browser == nil || $0.browser === browser }
        if entries.isEmpty {
            saver.stop()
            #if os(macOS)
            power.stop()
            #endif
        }
        releasePrivateStore()
        save()
    }

    func releasePrivateStore() {
        if !browsers.contains(where: { $0.tabs.contains(where: { $0.hidden }) }) {
            privateStore = nil
            for window in browsers { window.privateDownloads.removeAll() }
        }
    }

    // The engine can compile a group at a time. Retain the bundled rules
    // until every default group has a complete replacement.
    private var startedFilters = false
    private(set) var refreshed: [WKContentRuleList] = []
    var isolated: Bool { usesTestProfile }
    var updates: Bool { !isolated && core.filterDirectory != nil && UserDefaults.standard.bool(forKey: "UpdateFilters") }
    func startFilters(test: Bool = false) {
        guard (updates || test), !startedFilters, let directory = core.filterDirectory else { return }
        startedFilters = true
        SummitFilters.start(directory, online: !test) { [weak self] lists in
            guard let self else { return }
            let names = lists.map { $0.identifier.replacingOccurrences(of: "-b-", with: "-") }
            guard ["summit-network-", "summit-cname-network-", "summit-cookies-network-"].allSatisfy({ prefix in
                names.contains { $0.hasPrefix(prefix) }
            }) else { return }
            refreshed = lists
            browsers.first?.updateRules()
        }
    }

    private var extensionStore: AnyObject?
    @available(macOS 15.4, iOS 18.4, *)
    var extensions: Extensions {
        if let existing = extensionStore as? Extensions { return existing }
        let testStore = isolated ? store(hidden: false, container: 0) : nil
        let manager = Extensions(directory: core.extensionDirectory, testStore: testStore) { [weak self] in self?.browsers ?? [] }
        extensionStore = manager
        return manager
    }
    private(set) var privateStore: WKWebsiteDataStore?
    private var containers: [UInt32: WKWebsiteDataStore] = [:]
    func store(hidden: Bool, container: UInt32) -> WKWebsiteDataStore {
        if !hidden {
            guard isolated || container != 0 else { return .default() }
            if let store = containers[container] { return store }
            let identifier = UUID(uuidString: String(format: "52d4e886-917c-4c00-a000-0000%08x", container))!
            let store = isolated || temporary.contains(container) ? WKWebsiteDataStore.nonPersistent() : WKWebsiteDataStore(forIdentifier: identifier)
            containers[container] = store
            return store
        }
        if privateStore == nil { privateStore = .nonPersistent() }
        return privateStore!
    }

    func storesForClearing() async -> [WKWebsiteDataStore] {
        var stores = [privateStore].compactMap { $0 }
        // An isolated test must never enumerate or clear the real stores.
        if isolated { return stores + Array(containers.values) }
        stores += temporary.compactMap { containers[$0] }
        stores.append(.default())
        let identifiers = await WKWebsiteDataStore.allDataStoreIdentifiers
        return stores + identifiers.map { WKWebsiteDataStore(forIdentifier: $0) }
    }

}

@MainActor
final class Browser: NSObject, ObservableObject {
    let profile = BrowserProfile.shared
    var core: SummitCore { profile.core }
    var isolatedProfile: Bool { profile.isolated }
    func remainingWindows() -> Int { profile.remainingWindows() }
    func runSync() { profile.runSync(from: self) }
    func send(_ page: SummitPage, to device: SummitSyncDevice) {
        guard !active.hidden else { return }
        let failure = core.send(page, to: device.identifier)
        notice = failure.isEmpty ? "Sending tab to " + device.name : failure
        profile.runSync()
    }

    func detach() {
        guard profile.browsers.contains(self) else { return }
        stopReading()
        resend?.answer(false)
        recentClose = nil
        captureTask?.cancel()
        #if os(macOS)
        nativeWindow = nil
        requestWindow = nil
        pageEditor?.close(returnFocus: false)
        cards.clear(self)
        #endif
        extensionPopup = nil
        if #available(macOS 15.4, iOS 18.4, *) {
            extensions.cancelPopupRequest(in: self)
            for tab in tabs where !tab.hidden { extensions.controller.didCloseTab(tab, windowIsClosing: true) }
            if !privateWindow { extensions.controller.didCloseWindow(self) }
            if extensions.focused === self { extensions.focus(nil) }
        }
        for tab in tabs { tab.dispose() }
        profile.detach(self)
    }

    #if os(macOS)
    let cards = TabCards()
    @Published var compactMode = false {
        didSet {
            guard active != nil, oldValue != compactMode else { return }
            if !privateWindow && !smallWindow { core.compactMode = compactMode }
            resetChrome()
            save()
        }
    }
    @Published var focusMode = false {
        didSet {
            guard active != nil, oldValue != focusMode else { return }
            resetChrome()
            save()
        }
    }
    @Published var revealed = Set<ChromeEdge>()
    var autoHide: Bool { compactMode || focusMode }
    private weak var lastBackgroundLink: Tab?
    @Published private(set) var backgroundMessage: String?
    private var backgroundTimer: Task<Void, Never>?

    private func clearBackgroundMessage() {
        backgroundTimer?.cancel()
        backgroundTimer = nil
        backgroundMessage = nil
    }

    private func showBackgroundMessage(_ url: URL?) {
        guard autoHide && !(verticalTabs ? showSide : showTop) else { return }
        clearBackgroundMessage()
        let site = String((url?.host ?? "New Tab").prefix(80))
        backgroundMessage = "Opened " + site + " in the background"
        backgroundTimer = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(2500))
            if !Task.isCancelled { self?.backgroundMessage = nil }
        }
    }
    var addressOnSide: Bool {
        verticalTabs && !focusMode && !core.verticalTabsCollapsed && core.addressInSidebar
    }
    var showTop: Bool { !autoHide || revealed.contains(.top) || (focusAddress && !addressOnSide) }
    var showSide: Bool {
        verticalTabs && !focusMode && (!compactMode || revealed.contains(.side) || (focusAddress && addressOnSide))
    }
    private var focusPage: Int64?

    func updateAddressFocus(_ editing: Bool) {
        // AppKit can start editing one update before SwiftUI reports it.
        // A delayed focus notification must not undo a submitted address.
        if editing && focusPage != nil { return }
        if focusAddress != editing { focusAddress = editing }
    }

    func focusSubmittedPage(_ tab: Tab) {
        guard focusPage == tab.number, active === tab, !focusAddress, !finding, panel == nil,
              let web = tab.existingView, let window = web.window, window === nativeWindow else { return }
        if window.makeFirstResponder(web) { focusPage = nil }
    }

    func cancelSubmittedFocus(_ tab: Tab) {
        if focusPage == tab.number { focusPage = nil }
    }

    func resetChrome() {
        focusAddress = false
        revealed.removeAll()
        cards.dismissDetail()
        if let window = nativeWindow {
            let page = active.existingView
            window.makeFirstResponder(page?.window === window ? page : nil)
        }
    }
    @Published var pageEditor: PageEditor?
    var lastViewport = SummitViewport()
    weak var nativeWindow: NSWindow?
    var requestWindow: ((WindowRequest) -> Void)?
    #endif
    let stripID = UUID()
    var layout = SummitTabLayout()
    @Published var pendingBatch: TabBatch?
    @Published var captureMode: CaptureMode?
    @Published var captured: PagePicture?
    @Published var confirmHistoryClear = false
    var captureTask: Task<Void, Never>?
    #if os(macOS)

    // Additional members only. The active tab is always selected.
    @Published private(set) var highlighted = Set<Int64>()

    func selection(at tab: Tab) -> [Tab] {
        guard tabs.contains(tab) else { return [] }
        guard !highlighted.isEmpty, tab === active || highlighted.contains(tab.number),
              tab.space == active.space, tab.hidden == active.hidden else { return [tab] }
        return matching(active).filter { $0 === active || highlighted.contains($0.number) }
    }

    func selectedAddresses(at tab: Tab) -> String {
        SummitTabLayout.addressLines(selection(at: tab).compactMap { item in
            guard let page = item.page, !SummitCore.isSyncAuthorization(page.address) else { return nil }
            return core.share(page.address, privateMode: item.hidden)
        })
    }

    func setHighlights(_ ids: Set<Int64>) {
        guard highlighted != ids else { return }
        let before = highlighted
        highlighted = ids
        if #available(macOS 15.4, *) {
            let removed = tabs.filter { !$0.hidden && before.contains($0.number) && !ids.contains($0.number) && $0 !== active }
            let added = tabs.filter { !$0.hidden && !before.contains($0.number) && ids.contains($0.number) }
            if !removed.isEmpty { extensions.controller.didDeselectTabs(removed) }
            if !added.isEmpty { extensions.controller.didSelectTabs(added) }
        }
    }

    func highlight(_ tab: Tab, selected: Bool) {
        guard tab.hidden == active.hidden, tab.space == active.space, tabs.contains(tab) else { return }
        let members = SummitTabLayout.highlight(selection(at: active).numbers, active: active.number,
                                                target: tab.number, selected: selected)
        guard let first = members.first, let next = tabByID(first.int64Value) else { return }
        if active !== next { select(next, preservingSelection: true) }
        setHighlights(Set(members.dropFirst().map(\.int64Value)))
    }
    #endif

    func clickTab(_ tab: Tab) {
        #if os(macOS)
        clickTab(tab, modifiers: Self.actionModifiers)
        #else
        select(tab)
        #endif
    }

    func stripSelection(_ tab: Tab) -> Bool {
        #if os(macOS)
        if highlighted.contains(tab.number) { return true }
        #endif
        return active === tab
    }

    #if os(macOS)
    // A SwiftUI action can run after the user releases the modifier.
    // Prefer the flags delivered with the click over the current keyboard state.
    static var actionModifiers: NSEvent.ModifierFlags {
        NSApp.currentEvent?.modifierFlags ?? NSEvent.modifierFlags
    }

    func clickTab(_ tab: Tab, modifiers: NSEvent.ModifierFlags) {
        if tab.hidden == active.hidden && tab.space == active.space {
            if modifiers.contains(.shift) {
                let shown = listedTabs.filter { $0.hidden == active.hidden }
                if let start = shown.firstIndex(of: active), let end = shown.firstIndex(of: tab) {
                    let range = shown[min(start, end)...max(start, end)]
                    setHighlights(Set(range.filter { $0 !== active }.map(\.number)))
                    return
                }
            } else if modifiers.contains(.command) {
                highlight(tab, selected: tab !== active && !highlighted.contains(tab.number))
                return
            }
        }
        select(tab)
    }
    #endif
    @Published var resend: FormResubmission?
    @Published var tabs: [Tab] = [] {
        didSet { syncStrip() }
    }
    @Published var liveDraft: LiveFolderDraft?
    @Published var feedSheet: FeedSheet?
    @Published var tweakPanel: TweakPanel?
    @Published var engineDraft: EngineDraft?
    @Published var groupEditor: GroupEditor?
    @Published var spaceEditor: SpaceDraft?
    @Published var choosingSpaceFor: Tab?
    @Published var creatingPinFolder = false
    @Published var spaceExport: BookmarkFile?
    @Published var removingSpace: SummitSpace?
    @Published var bookmarkEditor: BookmarkDraft?
    @Published var deletingBookmark: SummitBookmark?
    func bookmarksChanged() {
        for window in profile.browsers { window.objectWillChange.send() }
    }
    func pageForBookmarkDrop(_ id: UUID) -> SummitPage? {
        for window in profile.browsers where window.active.hidden == active.hidden {
            if let tab = window.tabs.first(where: { $0.dragID == id && $0.hidden == active.hidden }) {
                return tab.page
            }
        }
        return nil
    }
    @Published var closingGroup: SummitTabRow?
    var verticalTabs: Bool {
        get { !smallWindow && core.verticalTabs }
        set {
            core.verticalTabs = newValue
            for window in profile.browsers { window.objectWillChange.send() }
        }
    }
    var sidebarRight: Bool {
        get { core.sidebarRight }
        set {
            core.sidebarRight = newValue
            for window in profile.browsers {
                #if os(macOS)
                window.revealed.remove(.side)
                #endif
                window.objectWillChange.send()
            }
        }
    }
    func changeSidebar(collapsed: Bool, width: CGFloat? = nil) {
        core.verticalTabsCollapsed = collapsed
        if let width { core.verticalTabsWidth = Int(width) }
        for window in profile.browsers { window.objectWillChange.send() }
    }
    @Published var speech: ReadAloud?
    @Published var missingVoice: String?
    @Published var active: Tab! {
        didSet { if oldValue !== active { stopReading() } }
    }
    #if os(iOS)
    @Published var printedPDF: PrintedPDF?
    @Published var capturePrompt: CapturePrompt?
    @Published var capturingFromAddress = false
    #endif
    @Published var panel: Panel?
    @Published var extensionPopup: ExtensionPopup? {
        didSet { if oldValue?.id != extensionPopup?.id { oldValue?.close() } }
    }
    @Published var notice: String?
    @Published var focusAddress = false {
        didSet {
            #if os(macOS)
            if focusAddress { focusPage = nil }
            #endif
        }
    }

    func submitAddress(_ text: String) {
        let address = text.trimmingCharacters(in: .whitespacesAndNewlines)
        if address == "summit:feeds" || address.hasPrefix("summit:feed?") {
            focusAddress = false
            guard active.allowsFeeds else { notice = "Feeds requires a regular tab and a writable profile."; return }
            if address == "summit:feeds" { showFeeds() }
            else if let request = SummitFeedRequest.preview(SummitFeeds.previewTarget(address)) { showFeeds(preview: request) }
            else { notice = "Choose a valid feed address." }
            return
        }
        active.open(text)
        #if os(macOS)
        // A blank tab has no web view until SwiftUI installs the page.
        // Routing can also open the address in a different tab.
        if !active.address.isEmpty && !focusAddress {
            let target = active!
            focusPage = target.number
            nativeWindow?.makeFirstResponder(nil)
            // Transfer after the text field's submit event finishes. For
            // a new tab, WebKit's commit also tries after view attachment.
            DispatchQueue.main.async { [weak self, weak target] in
                if let target { self?.focusSubmittedPage(target) }
            }
        }
        #endif
    }
    #if os(macOS)
    @Published var finding = false {
        didSet { if finding { pageEditor?.close(returnFocus: false) } }
    }
    func startFind() { finding = true }
    #else
    var finding: Bool { active?.existingView?.findInteraction?.isFindNavigatorVisible == true }

    func startFind() {
        guard let tab = active, tab.page != nil, tab.failure == nil, panel == nil,
              let web = tab.existingView, web.window != nil else { return }
        focusAddress = false
        web.isFindInteractionEnabled = true
        guard let find = web.findInteraction else { return }
        if !find.isFindNavigatorVisible { find.searchText = "" }
        find.presentFindNavigator(showingReplace: false)
    }
    #endif
    private static var downloadDirectory: URL {
        #if DEBUG
        if CommandLine.arguments.contains("--summit-smoke") {
            return smokeProfileURL.appending(path: "Downloads", directoryHint: .isDirectory)
        }
        #endif
        #if os(macOS)
        return .downloadsDirectory
        #else
        return URL.documentsDirectory.appending(path: "Downloads", directoryHint: .isDirectory)
        #endif
    }
    @Published fileprivate var privateDownloads: [URL] = []
    @Published private var savedDownloads: [URL] = []
    var downloads: [URL] { active.hidden ? privateDownloads : savedDownloads }

    func clearDownloads() {
        if active.hidden { privateDownloads.removeAll(); return }
        if core.clearDownloads() {
            for window in profile.browsers { window.savedDownloads.removeAll() }
        } else {
            notice = "Could not clear download history."
        }
    }
    @Published var blockerStatus = "Preparing rules…"
    @available(macOS 15.4, iOS 18.4, *)
    var extensions: Extensions { profile.extensions }
    var visibleTabs: [Tab] { tabs.filter { $0.space == active.space } }
    var activeSpace: SummitSpace { core.spaces.first { $0.identifier == active.space } ?? core.spaces[0] }
    @Published var unloading: Tab?

    fileprivate func reconcilePins(_ pins: [String: SummitPin]) {
        if let batch = recentClose, batch.pins != tabs.filter({ !$0.pinID.isEmpty }).numbers { recentClose = nil }
        let before = active?.space
        for item in tabs where !item.pinID.isEmpty {
            guard let pin = pins[item.pinID] else { item.pinID = ""; continue }
            // A pin (or its enclosing folder) can move in another window.
            guard !pin.favorite, pin.page.space != item.space else { continue }
            layout.untile(item.number, all: false)
            layout.clearChanges()
            item.space = pin.page.space
        }
        if let before, active?.space != before, let next = tabs.first(where: { !$0.hidden && $0.space == before }) {
            select(next)
        }
        syncStrip()
        applyOrder()
        objectWillChange.send()
    }

    func pinChanged(_ ok: Bool) {
        guard ok else {
            panel = nil
            notice = "Could not change the pinned tabs. Check the name, folder and container."
            return
        }
        let pins = Dictionary(uniqueKeysWithValues: core.pins.map { ($0.page.pinID, $0) })
        for window in profile.browsers { window.reconcilePins(pins) }
        save()
    }

    func pin(_ tab: Tab, favorite: Bool) {
        guard !tab.hidden, tab.pinID.isEmpty, let page = tab.page else { return }
        let id = core.pinPage(page, favorite: favorite, privateMode: tab.hidden)
        tab.pinID = id ?? ""
        pinChanged(id != nil)
    }

    func openPin(_ pin: SummitPin, reset: Bool = false) {
        guard !active.hidden, let current = core.pins.first(where: { $0.page.pinID == pin.page.pinID }),
              current.available else { return }
        let page = current.page
        page.space = current.favorite ? active.space : page.space
        if let existing = tabs.first(where: { $0.pinID == page.pinID }) {
            guard existing.container == page.container else {
                panel = nil
                notice = "This pin’s container changed. Close its tab before reopening."
                return
            }
            if existing.space != page.space {
                layout.untile(existing.number, all: false)
                layout.clearChanges()
            }
            existing.space = page.space
            syncTabAttributes()
            if reset { existing.open(page.address) }
            select(existing)
        } else {
            let item = newTab(reopening: page)
            item.pinID = page.pinID
            syncStrip()
            applyOrder()
            item.open(page.address)
        }
    }

    var showsSpaces: Bool { !privateWindow && !smallWindow }

    func showSpace(_ space: SummitSpace) {
        guard showsSpaces, let current = core.spaces.first(where: { $0.identifier == space.identifier }) else { return }
        panel = nil
        if active.space == current.identifier { return }
        let candidates = tabs.filter { !$0.hidden && $0.space == current.identifier }
        let shared = Set(core.pins.filter(\.favorite).map { $0.page.pinID })
        let favorites = candidates.filter { shared.contains($0.pinID) }
        let number = layout.preferredTab(candidates.numbers, favorites: favorites.numbers)
        if let tab = tabByID(number) { select(tab) }
        else if let id = defaultContainer(in: current) { newTab(in: current, container: id) }
    }

    func cycleSpace(previous: Bool) {
        let id = core.neighborSpace(active.space, previous: previous)
        if let target = core.spaces.first(where: { $0.identifier == id }) { showSpace(target) }
    }

    func canMoveToSpace(_ tab: Tab) -> Bool {
        showsSpaces && !tab.hidden && tabs.contains(tab) && tab.browser === self
    }

    func move(_ tab: Tab, toSpace id: String) {
        guard canMoveToSpace(tab), core.spaces.contains(where: { $0.identifier == id }) else { return }
        if !tab.pinID.isEmpty {
            guard let pin = core.pins.first(where: { $0.page.pinID == tab.pinID }),
                  pin.favorite || pin.page.space != id else { return }
            pinChanged(core.movePin(tab.pinID, space: id, favorite: false, parent: ""))
            return
        }
        let source = tab.space
        guard source != id else { return }
        #if os(macOS)
        setHighlights([])
        #endif
        // Move the live view. Its store, navigation list and group still
        // belong to it. A split can't span two spaces.
        layout.leaveSplitForSpace(tab.number)
        tab.space = id
        syncTabAttributes()
        if tab === active, let next = tabs.first(where: { !$0.hidden && $0.space == source }) {
            select(next)
        } else {
            activatePanes()
            objectWillChange.send()
            save()
        }
    }

    func addSpace(_ name: String, separate: Bool, icon: String = "", moving tab: Tab? = nil, using choice: UInt32? = nil) {
        guard showsSpaces else { return }
        if let tab, !canMoveToSpace(tab) { return }
        let source = choice ?? inheritedContainer
        guard separate || validContainer(source) else { notice = "That container is no longer available."; return }
        let container = separate ? profile.freshContainer(temporary: false) : 0
        guard let id = core.addSpace(name, container: container, icon: icon),
              separate || source == 0 || core.useContainer(source, space: id),
              let space = core.spaces.first(where: { $0.identifier == id }) else {
            panel = nil
            notice = "Couldn’t create a space. Enter a name and check the limit of 32 spaces."
            return
        }
        spacesChanged()
        if let tab { move(tab, toSpace: id) }
        else { showSpace(space) }
    }

    fileprivate func resolveSpaces() {
        let valid = Set(core.spaces.map(\.identifier))
        for tab in tabs where !valid.contains(tab.space) {
            tab.space = core.resolvedSpace(tab.space)
            recentClose = nil
        }
        syncTabAttributes()
        objectWillChange.send()
    }

    func spacesChanged() {
        profile.liveFolders.changed()
        for window in profile.browsers { window.resolveSpaces() }
        save()
    }

    func deleteSpace(_ space: SummitSpace) {
        guard showsSpaces, core.removeSpace(space.identifier) else { return }
        // Deleting a space moves its tabs. Keep the original container
        // attached through navigation, reopening and session restore.
        for window in profile.browsers {
            window.recentClose = nil
            window.layout.clearChanges()
        }
        spacesChanged()
    }

    private var closed: [SummitPage] = []
    fileprivate var heldContainers: Set<UInt32> {
        var held = Set(tabs.map(\.container))
        held.formUnion(closed.map(\.container))
        if let batch = recentClose {
            held.formUnion(batch.previous.map(\.container))
            held.formUnion(batch.tabs.map(\.container))
        }
        return held
    }

    // Match the two-minute Reopen Closed Tab window for temporary tabs.
    private func expireTemporary(_ page: SummitPage) {
        guard page.temporary else { return }
        closed.removeAll { $0 === page }
        recentClose?.previous.removeAll { $0 === page }
        profile.releaseTemporaryStores()
        objectWillChange.send()
    }
    @Published var recentClose: ClosedTabs? {
        didSet {
            if oldValue != nil && recentClose == nil {
                profile.scheduleTemporaryCleanup()
            }
        }
    }
    var canReopen: Bool { !privateWindow && !closed.isEmpty }
    private var bundled: [WKContentRuleList] = []
    private var rules: [WKContentRuleList] {
        profile.updates && !profile.refreshed.isEmpty ? profile.refreshed : bundled
    }
    var canUpdateFilters: Bool { core.filterDirectory != nil && !profile.isolated }
    func prepareSubscriptions() { profile.startFilters() }
    var updatesFilters: Bool {
        get { profile.updates }
        set {
            guard canUpdateFilters else { return }
            UserDefaults.standard.set(newValue, forKey: "UpdateFilters")
            profile.startFilters()
            SummitFilters.setOnline(newValue)
            if newValue { SummitFilters.update() }
            updateRules()
        }
    }

    #if DEBUG
    func checkFilterConversion() async -> Bool {
        profile.startFilters(test: true)
        // This profile is temporary and its update service has no network.
        let address = "https://example.org/summit-list.txt"
        let rule = "||example.org/summit-ad.js$script"
        guard !SummitFilters.subscribe("http://example.org/filters.txt").isEmpty,
              !SummitFilters.subscribe("https://name@example.org/filters.txt").isEmpty,
              SummitFilters.subscribe(address).isEmpty,
              !SummitFilters.subscribe(address).isEmpty,
              let custom = SummitFilters.subscriptions().first(where: { $0.custom }), custom.enabled
        else { print("Filter subscription checks failed"); return false }
        SummitFilters.enable(custom, active: false)
        guard SummitFilters.subscriptions().first(where: { $0.custom })?.enabled == false else { return false }
        SummitFilters.unsubscribe(custom)
        guard !SummitFilters.subscriptions().contains(where: { $0.custom }),
              SummitFilters.saveRules(rule).isEmpty, SummitFilters.personalRules() == rule
        else { print("Personal filter checks failed"); return false }
        print("Offline subscription changes and personal rules verified")
        for _ in 0..<1500 {
            if !profile.refreshed.isEmpty { return true }
            try? await Task.sleep(for: .milliseconds(100))
        }
        print("Filter conversion failed: " + SummitFilters.status())
        return false
    }
    #endif
    private(set) var preparingRules: Task<Void, Never>?
    @Published private(set) var transfers: [WKDownload: URL] = [:]
    // Remember the source even if the originating web view disappears.
    private var pending: [WKDownload: Bool] = [:]
    var visibleTransfers: [WKDownload] { transfers.keys.filter { pending[$0] == active.hidden } }
    var visiblePaused: [Paused] { paused.filter { $0.hidden == active.hidden } }
    struct Paused: Identifiable {
        let id = UUID()
        let destination: URL
        let data: Data
        let hidden: Bool
        weak var view: WKWebView?
    }
    @Published var paused: [Paused] = []

    let privateWindow: Bool
    let smallWindow: Bool
    #if os(macOS)
    @Published var keptAbove = false {
        didSet { applyWindowLevel() }
    }
    #endif

    init(restore: Bool, hidden: Bool, small: Bool = false, configuration: WKWebViewConfiguration? = nil) {
        privateWindow = hidden
        smallWindow = small
        super.init()
        if !core.warning.isEmpty { notice = core.warning }
        let session = profile.attach(self, restore: restore && !hidden && !small)
        #if os(macOS)
        compactMode = !small && (session?.compact ?? core.compactMode)
        keptAbove = small && core.smallWindowsAbove
        focusMode = session?.focus ?? false
        #endif
        savedDownloads = core.downloadNames().compactMap { name in
            let file = Self.downloadDirectory.appending(component: name)
            guard let info = try? file.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]),
                  info.isRegularFile == true, info.isSymbolicLink == false else { return nil }
            return file
        }
        if let session {
            tabs = zip(session.tabs, session.numbers).map { page, number in
                let tab = Tab(self, restored: page)
                tab.number = number.int64Value
                return tab
            }
            layout = session.layout
        }
        if tabs.isEmpty {
            let first = Tab(self, hidden: hidden, configuration: configuration)
            if !hidden && configuration == nil && !small, let id = defaultContainer(in: core.spaces[0]) {
                first.container = id
            }
            tabs.append(first)
        }
        let selected = Int(session?.selected ?? 0)
        active = tabs.indices.contains(selected) ? tabs[selected] : tabs[0]
        if session != nil && layout.order.count == tabs.count {
            let byID = Dictionary(uniqueKeysWithValues: tabs.map { ($0.number, $0) })
            tabs = layout.order.compactMap { byID[$0.int64Value] }
        }
        syncStrip()
        layout.selected(active.number)
        #if os(macOS)
        cards.selected(active)
        #endif
        if #available(macOS 15.4, iOS 18.4, *) {
            if !privateWindow { extensions.controller.didOpenWindow(self) }
            extensions.focus(privateWindow ? nil : self)
        }
        preparingRules = Task {
            if #available(macOS 15.4, iOS 18.4, *) { await extensions.restore() }
            await loadRules()
            preparingRules = nil
        }
        profile.startSync()
        activatePanes()
        #if DEBUG
        if profile.browsers.first === self && CommandLine.arguments.contains("--summit-smoke") {
            Task { await smokeTest() }
        }
        #if os(macOS)
        if profile.browsers.first === self, let index = CommandLine.arguments.firstIndex(of: "--summit-check-playback"),
           CommandLine.arguments.indices.contains(index + 1),
           let url = URL(string: CommandLine.arguments[index + 1]) {
            Task { await checkPlayback(url) }
        }
        #endif
        #endif
    }

    func store(hidden: Bool, container: UInt32) -> WKWebsiteDataStore {
        profile.store(hidden: hidden, container: container)
    }

    func select(_ tab: Tab, preservingSelection: Bool = false) {
        guard tabs.contains(where: { $0 === tab }) else { return }
        #if os(macOS)
        if !preservingSelection { setHighlights([]) }
        #endif
        let previous = active
        if previous !== tab {
            captureTask?.cancel()
            #if os(macOS)
            focusPage = nil
            #endif
            if let resend, resend.tab !== tab { resend.answer(false) }
            #if os(iOS)
            if let previous { MobilePrintJob.cancel(previous) }
            previous?.endFind()
            previous?.pull?.cancel()
            #endif
            let now = TabUse.now
            previous?.use.lastUsed = now
            for pane in paneTabs { pane.use.lastUsed = now }
            tab.use.selected(now)
        }
        layout.selected(tab.number)
        #if os(macOS)
        if previous !== tab {
            lastBackgroundLink = nil
            clearBackgroundMessage()
            pageEditor?.close(returnFocus: false)
        }
        cards.dismissDetail()
        if layout.cycleCurrent != 0 { cards.finish(self, commit: false) }
        cards.selected(tab)
        if let previous, previous.browser === self, previous !== tab && !tab.hidden { cards.left(previous) }
        #endif
        if previous !== tab {
            previous?.fieldPrompt?.dismiss()
            if #available(macOS 15.4, iOS 18.4, *) { extensions.cancelPopupRequest(in: self) }
            extensionPopup = nil
        }
        active = tab
        if #available(macOS 15.4, iOS 18.4, *), !tab.hidden, tab !== previous {
            extensions.controller.didActivateTab(tab, previousActiveTab: previous?.hidden == false ? previous : nil)
        }
        #if os(macOS)
        finding = false
        #endif
        focusAddress = false
        panel = nil
        activatePanes()
        save()
        if !tab.hidden && previous?.hidden == true { profile.runSync() }
    }

    func openExternal(_ url: URL) {
        guard url.isWeb else { return }
        #if os(macOS)
        if smallWindow {
            if let main = mainWindow(hidden: false) {
                main.openExternal(url)
                main.bringForward()
            } else {
                launchWindow(small: false, hidden: false).active.load(URLRequest(url: url))
            }
            return
        }
        #endif
        if !goToOpenTab(url, container: activeSpace.container) {
            newTab().load(URLRequest(url: url))
        }
    }

    // Use the same address, fragment and recency rules as air/OS. Only
    // the user following a link can bring a different window forward.
    func goToOpenTab(_ url: URL, container: UInt32, from source: Tab? = nil) -> Bool {
        let scope = core.switchToOpen
        guard scope != "off", !smallWindow, !privateWindow, !active.hidden, url.isWeb,
              source == nil || (source === active && source?.hidden == false),
              !SummitCore.isSyncAuthorization(url.absoluteString),
              core.route(url.absoluteString, current: container, privateMode: false, routed: false, form: false) == 0
        else { return false }
        var windows = [self]
        #if os(macOS)
        if scope == "all" {
            windows += peers(for: active).filter { !$0.privateWindow && $0.nativeWindow?.attachedSheet == nil }
        }
        #endif
        var candidates: [Tab] = []
        let opened = SummitOpenTabs()
        for window in windows {
            for tab in window.tabs where tab !== source && !tab.hidden && !tab.address.isEmpty
                && !SummitCore.isSyncAuthorization(tab.address) && tab.failure == nil {
                candidates.append(tab)
                opened.add(tab.address, container: tab.container, local: window === self, lastUsed: tab.use.lastUsed)
            }
        }
        let index = opened.find(url.absoluteString, container: container, scope: scope) - 1
        guard candidates.indices.contains(index), let window = candidates[index].browser else { return false }
        let tab = candidates[index]
        let jump = url.fragment != nil && tab.address != url.absoluteString && !tab.unloaded && !tab.reader
        window.select(tab)
        #if os(macOS)
        if window !== self {
            window.nativeWindow?.deminiaturize(nil)
            window.nativeWindow?.makeKeyAndOrderFront(nil)
        }
        #endif
        if jump { tab.existingView?.load(URLRequest(url: url)) }
        return true
    }

    func newBlankTab(hidden: Bool = false, container: UInt32? = nil) {
        guard let id: UInt32 = hidden || privateWindow ? 0 : container ?? defaultContainer(in: activeSpace) else { return }
        #if os(macOS)
        if smallWindow { newTab(hidden: hidden, container: id); return }
        let opener = active!
        let tab = newTab(hidden: hidden, container: id, after: core.newTabsNextToCurrent ? opener : nil)
        if opener.hidden == tab.hidden { layout.opened(tab.number, from: opener.number) }
        #else
        newTab(hidden: hidden, container: id)
        #endif
    }

    #if os(macOS)
    func linkedTab(from opener: Tab, url: URL?, background: Bool,
                   configuration: WKWebViewConfiguration? = nil) -> Tab {
        if smallWindow {
            return newTab(hidden: opener.hidden, configuration: configuration, source: opener, background: background)
        }
        // Keep a run of background links in click order. A reference also
        // survives insertions or removals earlier in the same strip.
        var anchor = opener
        if background, active === opener, let previous = lastBackgroundLink,
           previous.space == opener.space, let start = tabs.firstIndex(of: opener),
           let end = tabs.firstIndex(of: previous), end > start {
            anchor = previous
        }
        let tab = newTab(hidden: opener.hidden, configuration: configuration, source: opener,
                         background: background, after: anchor)
        layout.opened(tab.number, from: opener.number)
        if background && active === opener {
            lastBackgroundLink = tab
            showBackgroundMessage(url)
        }
        return tab
    }
    #endif

    @discardableResult
    func newTab(hidden: Bool = false, configuration: WKWebViewConfiguration? = nil,
                in space: SummitSpace? = nil, container: UInt32? = nil, source: Tab? = nil, reopening page: SummitPage? = nil,
                background: Bool = false, after anchor: Tab? = nil) -> Tab {
        let hidden = privateWindow || hidden
        func configure(_ tab: Tab) {
            tab.space = page.map { core.resolvedSpace($0.space) } ?? source?.space ?? space?.identifier ?? active.space
            if hidden { tab.container = 0 }
            else { tab.container = container ?? page?.container ?? source?.container ?? space?.container ?? activeSpace.container }
        }
        #if os(macOS)
        if smallWindow {
            if let main = mainWindow(hidden: hidden) {
                let incoming = main.newTab(hidden: hidden, configuration: configuration, in: space, container: container,
                                           source: source, reopening: page, background: background)
                if !background { main.bringForward() }
                return incoming
            }
            let main = launchWindow(small: false, hidden: hidden, configuration: configuration)
            configure(main.active)
            return main.active
        }
        #endif
        let tab = Tab(self, hidden: hidden, configuration: configuration)
        configure(tab)
        if let anchor, let index = tabs.firstIndex(of: anchor) {
            let panes = Set(layout.tiles(anchor.number).map(\.int64Value))
            var next = index + 1
            while next < tabs.count && (!tabs[next].pinID.isEmpty || panes.contains(tabs[next].number)) { next += 1 }
            tabs.insert(tab, at: next)
        } else { tabs.append(tab) }
        if #available(macOS 15.4, iOS 18.4, *), !hidden { extensions.controller.didOpenTab(tab) }
        if background { return tab }
        select(tab)
        if configuration == nil { focusAddress = true }
        return tab
    }

    func syncTabAttributes() {
        layout.tabAttributes = Dictionary(uniqueKeysWithValues: tabs.map { tab in
            (NSNumber(value: tab.number), SummitTabAttributes(space: tab.space, name: tab.tabName, icon: tab.tabIcon))
        })
    }

    func syncStrip() {
        syncTabAttributes()
        layout.sync(tabs.numbers, pins: tabs.filter { !$0.pinID.isEmpty }.numbers)
    }

    func applyOrder() {
        let lookup = Dictionary(uniqueKeysWithValues: tabs.map { ($0.number, $0) })
        let arranged = layout.order.compactMap { lookup[$0.int64Value] }
        guard arranged.count == tabs.count, arranged != tabs else { return }
        let previous = tabs.filter { !$0.hidden }
        tabs = arranged
        if #available(macOS 15.4, iOS 18.4, *) {
            for (index, item) in tabs.filter({ !$0.hidden }).enumerated() where item !== previous[index] {
                if let old = previous.firstIndex(of: item) { extensions.controller.didMoveTab(item, from: old, in: self) }
            }
        }
    }

    // Sort each group's own pages within its existing slots, keeping
    // pinned, tiled, blank and other spaces' tabs where they are.
    func sortTabs(byTitle: Bool, group: Int64? = nil) {
        let slots = tabs.indices.filter { index in
            let tab = tabs[index]
            return tab.pinID.isEmpty && tab.space == active.space && tab.hidden == active.hidden && tab.page != nil
                && layout.tiles(tab.number).isEmpty && (group == nil || layout.groupOf(tab.number) == group)
        }
        var arranged = tabs
        for bucket in Dictionary(grouping: slots, by: { layout.groupOf(tabs[$0].number) }).values {
            let items = bucket.map { tabs[$0] }
            let order = SummitCore.tabOrder(items.compactMap(\.page), byTitle: byTitle)
            for (slot, index) in zip(bucket, order) { arranged[slot] = items[index.intValue] }
        }
        layout.noteChange("Sort Tabs")
        layout.sync(arranged.numbers, pins: arranged.filter { !$0.pinID.isEmpty }.numbers)
        layoutChanged()
    }

    func canUnload(_ tab: Tab) -> Bool {
        tab !== active && !paneTabs.contains(tab) && canReleasePage(tab)
    }

    func canReleasePage(_ tab: Tab) -> Bool {
        guard tabs.contains(where: { $0 === tab }), let view = tab.existingView, let page = tab.page, !tab.loading, !view.isLoading,
              !SummitCore.isSyncAuthorization(page.address), tab.pendingLoad == nil,
              !tab.reader, tab.failure == nil, !tab.postPage, view.fullscreenState == .notInFullscreen,
              tab.dialog == nil, tab.fieldPrompt == nil, resend?.tab !== tab, view.cameraCaptureState == .none,
              view.microphoneCaptureState == .none else { return false }
        #if os(macOS)
        guard view.summitInspector?.isConnected != true, !view.summitAudible, !view.summitPictureInPicture(),
              view.summitDisplayCapture() == 0, view.summitSystemAudioCapture() == 0 else { return false }
        #endif
        return !paused.contains { $0.view === view } && !pending.keys.contains { $0.webView === view }
            && !transfers.keys.contains { $0.webView === view }
    }

    func unload(_ tab: Tab) {
        guard canUnload(tab), let page = tab.page else { return }
        tab.unload(page)
        objectWillChange.send()
        save()
    }

    #if os(macOS)
    @Published var powerWarning: PowerWarning?
    @Published var editingPin: PinDraft?

    func savedPin(_ tab: Tab) -> SummitPin? {
        guard !smallWindow, !tab.hidden, !tab.pinID.isEmpty, tabs.contains(tab) else { return nil }
        return core.pins.first { $0.available && $0.page.pinID == tab.pinID && $0.page.container == tab.container }
    }

    func changePin(_ pin: SummitPin, name: String, address: String) -> Bool {
        guard !active.hidden, core.editPin(pin, name: name, address: address) else { return false }
        refreshPin(pin)
        return true
    }

    func useAsPin(_ tab: Tab, address: String) {
        guard let pin = savedPin(tab), let current = tab.page, current.address == address,
              tab.failure == nil, !tab.loading else { return }
        guard core.updatePin(current, privateMode: tab.hidden) else { pinChanged(false); return }
        refreshPin(pin)
    }

    private func refreshPin(_ old: SummitPin) {
        // Retarget only dormant tabs still at the old address. Other windows
        // may be using their pin to read a different page on the site.
        for window in profile.browsers {
            for tab in window.tabs where tab.pinID == old.page.pinID && tab.unloaded && tab.address == old.page.address {
                guard let pin = window.savedPin(tab), pin.page.address != old.page.address else { continue }
                pin.page.space = tab.space
                tab.unload(pin.page)
                tab.forgetSuspendedHistory()
            }
        }
        pinChanged(true)
    }

    func showUnread(_ enabled: Bool, forPin id: String) {
        core.showUnread(enabled, forPin: id)
        for window in profile.browsers { window.objectWillChange.send() }
    }

    func separateFromPin(_ tab: Tab) {
        guard let pin = savedPin(tab), let index = tabs.firstIndex(of: tab),
              let current = tab.page, current.address != pin.page.address,
              !SummitCore.isSyncAuthorization(current.address) else { return }
        // Keep the live view with the current page, including forms and history.
        // The saved pin takes its old slot without starting a second load.
        recentClose = nil
        layout.untile(tab.number, all: false)
        layout.clearChanges()
        pin.page.space = tab.space
        let replacement = Tab(self, restored: pin.page)
        tab.pinID = ""
        tabs.insert(replacement, at: index)
        if #available(macOS 15.4, *) { extensions.controller.didOpenTab(replacement) }
        applyOrder()
        select(tab)
    }

    private func closePinnedTab(_ tab: Tab) -> Bool {
        guard let pin = savedPin(tab), let page = tab.page else { return false }
        let atTarget = page.address == pin.page.address
        let action = core.pinAction(unloaded: tab.unloaded, atTarget: atTarget)
        guard action != .close else { return false }
        let reset = action == .reset && !atTarget
        guard reset || !SummitCore.isSyncAuthorization(page.address) else { return false }

        layout.untile(tab.number, all: false)
        applyOrder()
        if active === tab {
            let shown = listedTabs.filter { $0.hidden == tab.hidden }
            let next = shown.drop(while: { $0 !== tab }).dropFirst().first
            if let other = next ?? shown.last(where: { $0 !== tab }) { select(other) }
            else { newTab(source: tab) }
        } else if highlighted.contains(tab.number) {
            highlight(tab, selected: false)
        }
        if let web = tab.existingView {
            if web.summitInspector?.isConnected == true || web.summitPictureInPicture()
                || web.fullscreenState != .notInFullscreen || tab.reader || tab.failure != nil {
                if reset { tab.open(pin.page.address) }
                return true
            }
            paused.removeAll { $0.view === web }
        }
        pin.page.space = tab.space
        tab.unload(reset ? pin.page : page)
        if reset { tab.forgetSuspendedHistory() }
        objectWillChange.send()
        save()
        return true
    }
    #endif

    // Script, extension and window closes must still remove the live tab.
    func userClose(_ tab: Tab) {
        #if os(macOS)
        if closePinnedTab(tab) { return }
        #endif
        close(tab)
    }

    func close(_ tab: Tab, saveAfter: Bool = true) {
        guard let index = tabs.firstIndex(where: { $0 === tab }) else { return }
        #if os(macOS)
        if smallWindow {
            nativeWindow?.close()
            return
        }
        #endif
        if recentClose != nil { recentClose = nil }
        if !tab.hidden, let page = tab.page, !SummitCore.isSyncAuthorization(page.address) {
            closed = Array(([page] + closed).prefix(20))
            if page.temporary {
                Task { [weak self, weak page] in
                    try? await Task.sleep(for: .seconds(120))
                    if let page { self?.expireTemporary(page) }
                }
            }
        }
        let opener = tabByID(layout.opener(afterClosing: tab.number, enabled: core.returnToOpener))
        let neighbor = tabByID(layout.neighbor(tab.number, previous: false))
        if let view = tab.existingView { paused.removeAll { $0.view === view } }
        if tab.hidden && !tabs.contains(where: { $0 !== tab && $0.hidden }) {
            layout.clearChanges()
            for (transfer, hidden) in pending where hidden { cancel(transfer) }
        }
        if #available(macOS 15.4, iOS 18.4, *), !tab.hidden { extensions.controller.didCloseTab(tab) }
        #if os(macOS)
        cards.forget(tab)
        #endif
        tab.dispose()
        tabs.remove(at: index)
        profile.releasePrivateStore()
        #if os(macOS)
        if highlighted.contains(tab.number) { highlighted.remove(tab.number) }
        if active === tab, let next = matching(tab).first(where: { highlighted.contains($0.number) }) {
            select(next, preservingSelection: true)
            highlighted.remove(next.number)
            return
        }
        #endif
        if active === tab {
            if let opener, opener.space == tab.space, opener.hidden == tab.hidden { select(opener) }
            else if let neighbor { select(neighbor) }
            else if visibleTabs.isEmpty { newTab(in: activeSpace, container: defaultContainer(in: activeSpace)) }
            else {
                let next = tabs[min(index, tabs.count - 1)]
                select(next.space == tab.space ? next : visibleTabs.last!)
            }
        }
        else if saveAfter { save() }
    }

    func duplicate(_ tab: Tab) {
        guard tabs.contains(tab), let page = tab.page, !SummitCore.isSyncAuthorization(page.address) else { return }
        newTab(hidden: tab.hidden, source: tab, after: tab).open(page.address)
    }

    func reopen() {
        guard canReopen, let page = closed.first else { return }
        recentClose = nil
        closed.removeFirst()
        let tab = newTab(reopening: page)
        tab.tabName = page.tabName
        tab.tabIcon = page.tabIcon
        syncTabAttributes()
        if page.temporary, let url = URL(string: page.address) { tab.loadInContainer(url) }
        else { tab.open(page.address) }
    }

    // Keep one short-lived undo separate from Reopen Closed Tab. Restoring
    // the old list also recovers entries pushed out by a large batch.
    func closeTogether(_ targets: [Tab], keeping anchor: Tab? = nil) {
        guard !targets.isEmpty, targets.allSatisfy({ tabs.contains($0) }) else { return }
        let saved = targets.compactMap { $0.forCloseUndo() }
        let before = saved.isEmpty ? nil : layout.arrangementSnapshot()
        let selection = active.number
        let prior = closed
        let original = Set(tabs)
        if let anchor, targets.contains(active) { select(anchor) }
        for tab in targets.reversed() { close(tab, saveAfter: false) }
        save()
        guard let before, let first = saved.first else { return }
        let batch = ClosedTabs(tabs: saved, space: first.space, selected: selection, previous: prior,
                               placeholder: original.contains(active) ? nil : active.number,
                               pins: tabs.filter { !$0.pinID.isEmpty }.numbers,
                               arrangement: before, version: layout.arrangementVersion)
        recentClose = batch
        let id = batch.id
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(20))
            if self?.recentClose?.id == id { self?.recentClose = nil }
        }
    }

    var undoableClose: ClosedTabs? {
        guard let batch = recentClose, !active.hidden, active.space == batch.space,
              batch.version == layout.arrangementVersion,
              batch.pins == tabs.filter({ !$0.pinID.isEmpty }).numbers else { return nil }
        return batch
    }

    func undoClose(_ id: UUID) {
        guard let batch = undoableClose, id == batch.id,
              batch.tabs.allSatisfy({ tabByID($0.number) == nil }) else { return }
        recentClose = nil
        closed = batch.previous
        let placeholder = batch.placeholder.flatMap(tabByID)
        tabs += batch.tabs
        layout.restoreArrangement(batch.arrangement)
        let byID = Dictionary(uniqueKeysWithValues: tabs.map { ($0.number, $0) })
        tabs = layout.order.compactMap { byID[$0.int64Value] }
        if #available(macOS 15.4, iOS 18.4, *) {
            for item in batch.tabs { extensions.controller.didOpenTab(item) }
        }
        select(tabByID(batch.selected) ?? active)
        if let placeholder, placeholder !== active, placeholder.address.isEmpty,
           placeholder.existingView == nil, placeholder.pendingLoad == nil { close(placeholder) }
    }

    // Number keys and tab cycling follow the strip, passing over tabs
    // hidden by a collapsed group. Command-9 selects the last shown tab.
    var listedTabs: [Tab] {
        let byID = Dictionary(uniqueKeysWithValues: tabs.map { ($0.number, $0) })
        return stripRows.compactMap { $0.header ? nil : byID[$0.number] }
    }

    func selectNumber(_ number: Int) {
        let shown = listedTabs
        let index = number == 9 ? shown.count - 1 : number - 1
        if shown.indices.contains(index) { select(shown[index]) }
    }

    func cycle(_ step: Int) {
        let tabs = listedTabs
        guard let index = tabs.firstIndex(where: { $0 === active }) else { return }
        select(tabs[(index + step + tabs.count) % tabs.count])
    }

    func save() { profile.save() }

    fileprivate var snapshot: SummitWindow {
        let regular = tabs.filter { !$0.hidden && $0.page != nil }
        let index = regular.firstIndex { $0 === active } ?? 0
        let window = SummitWindow(tabs: regular.compactMap(\.page), selected: UInt(index),
                                  numbers: regular.numbers, layout: layout)
        #if os(macOS)
        window.compact = compactMode
        window.focus = focusMode
        #endif
        return window
    }

    func flush() {
        save()
        let error = core.flush()
        if !error.isEmpty { notice = error }
    }

    func clearContainerActivity(_ id: UInt32) {
        for window in profile.browsers {
            window.closed.removeAll { $0.container == id }
            if let batch = window.recentClose, batch.tabs.contains(where: { $0.container == id }) {
                window.recentClose = nil
            } else {
                window.recentClose?.previous.removeAll { $0.container == id }
            }
            for tab in window.tabs where tab.container == id {
                tab.forgetSuspendedHistory()
                #if os(macOS)
                window.cards.forget(tab)
                #endif
            }
            window.objectWillChange.send()
        }
    }

    func clearHistory() {
        for window in profile.browsers {
            #if os(macOS)
            window.cards.clear(window)
            #endif
            window.closed.removeAll()
            window.recentClose = nil
            for tab in window.tabs { tab.forgetSuspendedHistory() }
            window.layout.clearChanges()
            window.objectWillChange.send()
        }
        profile.releaseTemporaryStores()
        core.clearHistory()
        objectWillChange.send()
    }

    func clearSiteData() async {
        profile.liveFolders.clearSiteData(true)
        defer { profile.liveFolders.clearSiteData(false) }
        for window in profile.browsers {
            window.recentClose = nil
            for tab in window.tabs { tab.forgetSuspendedHistory() }
        }
        for store in await profile.storesForClearing() {
            await store.removeData(ofTypes: WKWebsiteDataStore.allWebsiteDataTypes(), modifiedSince: .distantPast)
        }
    }

    enum LinkFormat { case address, clean, markdown, highlight }

    func copy(_ value: String) {
        #if os(macOS)
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(value, forType: .string)
        #else
        UIPasteboard.general.string = value
        #endif
    }

    func copyLink(_ format: LinkFormat, from target: Tab? = nil) {
        #if os(macOS)
        if format == .address, let target {
            let addresses = selectedAddresses(at: target)
            if !addresses.isEmpty { copy(addresses) }
            return
        }
        #endif
        guard let tab = target ?? active, let page = tab.page, !SummitCore.isSyncAuthorization(page.address) else { return }
        switch format {
        case .address: copy(core.share(page.address, privateMode: tab.hidden))
        case .clean: copy(core.share(page.address, privateMode: true))
        case .markdown: copy(core.markdown(page, privateMode: tab.hidden))
        case .highlight:
            let document = tab.document
            Task {
                let link = await tab.highlightedLink()
                guard active === tab, tab.browser === self, tab.document == document else { return }
                if let link { copy(link) }
                else { notice = "Select a distinct passage on the original page to copy a link with a highlight." }
            }
        }
    }

    func readLater(_ page: SummitPage) {
        if core.readLater(page) == nil { notice = "Could not add this page to the Reading List." }
        objectWillChange.send()
    }

    func configureRules(_ view: WKWebView, for target: URL? = nil) {
        let controller = view.configuration.userContentController
        controller.removeAllContentRuleLists()
        if view.configuration.websiteDataStore.isPersistent {
            guard core.blockTrackers else { return }
            #if os(iOS)
            if let url = target ?? view.url, core.blockingOff(url.absoluteString) { return }
            #endif
        }
        rules.forEach { controller.add($0) }
    }

    func applyExceptions(_ url: URL, in view: WKWebView, preferences: WKWebpagePreferences) {
        #if os(iOS)
        configureRules(view, for: url)
        #else
        if core.blockTrackers && core.blockingOff(url.absoluteString) {
            preferences.summitExcludeRuleLists(Set(rules.map(\.identifier)))
        }
        #endif
    }

    func updateRules() {
        for window in profile.browsers {
            for tab in window.tabs {
                if let web = tab.existingView { window.configureRules(web) }
            }
            window.objectWillChange.send()
        }
    }

    private func loadRules() async {
        do {
            guard let store = WKContentRuleListStore.default(),
                  let file = Bundle.main.url(forResource: "TrackerRules", withExtension: "txt"),
                  let revision = Bundle.main.object(forInfoDictionaryKey: "TrackerRulesVersion") as? String
            else { throw CocoaError(.fileReadUnknown) }
            let names = try String(contentsOf: file, encoding: .utf8).split(separator: "\n").map(String.init)
            guard !names.isEmpty else { throw CocoaError(.fileReadCorruptFile) }
            var compiled: [WKContentRuleList] = []
            for (index, name) in names.enumerated() {
                blockerStatus = "Preparing rules… \(index + 1) of \(names.count)"
                // WebCore identifies Summit and CNAME lists by their prefix.
                let key = name + "-" + revision
                if let existing = try? await store.contentRuleList(forIdentifier: key) {
                    compiled.append(existing)
                    continue
                }
                guard let url = Bundle.main.url(forResource: name, withExtension: "json") else {
                    throw CocoaError(.fileNoSuchFile)
                }
                let source = try await Task.detached { try String(contentsOf: url, encoding: .utf8) }.value
                guard let list = try await store.compileContentRuleList(forIdentifier: key, encodedContentRuleList: source)
                else { throw CocoaError(.fileReadCorruptFile) }
                compiled.append(list)
            }
            bundled = compiled
            profile.startFilters()
            blockerStatus = "Summit lists ready"
            updateRules()
        } catch {
            blockerStatus = error.localizedDescription
            if core.blockTrackers {
                notice = "Summit could not load the blocking lists. " + blockerStatus
            }
        }
    }
}

extension Browser: WKDownloadDelegate {
    func track(_ download: WKDownload, hidden: Bool) {
        pending[download] = hidden
        download.delegate = self
    }

    #if os(iOS)
    static func downloadTooLarge(_ size: Int64, available: Int64?) -> Bool {
        guard size > 0, let available, available >= 0 else { return false }
        return size > available
    }
    #endif

    func download(_ download: WKDownload, decideDestinationUsing response: URLResponse,
                  suggestedFilename: String, completionHandler: @escaping (URL?) -> Void) {
        let directory = Self.downloadDirectory
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            #if os(iOS)
            // Include purgeable space. An unknown length or unavailable
            // volume estimate should never prevent a download.
            let capacity = try? directory.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
            if Self.downloadTooLarge(response.expectedContentLength, available: capacity?.volumeAvailableCapacityForImportantUsage) {
                throw CocoaError(.fileWriteOutOfSpace)
            }
            #endif
            let filename = (suggestedFilename as NSString).lastPathComponent
            guard !filename.isEmpty, !filename.hasPrefix("."), !filename.contains(":"),
                  !filename.contains("\\"), !filename.contains("\0") else { throw CocoaError(.fileWriteInvalidFileName) }
            for number in 1...10000 {
                let candidate = directory.appendingPathComponent(SummitCore.filename(filename, number: UInt(number)))
                if !FileManager.default.fileExists(atPath: candidate.path),
                   !profile.browsers.contains(where: { window in
                       window.transfers.values.contains(candidate) || window.paused.contains { $0.destination == candidate }
                   }) {
                    transfers[download] = candidate
                    completionHandler(candidate)
                    return
                }
            }
            throw CocoaError(.fileWriteFileExists)
        } catch {
            pending.removeValue(forKey: download)
            notice = error.localizedDescription
            completionHandler(nil)
        }
    }

    func cancel(_ download: WKDownload) {
        transfers.removeValue(forKey: download)
        pending.removeValue(forKey: download)
        download.cancel { _ in }
    }

    func pause(_ download: WKDownload) {
        guard let destination = transfers[download], let view = download.webView,
              let hidden = pending.removeValue(forKey: download) else { return }
        download.cancel { [weak self, weak view] data in
            self?.transfers.removeValue(forKey: download)
            // The tab can change windows while WebKit prepares resume data.
            guard let view, let tab = view.navigationDelegate as? Tab, let owner = tab.browser,
                  owner.tabs.contains(tab) else { return }
            if let data {
                owner.paused.append(Paused(destination: destination, data: data, hidden: hidden, view: view))
            } else {
                owner.panel = nil
                owner.notice = "This server did not provide resume data. Restart the download from its page."
            }
        }
    }

    func resume(_ item: Paused) {
        guard let view = item.view, paused.contains(where: { $0.id == item.id }) else { return }
        paused.removeAll { $0.id == item.id }
        view.resumeDownload(fromResumeData: item.data) { [weak view] download in
            guard let tab = view?.navigationDelegate as? Tab, let owner = tab.browser,
                  owner.tabs.contains(tab) else { download.cancel { _ in }; return }
            owner.track(download, hidden: item.hidden)
            owner.transfers[download] = item.destination
        }
    }

    func downloadDidFinish(_ download: WKDownload) {
        guard let hidden = pending.removeValue(forKey: download) else { return }
        if let file = transfers.removeValue(forKey: download) {
            if hidden {
                guard tabs.contains(where: { $0.hidden }) else { return }
                privateDownloads.insert(file, at: 0)
            } else {
                _ = core.recordDownload(file, privateMode: false)
                for window in profile.browsers {
                    window.savedDownloads.removeAll { $0 == file }
                    window.savedDownloads.insert(file, at: 0)
                }
            }
            if active.hidden == hidden { panel = .downloads }
        }
    }

    func download(_ download: WKDownload, didFailWithError error: Error, resumeData: Data?) {
        guard let hidden = pending.removeValue(forKey: download) else { return }
        if let destination = transfers.removeValue(forKey: download), let data = resumeData,
           let view = download.webView, tabs.contains(where: { $0.existingView === view }) {
            paused.append(Paused(destination: destination, data: data, hidden: hidden, view: view))
            if active.hidden == hidden { panel = .downloads }
            return
        }
        if active.hidden == hidden { notice = error.localizedDescription }
    }
}

#if os(macOS)
extension Browser {
    // A Mac window can contain both kinds of tabs. Only its current
    // browsing mode participates in a move or merge.
    func peers(for tab: Tab) -> [Browser] {
        profile.browsers.filter {
            $0 !== self && !$0.smallWindow && $0.nativeWindow != nil && $0.active?.hidden == tab.hidden && !$0.tabs.isEmpty
        }
    }

    func windowReady(_ request: WindowRequest?) {
        if smallWindow { positionSmallWindow() }
        if request?.focusAddress == true && active.address.isEmpty && active.existingView == nil { focusAddress = true }
        if let dragID = request?.tab, tabs.count == 1, active.existingView == nil, active.address.isEmpty,
           let source = profile.browsers.first(where: { $0 !== self && $0.tabs.contains { $0.dragID == dragID } }),
           let page = source.tabs.first(where: { $0.dragID == dragID }) {
            _ = source.transfer([page], to: self, replacingBlank: true)
        }
        for window in profile.browsers { window.objectWillChange.send() }
    }

    func moveToNewWindow(_ page: Tab) {
        guard tabs.count > 1, tabs.contains(page) else { return }
        panel = nil
        requestWindow?(WindowRequest(tab: page.dragID, hidden: page.hidden))
    }

    func mergeWindows() {
        guard !smallWindow else { return }
        for other in peers(for: active) {
            let pages = other.tabs.filter { $0.hidden == active.hidden }
            if !other.transfer(pages, to: self, merging: true) {
                notice = "Some windows couldn’t be merged. Finish any open dialogs and try again."
            }
        }
    }

    func receiveDrop(_ dragID: UUID, relativeTo target: Tab, after: Bool) -> Bool {
        guard target.hidden == active.hidden,
              let source = peers(for: target).first(where: { $0.tabs.contains { $0.dragID == dragID } }),
              let tab = source.tabs.first(where: { $0.dragID == dragID }),
              source.transfer([tab], to: self) else { return false }
        if tab.pinID.isEmpty == target.pinID.isEmpty {
            layout.move(tab.number, relativeTo: target.number, after: after)
            layoutChanged()
        }
        return true
    }

    @discardableResult
    func transfer(_ pages: [Tab], to destination: Browser, merging: Bool = false, replacingBlank: Bool = false,
                  groupMove: SummitGroupMove? = nil) -> Bool {
        guard let first = pages.first, destination !== self, nativeWindow != nil,
              peers(for: first).contains(destination), destination.panel == nil,
              destination.nativeWindow?.attachedSheet == nil, panel == nil || panel == .tabs,
              pages.allSatisfy({ $0.browser === self && $0.hidden == first.hidden && tabs.contains($0) }),
              !replacingBlank || (destination.tabs.count == 1 && destination.active.address.isEmpty
                && destination.active.existingView == nil) else { return false }
        let moving = Set(pages)
        let before = tabs.filter { !$0.hidden }
        let sourceIndex = tabs.firstIndex(of: active) ?? 0
        let nextPane = tabByID(layout.neighbor(active.number, previous: false))
        let remaining = tabs.filter { !moving.contains($0) }
        let placeholder = replacingBlank ? destination.active : nil
        let space = replacingBlank ? first.space : destination.active.space
        var pins = Set(destination.tabs.map(\.pinID))
        let unpin = pages.filter { !$0.pinID.isEmpty && !pins.insert($0.pinID).inserted }
        let selected = groupMove != nil && moving.contains(active) ? active! : first
        if let groupMove {
            guard !merging, !replacingBlank, pages.allSatisfy({ $0.pinID.isEmpty }),
                  layout.transferGroup(groupMove, tabs: pages.numbers, to: destination.layout) else { return false }
        } else {
            guard layout.transfer(pages.numbers, to: destination.layout, unpin: unpin.numbers, keepGroups: merging) else { return false }
        }

        cards.finish(self, commit: false)
        destination.cards.finish(destination, commit: false)
        setHighlights([])
        panel = nil
        if moving.contains(active) {
            pageEditor?.close(returnFocus: false)
            extensionPopup = nil
            if #available(macOS 15.4, *) { extensions.cancelPopupRequest(in: self) }
        }
        for page in pages {
            if resend?.tab === page { resend?.answer(false) }
            cards.forget(page)
            page.fieldPrompt?.dismiss()
            if unloading === page { unloading = nil }
            page.space = space
            if unpin.contains(page) { page.pinID = "" }
            page.browser = destination
            if let web = page.existingView {
                for (download, hidden) in pending where download.webView === web {
                    destination.track(download, hidden: hidden)
                    pending.removeValue(forKey: download)
                    if let file = transfers.removeValue(forKey: download) { destination.transfers[download] = file }
                }
                destination.paused.append(contentsOf: paused.filter { $0.view === web })
                paused.removeAll { $0.view === web }
            }
        }
        if first.hidden && !remaining.contains(where: { $0.hidden }) {
            layout.clearChanges()
            destination.privateDownloads.append(contentsOf: privateDownloads)
            privateDownloads.removeAll()
        }
        // Commit both lists before selection triggers a session write. Keep
        // the existing WKWebViews, stores, history and delegates in place.
        let incoming = destination.tabs.filter { $0 !== placeholder } + pages
        let lookup = Dictionary(uniqueKeysWithValues: incoming.map { ($0.number, $0) })
        destination.tabs = destination.layout.order.compactMap { lookup[$0.int64Value] }
        tabs = remaining
        if #available(macOS 15.4, *) {
            for (index, page) in before.enumerated() where moving.contains(page) {
                extensions.controller.didMoveTab(page, from: index, in: self)
            }
            if let placeholder, !placeholder.hidden { extensions.controller.didCloseTab(placeholder) }
        }
        if !remaining.isEmpty && moving.contains(active) {
            if let nextPane, remaining.contains(nextPane) { select(nextPane) }
            else { select(remaining[min(sourceIndex, remaining.count - 1)]) }
        }
        if !merging {
            destination.select(selected)
            destination.nativeWindow?.deminiaturize(nil)
            destination.nativeWindow?.makeKeyAndOrderFront(nil)
        } else { destination.save() }
        if remaining.isEmpty {
            let window = nativeWindow
            detach()
            window?.close()
        }
        return true
    }
}
#endif

import SwiftUI
import WebKit

struct ClosedTabs: Identifiable {
    let id = UUID()
    let tabs: [Tab]
    let space: String
    let selected: Int64
    let previous: [SummitPage]
    let placeholder: Int64?
    let pins: [NSNumber]
    let arrangement: SummitTabLayout
    let version: UInt64
}

struct CloseNotice: View {
    @ObservedObject var browser: Browser

    var body: some View {
        if let batch = browser.undoableClose {
            HStack(spacing: 12) {
                Text(batch.tabs.count == 1 ? "Closed 1 tab" : "Closed \(batch.tabs.count) tabs")
                Button("Undo") { browser.undoClose(batch.id) }
                    .accessibilityLabel("Undo Closing Tabs")
                Button("Dismiss", systemImage: "xmark") { browser.recentClose = nil }
                    .labelStyle(.iconOnly).buttonStyle(.plain)
            }
            .padding(.horizontal, 16).padding(.vertical, 10)
            .background(.regularMaterial, in: Capsule()).padding(.bottom, 12)
        }
    }
}

// Keep a confirmation tied to the actual documents the user saw. A later
// navigation or a newly opened tab must never be swept into the action.
struct TabBatch {
    enum Action: Equatable {
        case others, left, right, duplicates, unload, group(Int64)
        var unloads: Bool {
            switch self {
            case .unload, .group: return true
            default: return false
            }
        }
    }
    let action: Action
    let anchor: Tab
    struct Target {
        let tab: Tab
        let document: UUID
        let address: String
        let label: String
    }
    let targets: [Target]

    @MainActor
    init(_ action: Action, _ anchor: Tab, _ targets: [Tab]) {
        self.action = action
        self.anchor = anchor
        self.targets = targets.map { Target(tab: $0, document: $0.document, address: $0.address, label: $0.label) }
    }
}

extension Browser {
    func batchTargets(_ action: TabBatch.Action, at anchor: Tab) -> [Tab] {
        guard anchor.space == active.space, tabs.contains(anchor) else { return [] }
        let scope = matching(anchor)
        guard let position = scope.firstIndex(of: anchor) else { return [] }
        switch action {
        case .others: return scope.filter { $0 !== anchor && $0.pinID.isEmpty }
        case .left: return scope[..<position].filter { $0.pinID.isEmpty }
        case .right: return scope.dropFirst(position + 1).filter { $0.pinID.isEmpty }
        case .unload: return scope.filter { $0 !== anchor && canUnload($0) }
        case let .group(number):
            let members = Set(groupMembers(number))
            return scope.filter { members.contains($0) && canUnload($0) }
        case .duplicates:
            var result = Set<NSNumber>()
            #if os(macOS)
            let recent = cards.recent.map { NSNumber(value: $0) }
            #else
            let recent = scope.sorted { $0.use.lastUsed > $1.use.lastUsed }.numbers
            #endif
            // The same URL in two website data stores can be different pages.
            for group in Dictionary(grouping: scope, by: \.container).values {
                let pages = group.filter { $0.page != nil && !SummitCore.isSyncAuthorization($0.address) }
                let fixed = pages.map { tab in
                    NSNumber(value: tab === active || !tab.pinID.isEmpty || !layout.tiles(tab.number).isEmpty
                             || (!tab.unloaded && !canUnload(tab)))
                }
                result.formUnion(SummitTabLayout.duplicateTabs(pages.numbers, addresses: pages.map(\.address),
                                                              fixed: fixed, recent: recent))
            }
            return scope.filter { result.contains(NSNumber(value: $0.number)) }
        }
    }

    func askForBatch(_ action: TabBatch.Action, at anchor: Tab) {
        let targets = batchTargets(action, at: anchor)
        if !targets.isEmpty { pendingBatch = TabBatch(action, anchor, targets) }
        else {
            panel = nil
            notice = action == .duplicates ? "No duplicate tabs can be closed." : "No eligible tabs in this space."
        }
    }

    func applyBatch(_ batch: TabBatch) async {
        var protected = Set<Tab>()
        if batch.action.unloads || batch.action == .duplicates {
            for target in batch.targets {
                if !target.tab.unloaded, !(await target.tab.safeToRelease()) { protected.insert(target.tab) }
            }
        }
        let current = Set(batchTargets(batch.action, at: batch.anchor))
        let targets = batch.targets.compactMap { target -> Tab? in
            let tab = target.tab
            guard current.contains(tab), !protected.contains(tab), tab.document == target.document,
                  tab.address == target.address else { return nil }
            return tab
        }
        if !protected.isEmpty {
            panel = nil
            let count = protected.count == 1 ? "one tab" : "\(protected.count) tabs"
            notice = "Kept \(count) with possible unsaved changes or ongoing activity."
        }
        guard !targets.isEmpty else { return }
        if batch.action.unloads {
            for tab in targets {
                if let page = tab.page { tab.unload(page) }
            }
            objectWillChange.send()
            save()
        } else {
            panel = nil
            closeTogether(targets, keeping: batch.anchor)
        }
    }

    func bookmarkAllTabs() {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "'Tabs' yyyy-MM-dd HH:mm"
        let name = formatter.string(from: Date())
        let pages = tabs.filter { !$0.hidden }.compactMap(\.page).filter { !SummitCore.isSyncAuthorization($0.address) }
        let count = core.bookmarkTabs(pages, folder: name)
        if count > 0 { bookmarksChanged() }
        panel = nil
        notice = count == 0 ? "No regular tabs were bookmarked."
            : "Saved \(count) of \(pages.count) regular tabs in Other Bookmarks › \(name)."
    }
}

struct TabBatchMenu: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab

    var body: some View {
        Menu("Close Tabs") {
            Button("Other Tabs…") { browser.askForBatch(.others, at: tab) }
            #if os(macOS)
            Button(browser.verticalTabs ? "Tabs Above…" : "Tabs to the Left…") { browser.askForBatch(.left, at: tab) }
            Button(browser.verticalTabs ? "Tabs Below…" : "Tabs to the Right…") { browser.askForBatch(.right, at: tab) }
            #endif
            Button("Duplicate Tabs…") { browser.askForBatch(.duplicates, at: tab) }
        }
        Button("Unload Other Tabs…") { browser.askForBatch(.unload, at: tab) }
        if !tab.hidden, let batch = browser.undoableClose {
            Button("Undo Closing Tabs") { browser.undoClose(batch.id) }
        }
    }
}

struct TabBatchConfirmation: ViewModifier {
    @ObservedObject var browser: Browser
    let inTabs: Bool
    func body(content: Content) -> some View {
        let batch = browser.pendingBatch
        let verb = batch?.action.unloads == true ? "Unload" : "Close"
        let count = batch?.targets.count ?? 0
        let title = "\(verb) \(count) \(batch?.anchor.hidden == true ? "private " : "")\(count == 1 ? "tab" : "tabs") in this space?"
        content.confirmationDialog(title, isPresented: Binding(
            get: { browser.pendingBatch != nil && (browser.panel == .tabs) == inTabs },
            set: { if !$0 { browser.pendingBatch = nil } }), titleVisibility: .visible, presenting: batch) { request in
            Button(verb, role: .destructive) { Task { await browser.applyBatch(request) } }
        } message: { request in
            Text((request.action.unloads ? "Pages reload when selected. Unsaved changes may be lost. " : "Unsaved changes and back history will be lost. ")
                 + request.targets.prefix(3).map(\.label).joined(separator: ", ")
                 + (request.targets.count > 3 ? "…" : ""))
        }
    }
}

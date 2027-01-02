import SwiftUI
import WebKit

// Window-level presentation keeps the manager usable across browser windows,
// including small windows. Closing it drops the contents and stops sampling.
@MainActor
final class TaskManagerWindow: NSObject, NSWindowDelegate {
    static let shared = TaskManagerWindow()
    private(set) var window: NSWindow?
    private(set) var model: TaskManager?

    func show() {
        if let window {
            window.deminiaturize(nil)
            window.makeKeyAndOrderFront(nil)
            return
        }
        let manager = TaskManager()
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 770, height: 455),
                              styleMask: [.titled, .resizable, .closable, .miniaturizable],
                              backing: .buffered, defer: false)
        window.title = "Task Manager"
        window.isRestorable = false
        window.isReleasedWhenClosed = false
        window.delegate = self
        window.contentViewController = NSHostingController(rootView: TaskManagerView(manager: manager))
        window.setContentSize(NSSize(width: 770, height: 455))
        window.center()
        self.window = window
        model = manager
        window.makeKeyAndOrderFront(nil)
    }

    func windowWillClose(_ notification: Notification) {
        model = nil
        window?.contentViewController = nil
        window = nil
    }
}

@MainActor
final class TaskManager: ObservableObject {
    struct Target: Equatable {
        let id: UUID
        let window: UUID
        let document: UUID
        let addressHash: Int
        let process: Int32
        let unloaded: Bool

        @MainActor
        init(_ tab: Tab, in browser: Browser) {
            id = tab.dragID
            window = browser.stripID
            document = tab.document
            addressHash = tab.address.hashValue
            process = tab.existingView?.summitProcessID() ?? 0
            unloaded = tab.unloaded
        }
    }

    struct Entry: Identifiable {
        let row: SummitTaskRow
        let targets: [Target]
        let canUnload: Bool
        var id: String {
            if row.pid == 0 { return "tab-" + (row.tabs.first ?? "") }
            return "\(row.role)-\(row.pid)-\(row.started)"
        }
        var canEnd: Bool { row.pid > 0 && row.started > 0 && row.role != "browser" }
    }

    enum Action: String {
        case show = "Show Tab", reload = "Reload", unload = "Unload", end = "End Process"
    }
    private let sampler = SummitTasks()
    @Published private(set) var entries: [Entry] = []
    @Published var selection: String?
    @Published var notice = ""
    var selected: Entry? { entries.first(where: { $0.id == selection }) }

    @discardableResult
    func refresh() -> [Entry] {
        var targets: [String: Target] = [:]
        var unloadable = Set<String>()
        for browser in BrowserProfile.shared.browsers {
            for tab in browser.tabs {
                let key = tab.dragID.uuidString
                let hidden = tab.hidden || browser.privateWindow || SummitCore.isSyncAuthorization(tab.address)
                sampler.addTab(key, view: tab.existingView, title: hidden ? "" : tab.label,
                               private: hidden, unloaded: tab.unloaded)
                targets[key] = Target(tab, in: browser)
                if browser.canUnload(tab) { unloadable.insert(key) }
            }
        }
        entries = sampler.sample().map { row in
            Entry(row: row, targets: row.tabs.compactMap { targets[$0] },
                  canUnload: row.tabs.contains(where: unloadable.contains))
        }
        if selected == nil { selection = nil }
        return entries
    }

    private func resolve(_ target: Target) -> Tab? {
        guard let owner = BrowserProfile.shared.browsers.first(where: { $0.stripID == target.window }),
              let tab = owner.tabs.first(where: { $0.dragID == target.id }),
              tab.browser === owner, target == Target(tab, in: owner) else { return nil }
        return tab
    }

    // A menu or confirmation may have remained open across a navigation,
    // a move to another window, or a new tab joining this process.
    @discardableResult
    func perform(_ action: Action, on entry: Entry) async -> Bool {
        notice = ""
        defer { refresh() }
        guard let fresh = refresh().first(where: { $0.id == entry.id }),
              fresh.targets == entry.targets else {
            notice = "The task changed. Select it again."
            return false
        }
        if action == .end {
            guard fresh.canEnd, sampler.endProcess(fresh.row) else {
                notice = "This process can’t be ended."
                return false
            }
            return true
        }
        var count = 0
        for target in entry.targets {
            guard let tab = resolve(target), let browser = tab.browser else { continue }
            switch action {
            case .show:
                guard browser.nativeWindow?.attachedSheet == nil else { continue }
                browser.select(tab)
                browser.bringForward()
                return true
            case .reload:
                guard !tab.loading, tab.pendingLoad == nil, tab.dialog == nil,
                      browser.resend?.tab !== tab else { continue }
                if tab.unloaded { tab.activate() } else { tab.reload() }
            case .unload:
                guard await tab.safeToRelease(), !Task.isCancelled, resolve(target) === tab else { continue }
                browser.unload(tab)
                if !tab.unloaded { continue }
            case .end: break
            }
            count += 1
        }
        if count != entry.targets.count {
            notice = action == .unload ? "Kept visible or busy tabs and pages with possible unsaved changes."
                : "Some tabs changed or are busy."
        }
        return count > 0
    }
}

private struct TaskManagerView: View {
    @ObservedObject var manager: TaskManager
    @State private var prompt: TaskManager.Entry?
    @State private var action = TaskManager.Action.unload
    @State private var busy = false

    private func perform(_ action: TaskManager.Action, on entry: TaskManager.Entry) {
        guard !busy else { return }
        busy = true
        Task {
            await manager.perform(action, on: entry)
            busy = false
        }
    }

    private func button(_ choice: TaskManager.Action, enabled: Bool) -> some View {
        Button(choice.rawValue) {
            guard let entry = manager.selected else { return }
            if choice == .end || choice == .unload {
                action = choice
                prompt = entry
            } else { perform(choice, on: entry) }
        }
        .disabled(!enabled || busy)
    }

    var body: some View {
        VStack(spacing: 0) {
            Table(manager.entries, selection: $manager.selection) {
                TableColumn("Task") { item in
                    Text(verbatim: item.row.title).lineLimit(1).help(item.row.title)
                }.width(min: 210, ideal: 375)
                TableColumn("CPU") { item in
                    Text(item.row.cpu).frame(maxWidth: .infinity, alignment: .trailing).monospacedDigit()
                }.width(76)
                TableColumn("Memory") { item in
                    Text(item.row.memory).frame(maxWidth: .infinity, alignment: .trailing).monospacedDigit()
                }.width(90)
                TableColumn("Process") { item in
                    Text(item.row.pid > 0 ? String(item.row.pid) : "–")
                        .frame(maxWidth: .infinity, alignment: .trailing).monospacedDigit()
                }.width(72)
            }
            .contextMenu(forSelectionType: String.self) { _ in } primaryAction: { ids in
                if let entry = manager.entries.first(where: { ids.contains($0.id) }), !entry.targets.isEmpty {
                    perform(.show, on: entry)
                }
            }
            Divider()
            HStack {
                button(.end, enabled: manager.selected?.canEnd == true)
                Spacer()
                button(.show, enabled: manager.selected?.targets.isEmpty == false)
                button(.unload, enabled: manager.selected?.canUnload == true)
                button(.reload, enabled: manager.selected?.targets.isEmpty == false)
            }.padding(12)
            Text(manager.notice.isEmpty ? "CPU shows the share of one core. Memory shows resident usage. Updates every two seconds." : manager.notice)
                .font(.caption).foregroundStyle(.secondary).frame(maxWidth: .infinity, alignment: .leading)
                .padding(.horizontal, 14).padding(.bottom, 10)
        }
        .frame(minWidth: 605, minHeight: 275)
        .task {
            while !Task.isCancelled {
                manager.refresh()
                do { try await Task.sleep(for: .seconds(2)) } catch { return }
            }
        }
        .alert(action.rawValue + "?", isPresented: Binding(get: { prompt != nil },
            set: { if !$0 { prompt = nil } }), presenting: prompt) { entry in
            Button(action.rawValue, role: .destructive) { perform(action, on: entry) }
            Button("Cancel", role: .cancel) {}
        } message: { entry in
            if action == .end {
                Text("Ending process \(String(entry.row.pid)) can interrupt all pages using it. Unsaved changes and downloads may be lost.")
            } else {
                Text("Unload eligible background tabs in this process? Pages will reload when selected. Unsaved work may be lost.")
            }
        }
    }
}

import SwiftUI

extension Browser {
    func groupPages(_ number: Int64, matching text: String = "") -> [Tab] {
        let members = groupMembers(number).filter { $0.hidden == active.hidden }
        let query = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !query.isEmpty else { return members }
        // Keep blank and unloaded tabs in the same order. Asking a tab for
        // its web view here would wake every sleeping page in a large group.
        let pages = members.map { tab in
            let address = SummitCore.isSyncAuthorization(tab.address) ? "" : tab.address
            return SummitPage(address: address, title: tab.label)
        }
        return SummitCore.openTabs(pages, matching: query, limit: UInt(pages.count)).map { members[$0.intValue] }
    }
}

// Use the field editor's commands so Up and Down work while typing, without
// intercepting key events intended for the page under a hover preview.
final class GroupSearchField: NSSearchField {
    var didFocus: (() -> Void)?
    var wantsFocus = false {
        didSet { if wantsFocus && !oldValue { focusWhenAttached() } }
    }
    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        focusWhenAttached()
    }
    private func focusWhenAttached() {
        guard wantsFocus, window != nil else { return }
        DispatchQueue.main.async { [weak self] in
            guard let self, wantsFocus, let window, currentEditor() == nil else { return }
            window.makeFirstResponder(self)
        }
    }
    override func becomeFirstResponder() -> Bool {
        let accepted = super.becomeFirstResponder()
        if accepted { didFocus?() }
        return accepted
    }
}

private struct GroupFilter: NSViewRepresentable {
    let focus: Bool
    let lock: () -> Void
    let edit: (String) -> Void
    let step: (Int) -> Void
    let pick: () -> Void

    class Coordinator: NSObject, NSSearchFieldDelegate {
        var field: GroupFilter
        init(_ field: GroupFilter) { self.field = field }

        func controlTextDidChange(_ notification: Notification) {
            if let search = notification.object as? NSSearchField { field.edit(search.stringValue) }
        }

        func control(_ control: NSControl, textView: NSTextView, doCommandBy command: Selector) -> Bool {
            switch command {
            case #selector(NSResponder.moveDown(_:)): field.step(1)
            case #selector(NSResponder.moveUp(_:)): field.step(-1)
            case #selector(NSResponder.insertNewline(_:)): field.pick()
            default: return false
            }
            return true
        }
    }

    func makeCoordinator() -> Coordinator { Coordinator(self) }
    func makeNSView(context: Context) -> GroupSearchField {
        let field = GroupSearchField()
        field.placeholderString = "Filter by title or address"
        field.setAccessibilityLabel("Filter tabs in group")
        field.delegate = context.coordinator
        return field
    }
    func updateNSView(_ field: GroupSearchField, context: Context) {
        context.coordinator.field = self
        field.didFocus = focus ? nil : lock
        field.wantsFocus = focus
    }
}

struct GroupPanel: View {
    @ObservedObject var browser: Browser
    let group: SummitTabRow
    let locked: Bool
    @State private var filter = ""
    @State private var selected: Int64?

    private func pick(_ tab: Tab?) {
        guard let tab, browser.groupPages(group.number, matching: filter).contains(tab) else { return }
        browser.select(tab)
    }

    var body: some View {
        let pages = browser.groupPages(group.number, matching: filter)
        let preferred = selected ?? (filter.isEmpty ? browser.active.number : nil)
        let index = pages.firstIndex { $0.number == preferred } ?? 0
        let current = pages.isEmpty ? nil : pages[index]
        VStack(alignment: .leading, spacing: 7) {
            HStack {
                Text(group.path).font(.headline).lineLimit(1)
                Spacer()
                Text(String(group.count)).foregroundStyle(.secondary).monospacedDigit()
            }
            GroupFilter(focus: locked) {
                browser.cards.showGroup(group.number, in: browser)
            } edit: { text in
                filter = text
                selected = nil
            } step: { delta in
                if pages.indices.contains(index + delta) { selected = pages[index + delta].number }
            } pick: { pick(current) }
            if pages.isEmpty {
                Text("No matching tabs").foregroundStyle(.secondary).frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                ScrollViewReader { proxy in
                    ScrollView {
                        LazyVStack(spacing: 0) {
                            ForEach(pages) { tab in
                                Button { pick(tab) } label: {
                                    HStack {
                                        if !tab.tabIcon.isEmpty { Text(tab.tabIcon).lineLimit(1) }
                                        else { Image(systemName: tab.unloaded ? "moon" : "globe") }
                                        Text(tab.label).lineLimit(1)
                                        Spacer()
                                        if tab === browser.active { Image(systemName: "checkmark") }
                                    }
                                    .padding(.horizontal, 7).frame(height: 28)
                                    .background(current === tab ? Color.accentColor.opacity(0.2) : .clear,
                                                in: RoundedRectangle(cornerRadius: 5))
                                    .contentShape(Rectangle())
                                }
                                .buttonStyle(.plain)
                                .accessibilityAddTraits(current === tab ? .isSelected : [])
                                .id(tab.number)
                            }
                        }
                    }
                    .onChange(of: current?.number, initial: true) { _, id in
                        if let id { proxy.scrollTo(id) }
                    }
                }
            }
        }
        .padding(10).frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
        .shadow(color: .black.opacity(0.2), radius: 12, y: 4)
        .onHover { browser.cards.hoverGroup(group.number, in: browser, inside: $0) }
        .onDisappear {
            if browser.cards.group == group.number { browser.cards.dismissDetail() }
        }
    }
}

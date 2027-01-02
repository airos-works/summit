import SwiftUI
import UniformTypeIdentifiers

struct GroupEditor: Identifiable {
    let id = UUID()
    var tab: Tab?
    var group: SummitTabRow?
    var customizing: Tab?
    var parent: Int64 = 0
    var selection: [Tab] = []
}

extension Array where Element == Tab {
    @MainActor var numbers: [NSNumber] { map { NSNumber(value: $0.number) } }
}

extension Browser {
    func tabByID(_ id: Int64) -> Tab? { tabs.first { $0.number == id } }

    func matching(_ tab: Tab) -> [Tab] {
        tabs.filter { $0.space == tab.space && $0.hidden == tab.hidden }
    }

    var stripRows: [SummitTabRow] {
        layout.rows(visibleTabs.numbers, selected: active.number)
    }

    var paneTabs: [Tab] {
        guard let active else { return [] }
        let panes = layout.tiles(active.number).compactMap { tabByID($0.int64Value) }
        return panes.allSatisfy { $0.space == active.space && $0.hidden == active.hidden } ? panes : []
    }

    func activatePanes() {
        active.activate()
        for tab in paneTabs where tab !== active { tab.activate() }
    }

    func layoutChanged() {
        applyOrder()
        objectWillChange.send()
        save()
    }

    func restoreLayout(redo: Bool) {
        let changes = layout.restoreChange(redo)
        if !changes.isEmpty {
            #if os(macOS)
            setHighlights([])
            #endif
            for (id, saved) in changes {
                guard let tab = tabByID(id.int64Value) else { continue }
                if tab.space != saved.space { tab.space = core.resolvedSpace(saved.space) }
                if tab.tabName != saved.name { tab.tabName = saved.name }
                if tab.tabIcon != saved.icon { tab.tabIcon = saved.icon }
            }
            syncTabAttributes()
        }
        activatePanes()
        layoutChanged()
    }

    func tidy() async {
        let current = active!
        let candidates = matching(current).filter { $0.page != nil && !SummitCore.isSyncAuthorization($0.address) }
        var fixed = [NSNumber]()
        for tab in candidates {
            var busy = tab.loading
            if let web = tab.existingView {
                let state = await web.requestMediaPlaybackState()
                busy = busy || state == .playing || web.cameraCaptureState != .none || web.microphoneCaptureState != .none
            }
            fixed.append(NSNumber(value: busy))
        }
        guard active === current, candidates.allSatisfy({ tabs.contains($0) && $0.space == current.space }) else { return }
        if layout.tidy(candidates.numbers, addresses: candidates.map(\.address), titles: candidates.map(\.title), fixed: fixed) {
            layoutChanged()
        } else {
            notice = "No loose tabs to group by website."
        }
    }

    func customize(_ tab: Tab, name: String, icon: String) {
        guard tab.browser === self, tabs.contains(tab) else { return }
        var name = SummitPage.cleanTabName(name)
        let icon = SummitPage.cleanTabIcon(icon)
        // Accepting the current page title should still follow the next
        // navigation, as it does on air/OS.
        if tab.tabName.isEmpty && name == SummitPage.cleanTabName(tab.label) { name = "" }
        guard name != tab.tabName || icon != tab.tabIcon else { return }
        layout.noteChange(name != tab.tabName ? "Rename Tab" : "Change Tab Icon")
        tab.tabName = name
        tab.tabIcon = icon
        syncTabAttributes()
        layoutChanged()
    }

    func editGroup(_ editor: GroupEditor) {
        panel = nil
        groupEditor = editor
    }

    func add(_ tab: Tab, to group: Int64, title: String = "", parent: Int64 = 0) {
        add([tab], to: group, title: title, parent: parent)
    }

    func add(_ pages: [Tab], to group: Int64, title: String = "", parent: Int64 = 0) {
        guard let tab = pages.first, pages.allSatisfy({
            tabs.contains($0) && $0.pinID.isEmpty && $0.space == tab.space && $0.hidden == tab.hidden
        }) else { return }
        let destination = group == 0 ? parent : group
        if destination != 0 && !layout.groups(matching(tab).numbers).contains(where: { $0.number == destination }) { return }
        _ = layout.groupTabs(pages.numbers, into: group, title: title, parent: parent)
        layoutChanged()
    }

    func groupMembers(_ group: Int64) -> [Tab] {
        layout.members(group).compactMap { tabByID($0.int64Value) }.filter { $0.space == active.space }
    }

    // The shared edge test handles uneven rows and custom splits. Unlike
    // Next Tile, these actions stop at the outside edge of the layout.
    func pane(towards command: String) -> Tab? {
        let id = layout.pane(active.number, towards: command)
        return id == 0 ? nil : paneTabs.first { $0.number == id }
    }

    func selectPane(previous: Bool) {
        if let tab = tabByID(layout.neighbor(active.number, previous: previous)) { select(tab) }
    }

    func follower(of tab: Tab) -> Tab? {
        guard let other = tabByID(layout.follower(tab.number)), other.hidden == tab.hidden,
              other.space == tab.space, paneTabs.contains(tab) else { return nil }
        return other
    }

    @discardableResult
    func join(_ tab: Tab, to anchor: Tab, edge: String = "", focus: Bool = false) -> Bool {
        guard tab !== anchor, anchor.hidden == tab.hidden, anchor.space == tab.space,
              tabs.contains(tab), tabs.contains(anchor) else { return false }
        guard layout.join(tab.number, anchor: anchor.number, edge: edge) else {
            notice = "A layout can have up to four rows of four pages. Try another edge or untile a page."
            return false
        }
        applyOrder()
        select(focus ? tab : anchor)
        return true
    }

    func tile(_ pages: [Tab], as arrangement: String) {
        guard let first = pages.first, pages.allSatisfy({ $0.hidden == first.hidden && $0.space == first.space }),
              layout.tile(pages.numbers, arrangement: arrangement) else { return }
        applyOrder()
        select(pages.contains(active) ? active : first)
    }

    func tileGroup(_ group: Int64) {
        let members = Array(groupMembers(group).prefix(4))
        tile(members, as: members.count > 2 ? "grid" : "side-by-side")
    }

    func separate(_ tab: Tab, all: Bool) {
        layout.untile(tab.number, all: all)
        layoutChanged()
    }

    func groupDrag(_ number: Int64) -> GroupDrag {
        GroupDrag(window: stripID, group: number, members: groupMembers(number).map(\.dragID))
    }

    // Re-resolve both ends after the transfer provider finishes. In
    // particular, don't move a tab that joined a group during the drag.
    private func place(_ drag: GroupDrag, beside target: Tab, after: Bool, into parent: Int64 = 0) -> Bool {
        guard target.browser === self, tabs.contains(target), target.space == active.space, target.pinID.isEmpty,
              let source = profile.browsers.first(where: { $0.stripID == drag.window }) else { return false }
        let moving = source.groupMembers(drag.group)
        guard !moving.isEmpty, moving.count == source.layout.members(drag.group).count,
              moving.map(\.dragID) == drag.members, moving.allSatisfy({
                  $0.browser === source && $0.pinID.isEmpty && $0.hidden == target.hidden
              }) else { return false }
        let move = SummitGroupMove(group: drag.group, tab: parent == 0 ? target.number : 0, after: after, into: parent)
        if source === self {
            guard layout.moveGroup(move) else { return false }
            layoutChanged()
            return true
        }
        #if os(macOS)
        guard source.active.hidden == target.hidden, active.hidden == target.hidden,
              source.nativeWindow?.attachedSheet == nil else { return false }
        return source.transfer(moving, to: self, groupMove: move)
        #else
        return false
        #endif
    }

    func dropOnHeader(_ items: [StripDrop], group: Int64, position: CGFloat) -> Bool {
        let members = groupMembers(group)
        guard items.count == 1, let first = members.first, let last = members.last,
              members.count == layout.members(group).count,
              members.allSatisfy({ $0.hidden == first.hidden }) else { return false }
        switch items[0] {
        case .tab(let item):
            guard let tab = matching(first).first(where: { $0.dragID == item.id }),
                  tab.pinID.isEmpty, layout.groupOf(tab.number) != group else { return false }
            add(tab, to: group)
            return true
        case .group(let drag):
            if position >= 0.25 && position <= 0.75 {
                return place(drag, beside: first, after: false, into: group)
            }
            let after = position > 0.75
            return place(drag, beside: after ? last : first, after: after)
        }
    }

    func dropOnStrip(_ items: [StripDrop], target: Tab, position: CGFloat, pane: Bool = false) -> Bool {
        guard items.count == 1 else { return false }
        switch items[0] {
        case .tab(let item):
            return dropped([item], on: target, stripPosition: pane ? nil : position)
        case .group(let drag):
            return place(drag, beside: target, after: position > 0.5)
        }
    }

    func dropped(_ items: [TabDrag], on target: Tab, stripPosition: CGFloat? = nil, edge: String = "") -> Bool {
        guard items.count == 1 else { return false }
        #if os(macOS)
        if let position = stripPosition, !tabs.contains(where: { $0.dragID == items[0].id }) {
            return receiveDrop(items[0].id, relativeTo: target, after: position > 0.5)
        }
        #endif
        guard let tab = matching(target).first(where: { $0.dragID == items[0].id }),
              tab !== target else { return false }
        if let position = stripPosition {
            guard target.pinID.isEmpty else { return false }
            if position >= 0.25 && position <= 0.75 { return join(tab, to: target, focus: true) }
            guard tab.pinID.isEmpty else { return false }
            layout.move(tab.number, relativeTo: target.number, after: position > 0.75)
            layoutChanged()
            return true
        }
        return join(tab, to: target, edge: edge, focus: true)
    }
}

// Use a random, process-local reference. No address, title or tab index
// is written to the drag pasteboard, including in private mode.
struct TabDrag: Codable, Transferable {
    let id: UUID
    static let contentType = UTType(exportedAs: "works.airos.summit.tab")
    static var transferRepresentation: some TransferRepresentation {
        CodableRepresentation(contentType: contentType).visibility(.ownProcess)
    }
}

// Group drags are distinct from individual tabs. Page tile targets and
// bookmark folders must never treat a group as a single page.
struct GroupDrag: Codable, Transferable {
    let window: UUID
    let group: Int64
    let members: [UUID]
    static var transferRepresentation: some TransferRepresentation {
        CodableRepresentation(contentType: UTType(exportedAs: "works.airos.summit.tab-group")).visibility(.ownProcess)
    }
}

enum StripDrop: Transferable {
    case tab(TabDrag), group(GroupDrag)
    static var transferRepresentation: some TransferRepresentation {
        ProxyRepresentation(importing: { (item: TabDrag) in Self.tab(item) })
        ProxyRepresentation(importing: { (item: GroupDrag) in Self.group(item) })
    }
}

struct GroupForm: View {
    @ObservedObject var browser: Browser
    let edit: GroupEditor
    @State private var name = ""
    @State private var icon = ""
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            Form {
                if edit.customizing != nil {
                    TextField("Tab name", text: $name).onSubmit { submit() }
                    TextField("Icon", text: $icon).onSubmit { submit() }
                    Text("Use an emoji or two letters. Leave a field empty to restore the default.").font(.caption)
                } else {
                    TextField("Group name", text: $name).onSubmit { submit() }
                }
            }
            .formStyle(.grouped)
            .navigationTitle(edit.customizing != nil ? "Rename Tab" : edit.group == nil ? "New Tab Group" : "Rename Group")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { submit() }.disabled(edit.customizing == nil && title.isEmpty)
                }
            }
        }
        #if os(macOS)
        .frame(width: 390, height: edit.customizing == nil ? 140 : 230)
        #endif
        .onAppear {
            name = edit.customizing?.tabName ?? edit.group?.title ?? ""
            icon = edit.customizing?.tabIcon ?? ""
        }
    }

    private var title: String { String(name.trimmingCharacters(in: .whitespacesAndNewlines).prefix(100)) }
    private func submit() {
        if let tab = edit.customizing {
            browser.customize(tab, name: name, icon: icon)
            dismiss()
            return
        }
        guard !title.isEmpty else { return }
        if let tab = edit.tab { browser.add(tab, to: 0, title: title, parent: edit.parent) }
        if !edit.selection.isEmpty { browser.add(edit.selection, to: 0, title: title) }
        if let group = edit.group {
            browser.layout.rename(group.number, title: title)
            browser.layoutChanged()
        }
        dismiss()
    }
}

struct GroupActions: View {
    @ObservedObject var browser: Browser
    let group: SummitTabRow
    private var model: SummitTabLayout { browser.layout }
    private var number: Int64 { group.number }
    private var first: Tab? { browser.groupMembers(number).first }

    var body: some View {
        #if os(macOS)
        if first?.hidden == browser.active.hidden {
            Button("List Tabs in Group", systemImage: "list.bullet") {
                browser.panel = nil
                browser.cards.showGroup(number, in: browser)
            }
        }
        #endif
        Button("New Tab in Group", systemImage: "plus") {
            if let first {
                let tab = browser.newTab(hidden: first.hidden, source: first)
                browser.add(tab, to: number)
                model.collapse(number, state: false)
                browser.layoutChanged()
            }
        }
        Button("Rename Group…", systemImage: "pencil") { browser.editGroup(GroupEditor(group: group)) }
        Menu("Group Color") {
            ForEach(["grey", "blue", "red", "yellow", "green", "pink", "purple", "cyan", "orange"], id: \.self) { color in
                Button(color.capitalized, systemImage: group.color == color ? "checkmark" : "circle") {
                    model.color(number, name: color)
                    browser.layoutChanged()
                }
            }
        }
        if let first {
            let options = model.groups(browser.matching(first).numbers).filter { model.canNest(number, inside: $0.number) }
            if !options.isEmpty {
                Menu("Move Group Into") {
                    ForEach(options, id: \.number) { parent in
                        Button(parent.path) { model.nest(number, inside: parent.number); browser.layoutChanged() }
                    }
                }
            }
            if group.parent != 0 {
                Button("Move to Top Level") { model.nest(number, inside: 0); browser.layoutChanged() }
            }
            if first.hidden == browser.active.hidden {
                Menu("Sort Tabs") {
                    Button("By Website") { browser.sortTabs(byTitle: false, group: number) }
                    Button("By Title") { browser.sortTabs(byTitle: true, group: number) }
                }
            }
        }
        #if os(macOS)
        if group.count >= 2 {
            Button("Tile Group", systemImage: "square.grid.2x2") { browser.tileGroup(number) }
        }
        #endif
        if let first {
            Button("Unload Group Tabs…", systemImage: "moon") { browser.askForBatch(.group(number), at: first) }
        }
        Button("Ungroup") { model.dissolve(number); browser.layoutChanged() }
        Button("Close Group…", role: .destructive) { browser.panel = nil; browser.closingGroup = group }
    }
}

struct TabGroupMenu: View {
    @ObservedObject var browser: Browser
    let tab: Tab
    var body: some View {
        #if os(macOS)
        let selection = browser.selection(at: tab)
        if selection.count > 1 {
            if selection.allSatisfy({ $0.pinID.isEmpty }) {
                Menu("Group Selected Tabs", systemImage: "folder.badge.plus") {
                    Button("New Group…") { browser.editGroup(GroupEditor(selection: selection)) }
                    ForEach(browser.layout.groups(browser.matching(tab).numbers), id: \.number) { group in
                        Button(group.path) { browser.add(selection, to: group.number) }
                    }
                }
            }
            Button("Tile Selected Tabs", systemImage: "square.grid.2x2") {
                browser.tile(selection, as: selection.count == 2 ? "side-by-side" : "grid")
            }.disabled(selection.count > 16)
            Button("Clear Selection") { browser.select(browser.active) }
            Divider()
        }
        #endif
        Button("Rename Tab and Change Icon…", systemImage: "pencil") {
            browser.editGroup(GroupEditor(customizing: tab))
        }
        if tab.pinID.isEmpty {
            let groups = browser.layout.groups(browser.matching(tab).numbers)
            let number = browser.layout.groupOf(tab.number)
            Menu("Add Tab to Group", systemImage: "folder.badge.plus") {
                Button("New Group…") { browser.editGroup(GroupEditor(tab: tab)) }
                if let parent = groups.first(where: { $0.number == number }), parent.depth < 2 {
                    Button("New Group Inside This One…") { browser.editGroup(GroupEditor(tab: tab, parent: number)) }
                }
                ForEach(groups.filter { $0.number != number }, id: \.number) { group in
                    Button(group.path) { browser.add(tab, to: group.number) }
                }
            }
            if let group = groups.first(where: { $0.number == number }) {
                Menu("Tab Group · " + group.title) { GroupActions(browser: browser, group: group) }
                Button("Remove Tab from Group") { browser.layout.ungroup(tab.number); browser.layoutChanged() }
            }
        }
    }
}

struct TilingMenu: View {
    @ObservedObject var browser: Browser
    let tab: Tab
    var body: some View {
        let peers = browser.matching(tab)
        let ids = browser.layout.tiles(tab.number)
        let tiles = ids.compactMap { browser.tabByID($0.int64Value) }
        let candidates = peers.filter { $0 !== tab && !tiles.contains($0) }
        if !candidates.isEmpty {
            Menu("Tile With", systemImage: "rectangle.split.2x1") {
                ForEach(candidates) { peer in
                    Button(peer.label) { browser.join(peer, to: tab) }
                }
            }
        }
        if tiles.isEmpty, let index = peers.firstIndex(of: tab), peers.count > 1 {
            Button("Tile with Previous Tab") { browser.join(tab, to: peers[(index + peers.count - 1) % peers.count], focus: true) }
        }
        if peers.count >= 4 {
            Button("Tile Four Tabs", systemImage: "square.grid.2x2") {
                let start = min(peers.firstIndex(of: tab) ?? 0, peers.count - 4)
                browser.tile(Array(peers[start..<(start + 4)]), as: "grid")
            }
        }
        if !tiles.isEmpty {
            Menu("Tiling Layout") {
                if tiles.count <= 4 {
                    Button("Side by Side") { browser.tile(tiles, as: "side-by-side") }
                    Button("Stacked") { browser.tile(tiles, as: "stacked") }
                }
                Button("Grid") { browser.tile(tiles, as: "grid") }
            }
            #if os(macOS)
            Button(browser.layout.follower(tab.number) == 0 ? "Follower Mode" : "Stop Follower Mode") {
                browser.layout.follow(tab.number)
                browser.layoutChanged()
            }
            #endif
            Button("Untile Tab") { browser.separate(tab, all: false) }
            Button("Untile All") { browser.separate(tab, all: true) }
        }
    }
}

struct GroupChip: View {
    @ObservedObject var browser: Browser
    let group: SummitTabRow
    let vertical: Bool
    let collapsed: Bool
    @State private var size = CGSize.zero
    @State private var targeted = false
    private var color: Color {
        let rgb = group.rgb
        return Color(red: Double(rgb >> 16) / 255, green: Double((rgb >> 8) & 255) / 255, blue: Double(rgb & 255) / 255)
    }
    var body: some View {
        Button {
            #if os(macOS)
            browser.cards.dismissDetail()
            #endif
            browser.layout.collapse(group.number, state: !group.collapsed)
            browser.layoutChanged()
        } label: {
            HStack(spacing: 6) {
                Image(systemName: group.collapsed ? "chevron.right" : "chevron.down").font(.caption.bold())
                if !collapsed {
                    Text(vertical ? group.title : group.path).fontWeight(.semibold).lineLimit(1)
                    if vertical { Spacer(minLength: 0) }
                    Text(String(group.count)).font(.caption).monospacedDigit()
                }
            }
            .padding(.horizontal, 8).frame(height: 28)
            .background(color.opacity(0.13), in: RoundedRectangle(cornerRadius: 7))
            .overlay(alignment: .leading) { Capsule().fill(color).frame(width: 3, height: 17) }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .help(group.path)
        .accessibilityLabel(group.path)
        .contextMenu { GroupActions(browser: browser, group: group) }
        .onGeometryChange(for: CGSize.self) { $0.size } action: { size = $0 }
        #if os(macOS)
        .anchorPreference(key: CardBounds.self, value: .bounds) { [group.number: $0] }
        .onHover { inside in
            if group.collapsed { browser.cards.hoverGroup(group.number, in: browser, inside: inside) }
        }
        #endif
        .draggable(browser.groupDrag(group.number))
        .overlay {
            if targeted {
                RoundedRectangle(cornerRadius: 7).strokeBorder(color, lineWidth: 2).allowsHitTesting(false)
            }
        }
        .dropDestination(for: StripDrop.self) { items, point in
            let position = vertical ? point.y / max(1, size.height) : point.x / max(1, size.width)
            return browser.dropOnHeader(items, group: group.number, position: position)
        } isTargeted: { targeted = $0 }
    }
}

private struct PaneChip: View {
    @ObservedObject var browser: Browser
    @ObservedObject var item: Tab
    let width: CGFloat
    let height: CGFloat
    let vertical: Bool
    var body: some View {
        let active = browser.active === item
        HStack(spacing: 2) {
            Button {
                browser.clickTab(item)
            } label: {
                HStack(spacing: 4) {
                    if width >= 72 {
                        if item.tabIcon.isEmpty { Image(systemName: item.hidden ? "theatermasks" : "globe") }
                        else { Text(item.tabIcon) }
                    }
                    Text(item.label).lineLimit(1).truncationMode(.tail)
                }.frame(maxWidth: .infinity, maxHeight: .infinity)
                    .contentShape(Rectangle())
            }.accessibilityLabel(item.label)
                .accessibilityAddTraits(browser.stripSelection(item) ? .isSelected : [])
            #if os(macOS)
            if width >= 92 { TabSpeaker(tab: item) }
            #endif
            if width > 100 || (width > 52 && active) {
                Button("Close", systemImage: "xmark") { browser.userClose(item) }
                    .labelStyle(.iconOnly)
                    .accessibilityLabel("Close " + item.label)
            }
        }
        .padding(.horizontal, 4)
        .frame(width: max(0, width - 2), height: max(0, height - 2))
        .font(.callout).buttonStyle(.plain)
        .background(browser.stripSelection(item) ? Color.accentColor.opacity(active ? 0.20 : 0.12) : Color.secondary.opacity(0.10),
                    in: RoundedRectangle(cornerRadius: 5))
        .overlay(alignment: .top) {
            if !vertical { Capsule().fill(Color.accentColor.opacity(active ? 1 : 0.28)).frame(height: 2) }
        }
        .tabDetails(item, in: browser)
        .contextMenu { TabActions(browser: browser, item: item) }
        .draggable(TabDrag(id: item.dragID))
        .dropDestination(for: StripDrop.self) { values, point in
            let position = vertical ? point.y / max(1, height - 2) : point.x / max(1, width - 2)
            return browser.dropOnStrip(values, target: item, position: position, pane: true)
        }
    }
}

private struct SplitChip: View {
    @ObservedObject var browser: Browser
    let cells: [SummitPane]
    let vertical: Bool
    var body: some View {
        let rows = vertical ? cells.map(\.frame.maxY).max() ?? 1 : 1
        let selected = cells.contains { $0.number == browser.active.number }
        GeometryReader { bounds in
            let unit = bounds.size.width / CGFloat(cells.count)
            ForEach(Array(cells.enumerated()), id: \.element.number) { index, cell in
                if let item = browser.tabByID(cell.number) {
                    let frame = vertical
                        ? CGRect(x: cell.frame.minX * bounds.size.width, y: cell.frame.minY * 32,
                                 width: cell.frame.width * bounds.size.width, height: cell.frame.height * 32)
                        : CGRect(x: unit * CGFloat(index), y: 0, width: unit, height: 32)
                    PaneChip(browser: browser, item: item, width: frame.width, height: frame.height, vertical: vertical)
                        .position(x: frame.midX, y: frame.midY)
                }
            }
        }
        .frame(width: vertical ? nil : min(680, CGFloat(cells.count) * 125), height: 32 * rows)
        .overlay {
            if selected { RoundedRectangle(cornerRadius: 7).strokeBorder(Color.accentColor, lineWidth: 1).allowsHitTesting(false) }
        }
    }
}

struct StripEntries: View {
    @ObservedObject var browser: Browser
    let vertical: Bool
    var collapsed = false

    private struct Entry {
        let row: SummitTabRow
        let cells: [SummitPane]
        let id: Int64
    }

    private var entries: [Entry] {
        let rows = browser.stripRows
        var result = [Entry]()
        var offset = 0
        while offset < rows.count {
            let row = rows[offset]
            let cells = collapsed || row.header ? [] : browser.layout.cells(row.number)
            let ids = cells.map(\.number)
            // A collapsed group or a pin can separate the tiles. Keep
            // those chips in their normal places in the strip.
            if ids.count > 1 && rows[offset...].prefix(ids.count).map(\.number) == ids &&
                ids.allSatisfy({ browser.layout.groupOf($0) == browser.layout.groupOf(row.number) }) {
                let selected = browser.active.number
                result.append(Entry(row: row, cells: cells, id: ids.contains(selected) ? selected : row.number))
                offset += ids.count
            } else {
                result.append(Entry(row: row, cells: [], id: row.number))
                offset += 1
            }
        }
        return result
    }

    var body: some View {
        ForEach(entries, id: \.id) { entry in
            let row = entry.row
            Group {
                if row.header {
                    GroupChip(browser: browser, group: row, vertical: vertical, collapsed: collapsed)
                } else if !entry.cells.isEmpty {
                    SplitChip(browser: browser, cells: entry.cells, vertical: vertical)
                } else if let tab = browser.tabByID(row.number) {
                    TabChip(browser: browser, item: tab, selected: tab === browser.active, vertical: vertical, collapsed: collapsed)
                }
            }
            .padding(.leading, vertical && !collapsed ? CGFloat(row.depth) * 12 : 0)
            .id(entry.id)
        }
    }
}

struct VerticalTabs<Header: View>: View {
    @ObservedObject var browser: Browser
    var maximum: CGFloat = 380
    @ViewBuilder let header: () -> Header
    @State private var dragging: CGFloat?
    @State private var liveHeight: CGFloat = 240
    @Environment(\.layoutDirection) private var direction
    #if os(macOS)
    private let minimum: CGFloat = 160
    private let collapseAt: CGFloat = 130
    #else
    private let minimum: CGFloat = 150
    private let collapseAt: CGFloat = 120
    #endif
    private var folded: Bool { browser.core.verticalTabsCollapsed }
    private var initial: CGFloat {
        let saved = browser.core.verticalTabsWidth
        return folded ? 46 : limited(CGFloat(saved > 0 ? saved : 218))
    }
    private func limited(_ width: CGFloat) -> CGFloat { min(maximum, max(minimum, width)) }
    private func resize(_ width: CGFloat) {
        browser.changeSidebar(collapsed: width < collapseAt, width: width < collapseAt ? nil : limited(width))
    }
    private func proposed(_ drag: DragGesture.Value) -> CGFloat {
        initial + (browser.sidebarRight ? -drag.translation.width : drag.translation.width)
    }
    var body: some View {
        let actual = dragging ?? initial
        let collapsed = actual < collapseAt
        let trailing = browser.sidebarRight != (direction == .rightToLeft)
        HStack(spacing: 0) {
            if trailing { handle(collapsed, actual) }
            VStack(spacing: 8) {
                HStack {
                    Button { browser.changeSidebar(collapsed: !folded) } label: {
                        Image(systemName: browser.sidebarRight ? "sidebar.right" : "sidebar.left")
                            .frame(width: 26, height: 28)
                    }
                    .help(folded ? "Expand Sidebar" : "Collapse Sidebar")
                    .accessibilityLabel(folded ? "Expand Sidebar" : "Collapse Sidebar")
                    if !collapsed {
                        if browser.showsSpaces { Button(browser.activeSpace.name) { browser.panel = .spaces }.lineLimit(1) }
                        Spacer(minLength: 0)
                        Button("New Tab", systemImage: "plus") { browser.newBlankTab(hidden: browser.active.hidden) }
                            .labelStyle(.iconOnly)
                            .contextMenu { ContainerActions(browser: browser) }
                    }
                }.padding(.horizontal, 6)
                header()
                if browser.barVisible {
                    SidebarBookmarks(browser: browser, collapsed: collapsed)
                }
                Divider()
                ScrollViewReader { proxy in
                    ScrollView {
                        LazyVStack(alignment: .leading, spacing: 3) {
                            StripEntries(browser: browser, vertical: true, collapsed: collapsed)
                        }
                    }
                    .onAppear { proxy.scrollTo(browser.active.number) }
                    .onChange(of: browser.active.number) { _, number in proxy.scrollTo(number) }
                    #if os(macOS)
                    .background {
                        if browser.showsSpaces && browser.core.spaces.count > 1 {
                            SpaceScroll(browser: browser)
                        }
                    }
                    #endif
                }
                if !collapsed, browser.canShowLiveFolders,
                   browser.core.liveFolders.contains(where: { $0.matchesSpace(browser.active.space) }) {
                    Divider()
                    ScrollView {
                        LiveFolderRows(browser: browser, service: browser.profile.liveFolders, narrow: actual < 200)
                            .padding(.horizontal, 5)
                            .onGeometryChange(for: CGFloat.self) { $0.size.height } action: { liveHeight = $0 }
                    }
                    .scrollBounceBehavior(.basedOnSize)
                    .frame(maxHeight: min(240, max(30, liveHeight)))
                }
                Divider()
                Button { browser.panel = .tabs } label: {
                    if collapsed { Image(systemName: "square.on.square") }
                    else { Label("Manage Tabs", systemImage: "square.on.square") }
                }.padding(.vertical, 5).accessibilityLabel("Manage Tabs")
                if browser.showsSpaces { SpaceFoot(browser: browser, collapsed: collapsed) }
            }.padding(6)
            .frame(width: collapsed ? 46 : limited(actual))
            .modifier(SpaceBackground(space: browser.showsSpaces ? browser.activeSpace : nil))
            if !trailing { handle(collapsed, actual) }
        }
    }

    private func handle(_ collapsed: Bool, _ actual: CGFloat) -> some View {
            Rectangle().fill(Color.secondary.opacity(0.18))
                #if os(macOS)
                .frame(width: 4)
                .onHover { over in if over { NSCursor.resizeLeftRight.push() } else { NSCursor.pop() } }
                #else
                .frame(width: 1)
                .overlay { Capsule().fill(.secondary).frame(width: 5, height: 38) }
                .frame(width: 18).contentShape(Rectangle())
                .accessibilityElement()
                .accessibilityLabel("Sidebar width")
                .accessibilityValue(collapsed ? "Collapsed" : "\(Int(limited(actual))) points")
                .accessibilityAdjustableAction { step in
                    switch step {
                    case .increment: resize(folded ? minimum : initial + 24)
                    case .decrement: resize(initial <= minimum ? 0 : initial - 24)
                    @unknown default: break
                    }
                }
                #endif
                .gesture(DragGesture(minimumDistance: 1, coordinateSpace: .global)
                    .onChanged { dragging = proposed($0) }
                    .onEnded { dragging = nil; resize(proposed($0)) })
    }
}

struct PaneDivider: View {
    @ObservedObject var browser: Browser
    let pane: SummitPane
    let size: CGSize
    @State private var resizing = false

    private func equalize() {
        if !resizing && browser.layout.equalize(browser.active.number, splitter: pane.number, size: size) {
            browser.layoutChanged()
        }
    }

    var body: some View {
        Rectangle().fill(Color.secondary.opacity(0.18)).contentShape(Rectangle())
            #if os(macOS)
            .onHover { over in
                if over { (pane.horizontal ? NSCursor.resizeUpDown : NSCursor.resizeLeftRight).push() }
                else { NSCursor.pop() }
            }
            #endif
            .accessibilityLabel(pane.horizontal ? "Horizontal tile divider" : "Vertical tile divider")
            .accessibilityAction(named: "Equalize Tiles", equalize)
            .simultaneousGesture(TapGesture(count: 2).onEnded { equalize() })
            .gesture(DragGesture(minimumDistance: 1, coordinateSpace: .named("SummitPanes"))
                .onChanged { value in
                    if !resizing {
                        browser.layout.noteChange("Resize Tiles")
                        resizing = true
                    }
                    let position = pane.horizontal ? value.location.y : value.location.x
                    browser.layout.resize(browser.active.number, splitter: pane.number, position: position, size: size)
                    browser.objectWillChange.send()
                }
                .onEnded { _ in
                    resizing = false
                    browser.layoutChanged()
                })
    }
}

#if os(macOS)
struct MoveTabActions: View {
    @ObservedObject var browser: Browser
    let tab: Tab
    var body: some View {
        let peers = browser.peers(for: tab)
        Button("Move Tab to New Window") { browser.moveToNewWindow(tab) }
            .disabled(browser.tabs.count < 2)
        if !peers.isEmpty {
            Menu("Move Tab to Window") {
                ForEach(peers, id: \.self) { peer in
                    Button(String(peer.active.label.prefix(60))) {
                        if !browser.transfer([tab], to: peer) {
                            browser.notice = "Finish the other window’s open dialog before moving this tab."
                        }
                    }.disabled(peer.panel != nil || peer.nativeWindow?.attachedSheet != nil)
                }
            }
        }
    }
}
#endif

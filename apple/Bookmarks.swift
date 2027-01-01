import SwiftUI
import UniformTypeIdentifiers

extension SummitBookmark {
    var caption: String {
        if separator { return "Separator" }
        if !title.isEmpty { return title }
        return folder ? "Untitled Folder" : address
    }
    var symbol: String { folder ? "folder" : smart ? "folder.badge.gearshape" : web ? "globe" : "doc" }
    var container: Bool { folder || smart }
    func matches(_ query: String) -> Bool {
        query.isEmpty || [title, address, tags, keywords, notes].contains { $0.localizedCaseInsensitiveContains(query) }
    }
}

struct BookmarkDraft: Identifiable {
    let id = UUID()
    var number: Int64 = 0
    var folder = false
    var parent: Int64
    var title = ""
    var address = ""
    var tags = ""
    var keywords = ""
    var notes = ""

    init(parent: Int64, folder: Bool = true, page: SummitPage? = nil) {
        self.parent = parent
        self.folder = folder
        title = page?.title ?? ""
        address = page?.address ?? ""
    }
    init(_ item: SummitBookmark) {
        number = item.number
        folder = item.folder
        parent = item.parent
        title = item.title
        address = item.address
        tags = item.tags
        keywords = item.keywords
        notes = item.notes
    }
}

extension Browser {
    var bar: SummitBookmark { core.bookmarkRoots[0] }
    var otherBookmarks: SummitBookmark { core.bookmarkRoots[1] }
    var barVisible: Bool {
        get { core.showBookmarksBar }
        set { core.showBookmarksBar = newValue; bookmarksChanged() }
    }
    var barBinding: Binding<Bool> { Binding(get: { self.barVisible }, set: { self.barVisible = $0 }) }

    func bookmark(_ page: SummitPage, onBar: Bool = false) {
        guard !SummitCore.isSyncAuthorization(page.address) else { return }
        if let item = core.bookmark(at: page.address) {
            bookmarkEditor = BookmarkDraft(item)
        } else if core.placeBookmark(page, parent: onBar ? bar.number : otherBookmarks.number, position: -1) {
            bookmarksChanged()
        } else {
            notice = "Summit could not save this bookmark."
        }
    }

    func openBookmark(_ item: SummitBookmark, inNewTab: Bool = false) {
        guard item.web else { return }
        let target = inNewTab ? newTab(hidden: active.hidden) : active!
        target.open(item.address)
    }

    func openFolder(_ children: [SummitBookmark]) {
        let source = active!
        for (index, item) in children.lazy.filter(\.web).prefix(50).enumerated() {
            let tab = newTab(hidden: source.hidden, source: source, background: index > 0)
            tab.open(item.address)
        }
    }

    func moveBookmark(_ item: SummitBookmark, to parent: Int64, at index: Int = -1) {
        if core.moveBookmark(item.number, parent: parent, position: index) { bookmarksChanged() }
    }

    func deleteBookmark(_ item: SummitBookmark) {
        if item.children.isEmpty {
            if core.deleteBookmark(item.number) { bookmarksChanged() }
        } else {
            deletingBookmark = item
        }
    }
}

// A sheet already presenting the library owns its own editor. Never
// present the same editor from both the browser and the library.
struct BookmarkSheets: ViewModifier {
    @ObservedObject var browser: Browser
    var inLibrary = false
    private var owner: Bool { (browser.panel == .bookmarks) == inLibrary }
    func body(content: Content) -> some View {
        content
            .sheet(item: Binding(get: { owner ? browser.bookmarkEditor : nil },
                                 set: { if owner { browser.bookmarkEditor = $0 } })) { draft in
                BookmarkEditor(browser: browser, draft: draft)
            }
            .confirmationDialog("Delete “\(browser.deletingBookmark?.caption ?? "")” and all its contents?",
                isPresented: Binding(get: { owner && browser.deletingBookmark != nil },
                                     set: { if owner && !$0 { browser.deletingBookmark = nil } }),
                titleVisibility: .visible, presenting: browser.deletingBookmark) { item in
                Button("Delete Folder", role: .destructive) {
                    if browser.core.deleteBookmark(item.number) { browser.bookmarksChanged() }
                }
            }
    }
}

private struct BookmarkEditor: View {
    @ObservedObject var browser: Browser
    @State var draft: BookmarkDraft
    @State private var error = ""
    private struct Choice: Identifiable {
        let id: Int64
        let name: String
    }
    private var choices: [Choice] {
        var result = [Choice]()
        func collect(_ node: SummitBookmark, prefix: String) {
            guard node.folder, node.number != draft.number else { return }
            result.append(Choice(id: node.number, name: prefix + node.caption))
            for item in node.children where item.folder { collect(item, prefix: prefix + "　") }
        }
        for root in browser.core.bookmarkRoots { collect(root, prefix: "") }
        return result
    }
    private func save() {
        let n = browser.core.saveBookmark(draft.number, folder: draft.folder, parent: draft.parent,
            title: draft.title, address: draft.address, tags: draft.tags, keywords: draft.keywords, notes: draft.notes)
        if n == 0 {
            error = draft.folder ? "Choose an available folder with room for this item." :
                "Check the address and folder. To change a saved address, edit the existing bookmark."
            return
        }
        browser.bookmarkEditor = nil
        browser.bookmarksChanged()
    }
    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField("Name", text: $draft.title)
                    if !draft.folder {
                        TextField("Address", text: $draft.address)
                            .autocorrectionDisabled()
                            #if os(iOS)
                            .textInputAutocapitalization(.never).keyboardType(.URL)
                            #endif
                    }
                    Picker("Folder", selection: $draft.parent) {
                        ForEach(choices) { Text($0.name).tag($0.id) }
                    }
                }
                Section {
                    TextField("Tags", text: $draft.tags)
                    if !draft.folder { TextField("Keywords", text: $draft.keywords) }
                    TextField("Description", text: $draft.notes, axis: .vertical).lineLimit(2...5)
                } footer: {
                    Text("Separate entries with commas. Put quotes around a tag that contains a comma.")
                }
                if !error.isEmpty { Text(error).foregroundStyle(.red) }
            }
            .formStyle(.grouped)
            .navigationTitle(draft.folder ? (draft.number == 0 ? "New Folder" : "Edit Folder") :
                (draft.number == 0 ? "Add Bookmark" : "Edit Bookmark"))
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { browser.bookmarkEditor = nil } }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Save", action: save).disabled(!draft.folder && draft.address.isEmpty)
                }
            }
        }
        #if os(macOS)
        .frame(width: 480, height: 410)
        #endif
    }
}

private struct BookmarkDrag: Codable, Transferable {
    // Node numbers are profile-local. Only accept move requests from this launch.
    static let launch = UUID()
    let origin: UUID
    let number: Int64
    init(number: Int64) {
        origin = Self.launch
        self.number = number
    }
    static var transferRepresentation: some TransferRepresentation {
        CodableRepresentation(contentType: UTType(exportedAs: "works.airos.summit.bookmark")).visibility(.ownProcess)
    }
}

enum BookmarkDrop: Transferable {
    case node(Int64), tab(UUID), link(String)
    static var transferRepresentation: some TransferRepresentation {
        ProxyRepresentation(importing: { (item: BookmarkDrag) in
            guard item.origin == BookmarkDrag.launch else { throw CocoaError(.fileReadCorruptFile) }
            return Self.node(item.number)
        })
        ProxyRepresentation(importing: { (item: TabDrag) in Self.tab(item.id) })
        ProxyRepresentation(importing: { (url: URL) in Self.link(url.absoluteString) })
        ProxyRepresentation(importing: { (text: String) in Self.link(text) })
    }

    @MainActor func place(in browser: Browser, parent: Int64, position: Int) -> Bool {
        let saved: Bool
        switch self {
        case let .node(number):
            saved = browser.core.moveBookmark(number, parent: parent, position: position)
        case let .tab(id):
            guard let page = browser.pageForBookmarkDrop(id) else { return false }
            saved = browser.core.placeBookmark(page, parent: parent, position: position)
        case let .link(text):
            guard let url = URL(string: text.trimmingCharacters(in: .whitespacesAndNewlines)), url.isWeb else { return false }
            let page = SummitPage(address: url.absoluteString, title: url.host ?? "")
            saved = browser.core.placeBookmark(page, parent: parent, position: position)
        }
        if saved { browser.bookmarksChanged() }
        return saved
    }
}

private enum BookmarkPlacement {
    case inside, before, after

    init(_ item: SummitBookmark, fraction: CGFloat) {
        if item.folder && (item.parent == 0 || (0.25...0.75).contains(fraction)) {
            self = .inside
        } else { self = fraction > 0.5 ? .after : .before }
    }

    @MainActor @discardableResult
    func drop(_ value: BookmarkDrop, on item: SummitBookmark, browser: Browser) -> Bool {
        if self == .inside { return value.place(in: browser, parent: item.number, position: -1) }
        return value.place(in: browser, parent: item.parent, position: item.position + (self == .after ? 1 : 0))
    }
}

private struct BookmarkTarget: ViewModifier {
    let browser: Browser
    let item: SummitBookmark
    var horizontal = false
    @State private var size = CGSize.zero
    @State private var hovering = false
    func body(content: Content) -> some View {
        content
            .onGeometryChange(for: CGSize.self) { $0.size } action: { size = $0 }
            .background(hovering ? Color.accentColor.opacity(0.18) : Color.clear, in: RoundedRectangle(cornerRadius: 5))
            .dropDestination(for: BookmarkDrop.self) { values, point in
                guard values.count == 1 else { return false }
                let fraction = horizontal ? point.x / max(1, size.width) : point.y / max(1, size.height)
                return BookmarkPlacement(item, fraction: fraction).drop(values[0], on: item, browser: browser)
            } isTargeted: { hovering = $0 }
    }
}

private struct BookmarkActions: View {
    @ObservedObject var browser: Browser
    let item: SummitBookmark
    var body: some View {
        if item.web {
            Button("Open") { browser.openBookmark(item) }
            Button("Open in New Tab") { browser.openBookmark(item, inNewTab: true) }
        }
        if item.container {
            Button("Open All in Tabs") {
                browser.openFolder(item.smart ? browser.core.smartResults(item.number, container: browser.active.container) : item.children)
            }
        }
        if item.folder {
            Button("New Folder…") { browser.bookmarkEditor = BookmarkDraft(parent: item.number) }
            Button("New Bookmark…") { browser.bookmarkEditor = BookmarkDraft(parent: item.number, folder: false) }
        }
        if item.parent != 0 {
            if !item.separator {
                Button(item.folder ? "Edit Folder…" : "Edit Bookmark…") { browser.bookmarkEditor = BookmarkDraft(item) }
            }
            if item.parent == browser.bar.number {
                Button("Remove from Bookmarks Bar") { browser.moveBookmark(item, to: browser.otherBookmarks.number) }
            } else {
                Button("Add to Bookmarks Bar") { browser.moveBookmark(item, to: browser.bar.number) }
            }
            Button("Move Up") { browser.moveBookmark(item, to: item.parent, at: item.position - 1) }
                .disabled(item.position == 0)
            Button("Move Down") { browser.moveBookmark(item, to: item.parent, at: item.position + 2) }
            Divider()
            Button(item.folder ? "Delete Folder…" : item.separator ? "Delete Separator" : "Delete Bookmark",
                   role: .destructive) { browser.deleteBookmark(item) }
        }
    }
}

private struct FolderMenu: View {
    @ObservedObject var browser: Browser
    let items: [SummitBookmark]
    var resolved = false
    var body: some View {
        // Query results can repeat a page for multiple visits. Display
        // positions identify these transient rows, never saved node IDs.
        ForEach(Array(items.prefix(300).enumerated()), id: \.offset) { _, item in
            if item.separator {
                Divider()
            } else if item.folder || (item.smart && !resolved) {
                Menu(item.caption, systemImage: item.symbol) {
                    // The core has applied nesting limits and expandQueries to
                    // all descendants of a saved search. Don't resolve them twice.
                    FolderMenu(browser: browser, items: item.folder ? item.children : browser.core.smartResults(item.number, container: browser.active.container),
                               resolved: resolved || item.smart)
                }
            } else {
                Button(item.caption) { browser.openBookmark(item) }.disabled(!item.web)
            }
        }
        if items.count > 300 {
            Button("More Bookmarks…") { browser.panel = .bookmarks }
        }
        if items.contains(where: \.web) {
            Divider()
            Button("Open All in Tabs") { browser.openFolder(items) }
        }
    }
}

struct BookmarkStar: View {
    @ObservedObject var browser: Browser
    let page: SummitPage
    var body: some View {
        let item = browser.core.bookmark(at: page.address)
        let label = item == nil ? "Bookmark This Page" : "Edit Bookmark"
        #if os(macOS)
        Menu {
            if let item {
                Text("In " + browser.core.bookmarkPath(item.number))
                Button("Edit Bookmark…") { browser.bookmarkEditor = BookmarkDraft(item) }
                if item.parent == browser.bar.number {
                    Button("Remove from Bookmarks Bar") { browser.moveBookmark(item, to: browser.otherBookmarks.number) }
                } else {
                    Button("Add to Bookmarks Bar") { browser.moveBookmark(item, to: browser.bar.number) }
                }
                Button("Remove Bookmark", role: .destructive) { browser.deleteBookmark(item) }
            } else {
                Button("Add to Bookmarks Bar") { browser.bookmark(page, onBar: true) }
                Button("Add to Bookmarks") { browser.bookmark(page) }
                Button("Add to Folder…") {
                    browser.bookmarkEditor = BookmarkDraft(parent: browser.otherBookmarks.number, folder: false, page: page)
                }
            }
        } label: {
            Image(systemName: item == nil ? "star" : "star.fill").frame(width: 24, height: 28)
        }
        .menuIndicator(.hidden).menuStyle(.borderlessButton).fixedSize()
        .accessibilityLabel(label).help(label)
        #else
        Button { browser.bookmark(page, onBar: true) } label: {
            Image(systemName: item == nil ? "star" : "star.fill").frame(minWidth: 36, minHeight: 40)
        }.accessibilityLabel(label)
        #endif
    }
}

private struct BookmarkFrames: PreferenceKey {
    static var defaultValue: [Int64: CGRect] { [:] }
    static func reduce(value: inout [Int64: CGRect], nextValue: () -> [Int64: CGRect]) {
        value.merge(nextValue()) { _, value in value }
    }
}

struct BookmarkLibrary: View {
    @ObservedObject var browser: Browser
    @State private var query = ""
    @State private var expanded = Set<Int64>()
    @State private var importing = false
    @State private var exporting = false
    @State private var result = ""
    @State private var frames = [Int64: CGRect]()
    @GestureState private var dragging: CGPoint?
    private var core: SummitCore { browser.core }

    private struct Row: Identifiable {
        let item: SummitBookmark
        let depth: Int
        var id: Int64 { item.number }
    }
    private var rows: [Row] {
        var result = [Row]()
        func append(_ item: SummitBookmark, depth: Int, showingAll: Bool) {
            let index = result.count
            let match = showingAll || item.matches(query)
            result.append(Row(item: item, depth: depth))
            if item.folder && (!query.isEmpty || expanded.contains(item.number)) {
                for child in item.children { append(child, depth: depth + 1, showingAll: match) }
            }
            if !match && result.count == index + 1 { result.removeLast() }
        }
        for root in core.bookmarkRoots { append(root, depth: 0, showingAll: query.isEmpty) }
        return result
    }

    @ViewBuilder private func label(_ item: SummitBookmark) -> some View {
        if item.folder {
            Button {
                if !expanded.insert(item.number).inserted { expanded.remove(item.number) }
            } label: {
                HStack {
                    Image(systemName: expanded.contains(item.number) || !query.isEmpty ? "chevron.down" : "chevron.right")
                        .font(.caption).frame(width: 10)
                    Image(systemName: "folder").foregroundStyle(Color.accentColor).frame(width: 18)
                    Text(item.caption).lineLimit(1).fontWeight(.medium)
                    Text("\(item.children.count)").foregroundStyle(.secondary).font(.caption)
                }
            }.buttonStyle(.plain)
        } else if item.separator {
            Divider().frame(height: 18).accessibilityLabel("Separator")
        } else if item.smart {
            Menu(item.caption, systemImage: item.symbol) {
                FolderMenu(browser: browser, items: core.smartResults(item.number, container: browser.active.container), resolved: true)
            }
        } else {
            Button { browser.openBookmark(item) } label: {
                HStack(spacing: 8) {
                    Image(systemName: item.symbol).foregroundStyle(.secondary).frame(width: 18)
                    VStack(alignment: .leading, spacing: 3) {
                        Text(item.caption).lineLimit(1)
                        Text(item.web ? core.display(item.address) : "Stored for editing and export")
                            .font(.caption).foregroundStyle(.secondary).lineLimit(1)
                        if !item.tags.isEmpty { Text(item.tags).font(.caption).foregroundStyle(.secondary).lineLimit(1) }
                    }
                }.padding(.leading, 18).frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())
            }.buttonStyle(.plain).disabled(!item.web)
        }
    }

    private func placement(_ point: CGPoint?, on item: SummitBookmark) -> BookmarkPlacement? {
        guard let point, let frame = frames[item.number], frame.contains(point) else { return nil }
        return BookmarkPlacement(item, fraction: (point.y - frame.minY) / max(1, frame.height))
    }

    private func moveHandle(_ item: SummitBookmark) -> some View {
        Image(systemName: "line.3.horizontal").foregroundStyle(.secondary)
            .frame(width: 28, height: 32).contentShape(Rectangle())
            .accessibilityLabel("Move " + item.caption)
            .gesture(DragGesture(minimumDistance: 3, coordinateSpace: .named("bookmarkRows"))
                .updating($dragging) { gesture, point, _ in point = gesture.location }
                .onEnded { gesture in
                    for target in rows {
                        guard let landing = placement(gesture.location, on: target.item) else { continue }
                        if item.number != target.id {
                            landing.drop(.node(item.number), on: target.item, browser: browser)
                        }
                        break
                    }
                })
    }

    private func line(_ row: Row) -> some View {
        let landing = placement(dragging, on: row.item)
        return HStack {
            if row.item.parent == 0 { label(row.item) }
            else { label(row.item).draggable(BookmarkDrag(number: row.item.number)) }
            Spacer(minLength: 0)
            if row.item.parent != 0 { moveHandle(row.item) }
            Menu { BookmarkActions(browser: browser, item: row.item) } label: {
                Image(systemName: "ellipsis.circle").frame(minWidth: 26, minHeight: 28)
            }.accessibilityLabel("Options for " + row.item.caption)
            #if os(macOS)
            .menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize()
            #endif
        }
        .buttonStyle(.borderless)
        .padding(.leading, CGFloat(min(row.depth, 8)) * 16)
        .padding(.vertical, 5)
        .contentShape(Rectangle())
        .background {
            GeometryReader { proxy in
                Color.clear.preference(key: BookmarkFrames.self,
                    value: [row.id: proxy.frame(in: .named("bookmarkRows"))])
            }
        }
        .background(landing == .inside ? Color.accentColor.opacity(0.18) : .clear, in: RoundedRectangle(cornerRadius: 5))
        .overlay(alignment: landing == .before ? .top : .bottom) {
            if landing == .before || landing == .after { Color.accentColor.frame(height: 2) }
        }
        .contextMenu { BookmarkActions(browser: browser, item: row.item) }
        .modifier(BookmarkTarget(browser: browser, item: row.item))
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Button("New Folder…", systemImage: "folder.badge.plus") {
                    browser.bookmarkEditor = BookmarkDraft(parent: browser.otherBookmarks.number)
                }
                Spacer()
                Button("Import…", systemImage: "square.and.arrow.down") { importing = true }
                Button("Export…", systemImage: "square.and.arrow.up") { exporting = true }
            }.buttonStyle(.borderless).lineLimit(1)
            #if os(iOS)
            .labelStyle(.iconOnly).font(.title3).controlSize(.large)
            #endif
            if core.canUndoBookmarkDeletion {
                Button("Undo Delete", systemImage: "arrow.uturn.backward") {
                    if core.undoBookmarkDeletion() { browser.bookmarksChanged() }
                }
            }
            if !result.isEmpty { Text(result).foregroundStyle(.secondary) }
            Divider()
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 0) {
                    let shown = rows
                    if shown.isEmpty { Text("No matching bookmarks").foregroundStyle(.secondary) }
                    ForEach(shown) { row in line(row) }
                }.coordinateSpace(name: "bookmarkRows")
                .onPreferenceChange(BookmarkFrames.self) { frames = $0 }
            }
        }.padding()
        .searchable(text: $query)
        .onAppear { expanded.formUnion(core.bookmarkRoots.map(\.number)) }
        .modifier(BookmarkSheets(browser: browser, inLibrary: true))
        .fileImporter(isPresented: $importing, allowedContentTypes: [.html, .json]) { selection in
            do {
                let url = try selection.get()
                let scoped = url.startAccessingSecurityScopedResource()
                defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                result = core.importBookmarks(url)
                browser.bookmarksChanged()
            } catch { result = error.localizedDescription }
        }
        .fileExporter(isPresented: $exporting, document: exporting ? BookmarkFile(data: core.exportBookmarks()) : nil,
                      contentType: .html, defaultFilename: "Summit Bookmarks") { export in
            if case .failure(let error) = export { result = error.localizedDescription }
        }
    }
}

private struct BookmarkFile: FileDocument {
    static var readableContentTypes: [UTType] { [.html] }
    let data: Data

    init(data: Data) { self.data = data }
    init(configuration: ReadConfiguration) throws {
        guard let bytes = configuration.file.regularFileContents else { throw CocoaError(.fileReadCorruptFile) }
        data = bytes
    }
    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

struct BookmarkMenu: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab

    var body: some View {
        let page = tab.page.flatMap { SummitCore.isSyncAuthorization($0.address) ? nil : $0 }
        let item = page.flatMap { browser.core.bookmark(at: $0.address) }
        Button("Bookmark This Page") {
            if let page { browser.bookmark(page) }
        }.keyboardShortcut("d").disabled(page == nil || item != nil)
        Button("Add to Bookmarks Bar") {
            if let item { browser.moveBookmark(item, to: browser.bar.number) }
            else if let page { browser.bookmark(page, onBar: true) }
        }.keyboardShortcut("d", modifiers: [.command, .shift]).disabled(page == nil || item?.parent == browser.bar.number)
        if let item {
            Button("Edit Bookmark…") { browser.bookmarkEditor = BookmarkDraft(item) }
            Button("Remove Bookmark", role: .destructive) { browser.deleteBookmark(item) }
        }
        Button("New Folder…") { browser.bookmarkEditor = BookmarkDraft(parent: browser.otherBookmarks.number) }
        #if os(macOS)
        Button("Bookmark All Tabs") { browser.bookmarkAllTabs() }.disabled(tab.hidden)
        #endif
        Button("Show All Bookmarks") { browser.panel = .bookmarks }.keyboardShortcut("b")
        if browser.core.canUndoBookmarkDeletion {
            Button("Undo Delete Bookmark") {
                if browser.core.undoBookmarkDeletion() { browser.bookmarksChanged() }
            }
        }
        Divider()
        Menu("Bookmarks Bar") { FolderMenu(browser: browser, items: browser.bar.children) }
        FolderMenu(browser: browser, items: browser.otherBookmarks.children)
    }
}

private struct BarItem: View {
    @ObservedObject var browser: Browser
    let item: SummitBookmark
    var vertical = false
    var body: some View {
        Group {
            if item.separator {
                Divider().padding(vertical ? .vertical : .horizontal, 5)
            } else if item.container {
                Menu {
                    FolderMenu(browser: browser, items: item.folder ? item.children : browser.core.smartResults(item.number, container: browser.active.container),
                               resolved: item.smart)
                } label: {
                    Label(item.caption, systemImage: item.symbol)
                }.menuStyle(.borderlessButton).menuIndicator(.hidden)
            } else {
                Button {
                    #if os(macOS)
                    browser.openBookmark(item, inNewTab: !Browser.actionModifiers.intersection([.option, .command]).isEmpty)
                    #else
                    browser.openBookmark(item)
                    #endif
                } label: {
                    Label(item.caption, systemImage: item.symbol)
                }.disabled(!item.web)
            }
        }
        .lineLimit(1).help(item.caption)
        .frame(maxWidth: .infinity, alignment: .leading)
        .contentShape(Rectangle())
        .contextMenu { BookmarkActions(browser: browser, item: item) }
        .draggable(BookmarkDrag(number: item.number))
        .modifier(BookmarkTarget(browser: browser, item: item, horizontal: !vertical))
    }
}

struct SidebarBookmarks: View {
    @ObservedObject var browser: Browser
    var collapsed: Bool
    #if os(macOS)
    private let rowHeight: CGFloat = 22
    #else
    private let rowHeight: CGFloat = 41
    #endif
    var body: some View {
        let root = browser.bar
        if collapsed {
            Menu {
                FolderMenu(browser: browser, items: root.children)
                Button("Show All Bookmarks") { browser.panel = .bookmarks }
            } label: {
                Image(systemName: "book").frame(width: 26, height: 24)
            }.menuStyle(.borderlessButton).menuIndicator(.hidden).accessibilityLabel("Bookmarks Bar")
            .modifier(BookmarkTarget(browser: browser, item: root))
        } else if !root.children.isEmpty {
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 3) {
                    ForEach(root.children, id: \.number) { item in
                        BarItem(browser: browser, item: item, vertical: true).frame(height: rowHeight)
                    }
                }
            }.frame(height: CGFloat(min(5, root.children.count)) * (rowHeight + 3))
        }
    }
}

#if os(macOS)
struct BookmarkBar: View {
    @ObservedObject var browser: Browser

    private func width(_ item: SummitBookmark) -> CGFloat {
        if item.separator { return 14 }
        let attributes: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 12)]
        return min(164, ceil((item.caption as NSString).size(withAttributes: attributes).width) + 36)
    }
    private func visible(_ items: [SummitBookmark], width available: CGFloat) -> Int {
        var remaining = available - 24
        for (i, item) in items.enumerated() {
            remaining -= width(item) + 6
            if remaining < (i == items.count - 1 ? 0 : 32) { return i }
        }
        return items.count
    }

    var body: some View {
        let root = browser.bar
        let items = root.children
        GeometryReader { proxy in
            let count = visible(items, width: proxy.size.width)
            HStack(spacing: 6) {
                ForEach(items.prefix(count), id: \.number) { item in
                    BarItem(browser: browser, item: item).frame(width: width(item), height: 21)
                }
                if count < items.count {
                    Menu {
                        FolderMenu(browser: browser, items: Array(items.dropFirst(count)))
                    } label: {
                        Image(systemName: "chevron.right.2")
                    }.menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize().accessibilityLabel("More Bookmarks")
                }
                HStack {
                    if items.isEmpty {
                        Button("Add to Bookmarks Bar…", systemImage: "star") {
                            browser.bookmarkEditor = BookmarkDraft(parent: root.number, folder: false, page: browser.active.page)
                        }.foregroundStyle(.secondary)
                    }
                    Spacer(minLength: 0)
                }.frame(maxHeight: .infinity).contentShape(Rectangle())
                .modifier(BookmarkTarget(browser: browser, item: root))
                .contextMenu {
                    Button("New Folder…") { browser.bookmarkEditor = BookmarkDraft(parent: root.number) }
                    Button("Show All Bookmarks") { browser.panel = .bookmarks }
                    Button("Hide Bookmarks Bar") { browser.barVisible = false }
                }
            }
            .buttonStyle(.borderless).font(.system(size: 12))
            .padding(.horizontal, 10).frame(height: 26)
        }.frame(height: 26)
    }
}
#endif

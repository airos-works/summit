import SwiftUI
import UniformTypeIdentifiers

struct SpaceDraft: Identifiable {
    let id = UUID()
    var space: SummitSpace?
    var moving: Tab?
    var theme = false
}

extension Browser {
    var spacePages: [SummitPage] {
        profile.browsers.filter { !$0.smallWindow && !$0.privateWindow }.flatMap { window in
            window.tabs.compactMap { tab -> SummitPage? in
                guard !tab.hidden, !tab.temporary, tab.pinID.isEmpty, !tab.loading,
                      tab.failure == nil, !SummitCore.isSyncAuthorization(tab.address) else { return nil }
                return tab.page
            }
        }
    }

    func copySpaceLinks() {
        guard showsSpaces, !active.hidden else { return }
        let links = core.spaceLinks(active.space, pages: spacePages)
        if links.isEmpty { notice = "There are no links to copy." }
        else { copy(links) }
    }

    func exportSpaces() {
        guard showsSpaces, !active.hidden else { return }
        spaceExport = BookmarkFile(data: core.exportSpaces(spacePages))
    }

    func editSpace(_ draft: SpaceDraft) {
        panel = nil
        spaceEditor = draft
    }
}

extension SummitSpace {
    var tint: Color {
        color.isEmpty ? .accentColor : Color(red: Double(rgb >> 16) / 255,
            green: Double((rgb >> 8) & 255) / 255, blue: Double(rgb & 255) / 255)
    }
}

struct SpaceDialogs: ViewModifier {
    @ObservedObject var browser: Browser
    func body(content: Content) -> some View {
        content
            .fileExporter(isPresented: Binding(get: { browser.spaceExport != nil },
                set: { if !$0 { browser.spaceExport = nil } }), document: browser.spaceExport,
                contentType: .html, defaultFilename: "Summit Spaces") { result in
                if case .failure(let error) = result { browser.notice = error.localizedDescription }
            }
            .confirmationDialog("Move Tab to Space", isPresented: Binding(
                get: { browser.choosingSpaceFor != nil }, set: { if !$0 { browser.choosingSpaceFor = nil } }),
                titleVisibility: .visible, presenting: browser.choosingSpaceFor) { tab in
                SpaceDestinations(browser: browser, tab: tab)
            }
            .sheet(item: $browser.spaceEditor) { draft in
                if draft.theme, let space = draft.space { SpaceThemeForm(browser: browser, space: space) }
                else { SpaceForm(browser: browser, draft: draft) }
            }
            .confirmationDialog("Delete this space?", isPresented: Binding(
                get: { browser.removingSpace != nil }, set: { if !$0 { browser.removingSpace = nil } }
            ), presenting: browser.removingSpace) { space in
                Button("Delete Space", role: .destructive) { browser.deleteSpace(space) }
                Button("Cancel", role: .cancel) {}
            } message: { space in
                Text("Tabs in “\(space.name)” move to the first remaining space and keep their containers. Other spaces using its container revert to their own store or the default. Website data stays until cleared in Settings.")
            }
    }
}

private struct SpaceForm: View {
    @ObservedObject var browser: Browser
    let draft: SpaceDraft
    @State private var name: String
    @State private var icon: String
    @State private var choice: Int64
    @FocusState private var focused: Bool

    init(browser: Browser, draft: SpaceDraft) {
        self.browser = browser
        self.draft = draft
        _choice = State(initialValue: Int64(browser.inheritedContainer))
        _name = State(initialValue: draft.space?.name ?? "")
        _icon = State(initialValue: draft.space?.icon ?? "")
    }

    var body: some View {
        NavigationStack {
            Form {
                TextField("Name", text: $name).focused($focused)
                TextField("Icon (emoji or letters)", text: $icon)
                if draft.space == nil {
                    Section {
                        Picker("Container for New Tabs", selection: $choice) {
                            Text("Default").tag(Int64(0))
                            Text("New Separate Container").tag(Int64(-1))
                            ForEach(browser.core.containers, id: \.identifier) { owner in
                                Text(owner.name).tag(Int64(owner.container))
                            }
                        }
                    } footer: {
                        Text("Containers separate website data and sign-ins. To separate browsing history too, use Settings → Containers.")
                    }
                    if let tab = draft.moving {
                        Section("Move Tab") {
                            Text(tab.label).lineLimit(2)
                            Text("The current page keeps its container, sign-in and browsing history.").foregroundStyle(.secondary)
                        }
                    }
                }
            }
            .formStyle(.grouped)
            .navigationTitle(draft.space == nil ? "New Space" : "Edit Space")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { browser.spaceEditor = nil }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(draft.space == nil ? "Create" : "Save") {
                        browser.spaceEditor = nil
                        if let space = draft.space {
                            if browser.core.editSpace(space.identifier, name: name, icon: icon) { browser.spacesChanged() }
                        } else {
                            browser.addSpace(name, separate: choice == -1, icon: icon, moving: draft.moving,
                                             using: UInt32(exactly: choice))
                        }
                    }
                    .disabled(name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
                        || draft.moving.map { !browser.canMoveToSpace($0) } == true)
                }
            }
            .onAppear { focused = true }
        }
        #if os(macOS)
        .frame(width: 440, height: draft.moving == nil ? 310 : 420)
        #endif
    }
}

private struct SpaceActions: View {
    @ObservedObject var browser: Browser
    let space: SummitSpace
    var body: some View {
        let spaces = browser.core.spaces
        Button("Edit Name and Icon…", systemImage: "pencil") { browser.editSpace(SpaceDraft(space: space)) }
        Button("Theme…", systemImage: "paintpalette") { browser.editSpace(SpaceDraft(space: space, theme: true)) }
        Menu("Color") {
            ForEach(["grey", "blue", "red", "yellow", "green", "pink", "purple", "cyan", "orange", ""], id: \.self) { color in
                Button(color.isEmpty ? "None" : color.capitalized, systemImage: color == space.color ? "checkmark" : "circle") {
                    if browser.core.changeSpaceColor(space.identifier, color: color) { browser.spacesChanged() }
                }
            }
        }
        if !browser.core.containers.isEmpty {
            Menu("Container for New Tabs", systemImage: "shippingbox") {
                Button("Default", systemImage: space.container == 0 ? "checkmark" : "globe") {
                    if browser.core.useContainer(0, space: space.identifier) { browser.spacesChanged() }
                }
                ForEach(browser.core.containers, id: \.identifier) { owner in
                    Button(owner.name, systemImage: space.container == owner.container ? "checkmark" : "shippingbox") {
                        if browser.core.useContainer(owner.container, space: space.identifier) { browser.spacesChanged() }
                    }
                }
            }
        }
        Button("Move Space Earlier", systemImage: "arrow.backward") {
            if browser.core.moveSpace(space.identifier, earlier: true) { browser.spacesChanged() }
        }.disabled(space.identifier == spaces.first?.identifier)
        Button("Move Space Later", systemImage: "arrow.forward") {
            if browser.core.moveSpace(space.identifier, earlier: false) { browser.spacesChanged() }
        }.disabled(space.identifier == spaces.last?.identifier)
        if spaces.count > 1 {
            Button("Delete Space…", role: .destructive) {
                browser.panel = nil
                if browser.ownsSeparateHistory(space) {
                    browser.notice = "To delete this space, first merge or delete its history in Settings → Containers."
                } else {
                    browser.removingSpace = space
                }
            }
        }
    }
}

struct MoveToSpace: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    var body: some View {
        if browser.canMoveToSpace(tab) {
            Menu("Move Tab to Space", systemImage: "square.stack.3d.up") {
                SpaceDestinations(browser: browser, tab: tab)
            }
        }
    }
}

private struct SpaceDestinations: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    var body: some View {
        let favorite = !tab.pinID.isEmpty && browser.core.pins.contains { $0.page.pinID == tab.pinID && $0.favorite }
        ForEach(browser.core.spaces.filter { favorite || $0.identifier != tab.space }, id: \.identifier) { space in
            Button("\(space.mark)  \(space.name)") { browser.move(tab, toSpace: space.identifier) }
        }
        Divider()
        Button("New Space…", systemImage: "plus") {
            if browser.canMoveToSpace(tab) { browser.editSpace(SpaceDraft(moving: tab)) }
        }
    }
}

struct SpacePanel: View {
    @ObservedObject var browser: Browser
    var body: some View {
        List {
            ForEach(browser.core.spaces, id: \.identifier) { space in
                HStack {
                    Button { browser.showSpace(space) } label: {
                        HStack {
                            Text(space.mark).frame(width: 34, height: 32).background(space.tint.opacity(0.18), in: Circle())
                            Text(space.name).lineLimit(1)
                            if space.container != 0 { Image(systemName: "shippingbox").help(browser.containerName(space.container)).accessibilityLabel(browser.containerName(space.container)) }
                            if browser.active.space == space.identifier { Image(systemName: "checkmark") }
                            Spacer()
                        }.contentShape(Rectangle())
                    }
                    Menu { SpaceActions(browser: browser, space: space) } label: {
                        Image(systemName: "ellipsis.circle")
                    }.accessibilityLabel("Options for \(space.name)")
                }.buttonStyle(.borderless)
            }
            Button("New Space…", systemImage: "plus") { browser.editSpace(SpaceDraft()) }
        }
    }
}

struct SpaceMenuItems: View {
    @ObservedObject var browser: Browser
    var body: some View {
        let spaces = browser.core.spaces
        ForEach(spaces, id: \.identifier) { space in
            Button("\(space.mark)  \(space.name)", systemImage: space.identifier == browser.active.space ? "checkmark" : "circle") {
                browser.showSpace(space)
            }
        }
        Divider()
        #if os(macOS)
        Button("Next Space") { browser.cycleSpace(previous: false) }
            .keyboardShortcut(.rightArrow, modifiers: [.command, .option]).disabled(spaces.count < 2)
        Button("Previous Space") { browser.cycleSpace(previous: true) }
            .keyboardShortcut(.leftArrow, modifiers: [.command, .option]).disabled(spaces.count < 2)
        #endif
        Button("New Space…") { browser.editSpace(SpaceDraft()) }
        Menu("Current Space") { SpaceActions(browser: browser, space: browser.activeSpace) }
        if !browser.active.hidden {
            Button("Copy Links of This Space") { browser.copySpaceLinks() }
            Button("Export Spaces…") { browser.exportSpaces() }
        }
    }
}

struct SpaceFoot: View {
    @ObservedObject var browser: Browser
    let collapsed: Bool
    var body: some View {
        if collapsed {
            Menu { SpaceMenuItems(browser: browser) } label: {
                mark(browser.activeSpace)
            }.menuIndicator(.hidden).accessibilityLabel("Spaces, \(browser.activeSpace.name)")
        } else {
            HStack(spacing: 4) {
                ScrollViewReader { proxy in
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 4) {
                            ForEach(browser.core.spaces, id: \.identifier) { space in
                                Button { browser.showSpace(space) } label: { mark(space) }
                                    .help(space.name).accessibilityLabel(space.name)
                                    .accessibilityAddTraits(browser.active.space == space.identifier ? .isSelected : [])
                                    .contextMenu { SpaceActions(browser: browser, space: space) }
                                    .id(space.identifier)
                            }
                        }
                    }
                    .onAppear { proxy.scrollTo(browser.active.space) }
                    .onChange(of: browser.active.space) { _, id in proxy.scrollTo(id) }
                }
                Button { browser.editSpace(SpaceDraft()) } label: {
                    Image(systemName: "plus").frame(width: 28, height: 30)
                }.help("New Space").accessibilityLabel("New Space")
            }.buttonStyle(.plain).frame(height: 32)
        }
    }

    private func mark(_ space: SummitSpace) -> some View {
        let selected = space.identifier == browser.active.space
        return Text(space.mark).font(.callout.weight(selected ? .bold : .regular))
            .lineLimit(1).minimumScaleFactor(0.65).frame(width: 30, height: 30)
            .background(space.tint.opacity(selected ? 0.27 : 0.08), in: Circle())
            .overlay { if selected { Circle().stroke(space.tint, lineWidth: 1.5).padding(1) } }
    }
}

#if os(macOS)
// Listen over the vertical tab list only. The marks in the footer and the
// web view both have their own horizontal scrolling behavior.
struct SpaceScroll: NSViewRepresentable {
    let browser: Browser

    final class Coordinator {
        var monitor: Any?
        deinit { if let monitor { NSEvent.removeMonitor(monitor) } }
    }
    func makeCoordinator() -> Coordinator { Coordinator() }
    func makeNSView(context: Context) -> NSView {
        let host = NSView()
        let swipe = SummitSpaceSwipe()
        context.coordinator.monitor = NSEvent.addLocalMonitorForEvents(matching: .scrollWheel) {
            [weak browser, weak host] event in
            guard let browser, let host, let window = host.window, event.window === window, window.isKeyWindow,
                  window.attachedSheet == nil, browser.panel == nil,
                  host.visibleRect.contains(host.convert(event.locationInWindow, from: nil)),
                  event.modifierFlags.intersection([.command, .control, .option, .shift]).isEmpty else {
                swipe.end()
                return event
            }
            // Momentum must not count as another swipe after finger lift.
            guard event.momentumPhase.isEmpty else { return event }
            if event.phase.contains(.began) { swipe.end() }
            if event.phase.contains(.cancelled) || event.phase.contains(.ended) {
                swipe.end()
                return event
            }
            let direction = swipe.move(x: -event.scrollingDeltaX, y: event.scrollingDeltaY,
                                       precise: event.hasPreciseScrollingDeltas, milliseconds: Int64(event.timestamp * 1000))
            if direction != 0 { browser.cycleSpace(previous: direction < 0) }
            let horizontal = abs(event.scrollingDeltaX) > abs(event.scrollingDeltaY)
            return (event.hasPreciseScrollingDeltas ? swipe.sideways : horizontal) ? nil : event
        }
        return host
    }
    func updateNSView(_ view: NSView, context: Context) {}
}
#endif

import SwiftUI
#if os(macOS)
import WebKit

// A window owns its previews. Keep images in memory by document, so follow-up
// navigations, closing a tab or clearing history cannot reuse a previous image.
@MainActor
final class TabCards: ObservableObject {
    private enum Preview: Equatable {
        case tab(Int64)
        case group(Int64)
    }
    @Published private var preview: Preview?
    var detail: Int64? {
        if case .tab(let number) = preview { return number }
        return nil
    }
    var group: Int64? {
        if case .group(let number) = preview { return number }
        return nil
    }
    @Published private(set) var switcher = false
    private(set) var recent: [Int64] = []
    private var pendingDetail: Task<Void, Never>?
    private var pendingSwitcher: Task<Void, Never>?
    private var pictures: [UUID: (NSImage, Int)] = [:]
    private var age: [UUID] = []
    private var generation = 0
    @Published private(set) var locked = false

    func selected(_ tab: Tab) {
        recent.removeAll { $0 == tab.number }
        recent.insert(tab.number, at: 0)
    }

    func memoryText(_ tab: Tab) async -> String? {
        guard !tab.hidden, let web = tab.existingView else { return nil }
        let pid = web.summitProcessID()
        guard pid > 0 else { return nil }
        let bytes = await Task.detached(priority: .utility) { SummitCore.footprint(pid) }.value
        guard bytes > 0, !Task.isCancelled, web === tab.existingView, pid == web.summitProcessID() else { return nil }
        let count = BrowserProfile.shared.browsers.flatMap(\.tabs).filter {
            !$0.hidden && $0.existingView?.summitProcessID() == pid
        }.count
        let size = ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .memory)
        return count > 1 ? "\(size) shared by \(count) tabs" : "\(size) web process"
    }

    func order(_ browser: Browser) -> [Tab] {
        let visible = browser.listedTabs.filter { $0.hidden == browser.active.hidden }
        guard let i = visible.firstIndex(of: browser.active) else { return [] }
        if browser.core.recentTabOrder {
            var available = Dictionary(uniqueKeysWithValues: visible.map { ($0.number, $0) })
            let used = recent.compactMap { available.removeValue(forKey: $0) }
            return used + visible.filter { available[$0.number] != nil }
        }
        return Array(visible[i...] + visible[..<i])
    }

    func step(_ browser: Browser, reverse: Bool) {
        let pages = order(browser)
        guard pages.count > 1 else { return }
        dismissDetail()
        browser.layout.stepCycle(pages.numbers, reverse: reverse)
        if switcher { objectWillChange.send() }
        else if pendingSwitcher == nil && browser.core.switcherCards {
            pendingSwitcher = Task { [weak self] in
                try? await Task.sleep(for: .milliseconds(180))
                if !Task.isCancelled { self?.switcher = true }
            }
        }
    }

    func finish(_ browser: Browser, commit: Bool) {
        pendingSwitcher?.cancel()
        pendingSwitcher = nil
        if switcher { switcher = false }
        if !commit { browser.layout.cancelCycle(); return }
        let number = browser.layout.finishCycle(order(browser).numbers)
        if let tab = browser.tabByID(number) { browser.select(tab) }
    }

    func dismissDetail() {
        pendingDetail?.cancel()
        pendingDetail = nil
        if locked { locked = false }
        if preview != nil { preview = nil }
    }

    func show(_ tab: Tab) {
        guard let browser = tab.browser, browser.active.hidden == tab.hidden else { return }
        dismissDetail()
        locked = true
        preview = .tab(tab.number)
    }

    func hover(_ tab: Tab, inside: Bool) {
        guard !locked, let browser = tab.browser, browser.core.hoverCards, browser.layout.cycleCurrent == 0,
              browser.active.hidden == tab.hidden, browser.panel == nil else { return }
        hover(.tab(tab.number), in: browser, inside: inside)
    }

    func showGroup(_ number: Int64, in browser: Browser) {
        guard !browser.groupPages(number).isEmpty else { return }
        pendingDetail?.cancel()
        locked = true
        preview = .group(number)
    }

    func hoverGroup(_ number: Int64, in browser: Browser, inside: Bool) {
        guard !locked else { return }
        hover(.group(number), in: browser, inside: inside)
    }

    private func hover(_ target: Preview, in browser: Browser, inside: Bool) {
        pendingDetail?.cancel()
        pendingDetail = Task { [weak self, weak browser] in
            let delay = inside ? (self?.preview == nil ? 450 : 0) : 200
            try? await Task.sleep(for: .milliseconds(delay))
            guard !Task.isCancelled, let self, let browser, !locked else { return }
            if !inside {
                if preview == target { dismissDetail() }
                return
            }
            guard browser.panel == nil, browser.layout.cycleCurrent == 0 else { return }
            switch target {
            case .tab(let id):
                guard browser.tabByID(id)?.hidden == browser.active.hidden else { return }
            case .group(let id):
                guard browser.nativeWindow?.isKeyWindow == true, NSEvent.pressedMouseButtons == 0,
                      !browser.groupPages(id).isEmpty else { return }
            }
            if preview != target { preview = target }
        }
    }

    func left(_ tab: Tab) {
        guard !tab.hidden else { return }
        let stamp = generation, document = tab.document
        Task { [weak self, weak tab] in
            try? await Task.sleep(for: .milliseconds(700))
            guard let self, let tab, stamp == generation, tab.document == document else { return }
            await capture(tab)
        }
    }

    func forget(_ tab: Tab) {
        recent.removeAll { $0 == tab.number }
        if detail == tab.number { dismissDetail() }
        drop(tab.document)
    }

    func clear(_ browser: Browser) {
        generation += 1
        dismissDetail()
        finish(browser, commit: false)
        age.removeAll()
        pictures.removeAll()
        recent = browser.active.map { [$0.number] } ?? []
        objectWillChange.send()
    }

    func drop(_ document: UUID) {
        age.removeAll { $0 == document }
        pictures[document] = nil
    }

    private func eligible(_ tab: Tab) -> Bool {
        guard let browser = tab.browser, !tab.hidden, !browser.active.hidden,
              tab !== browser.active, !browser.paneTabs.contains(tab), browser.tabs.contains(tab),
              !tab.loading, tab.failure == nil, tab.page != nil,
              !SummitCore.isSyncAuthorization(tab.address), let web = tab.existingView,
              !web.isLoading, web.bounds.width > 0, web.bounds.height > 0,
              web.cameraCaptureState == .none, web.microphoneCaptureState == .none else { return false }
        return browser.core.hoverCards || browser.core.switcherCards
    }

    func picture(_ tab: Tab) -> NSImage? { eligible(tab) ? pictures[tab.document]?.0 : nil }

    func capture(_ tab: Tab) async {
        guard eligible(tab), let web = tab.existingView, pictures[tab.document] == nil else { return }
        let document = tab.document, stamp = generation
        let config = WKSnapshotConfiguration()
        let scale = NSScreen.main?.backingScaleFactor ?? 2
        config.snapshotWidth = NSNumber(value: Double(288 / scale))
        config.afterScreenUpdates = false
        guard let image = try? await web.takeSnapshot(configuration: config),
              !Task.isCancelled, stamp == generation, document == tab.document,
              eligible(tab), web === tab.existingView, pictures[document] == nil,
              let rep = image.representations.first else { return }
        let budget = 8 * 1024 * 1024
        let cost = rep.pixelsWide * rep.pixelsHigh * 4
        guard cost > 0, cost <= budget else { return }
        while let oldest = age.first, pictures.values.reduce(cost, { $0 + $1.1 }) > budget { drop(oldest) }
        age.append(document)
        pictures[document] = (image, cost)
        if detail != nil || switcher { objectWillChange.send() }
    }
}

// Handle only events in this browser window. Control release commits the
// current choice. Losing focus or Escape leaves the original page active.
private struct TabKeys: NSViewRepresentable {
    let browser: Browser
    final class Coordinator {
        var monitor: Any?
        deinit { if let monitor { NSEvent.removeMonitor(monitor) } }
    }
    func makeCoordinator() -> Coordinator { Coordinator() }
    func makeNSView(context: Context) -> NSView {
        let host = NSView()
        context.coordinator.monitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown, .flagsChanged]) {
            [weak browser, weak host] event in
            guard let browser, let window = host?.window, window.isKeyWindow, window.attachedSheet == nil,
                  browser.panel == nil else { return event }
            let cards = browser.cards
            if event.type == .flagsChanged {
                if !event.modifierFlags.contains(.control) && browser.layout.cycleCurrent != 0 {
                    cards.finish(browser, commit: true)
                }
                return event
            }
            if event.keyCode == 53 && (browser.layout.cycleCurrent != 0 || cards.detail != nil || cards.group != nil) {
                cards.dismissDetail()
                cards.finish(browser, commit: false)
                return nil
            }
            if event.keyCode == 48 && event.modifierFlags.contains(.control)
                && event.modifierFlags.intersection([.command, .option]).isEmpty {
                cards.step(browser, reverse: event.modifierFlags.contains(.shift))
                return nil
            }
            return event
        }
        return host
    }
    func updateNSView(_ host: NSView, context: Context) {}
}

struct CardBounds: PreferenceKey {
    static var defaultValue: [Int64: Anchor<CGRect>] { [:] }
    static func reduce(value: inout [Int64: Anchor<CGRect>], nextValue: () -> [Int64: Anchor<CGRect>]) {
        value.merge(nextValue()) { _, newer in newer }
    }
}

private struct CardPage: View {
    @ObservedObject var cards: TabCards
    @ObservedObject var tab: Tab
    var body: some View {
        VStack(alignment: .leading, spacing: 5) {
            Group {
                if let picture = cards.picture(tab) {
                    Image(nsImage: picture).resizable().scaledToFill()
                } else {
                    Image(systemName: tab.hidden ? "theatermasks" : tab.unloaded ? "moon" : "globe")
                        .font(.largeTitle).foregroundStyle(.secondary)
                }
            }
            .frame(maxWidth: .infinity).frame(height: 94).clipped()
            .background(.quaternary, in: RoundedRectangle(cornerRadius: 8))
            Text(tab.label).fontWeight(.medium).lineLimit(1)
            Text(tab.hidden ? "Private Tab" : tab.unloaded ? "Unloaded" : URL(string: tab.address)?.host ?? "New Tab")
                .font(.caption).foregroundStyle(.secondary).lineLimit(1)
        }
        .task(id: tab.document) { await cards.capture(tab) }
    }
}

private struct DetailsCard: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    @State private var memory: String?
    @FocusState private var focused: Bool
    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            CardPage(cards: browser.cards, tab: tab)
            if !tab.hidden && !tab.address.isEmpty && !SummitCore.isSyncAuthorization(tab.address) {
                Text(browser.core.display(tab.address)).lineLimit(2).font(.caption).textSelection(.enabled)
            }
            if let memory {
                Label(memory, systemImage: "memorychip").font(.caption).foregroundStyle(.secondary)
            }
            if let web = tab.existingView, web.cameraCaptureState != .none || web.microphoneCaptureState != .none
                || web.summitDisplayCapture() != 0 || web.summitSystemAudioCapture() != 0 {
                Label("Capturing", systemImage: "record.circle").foregroundStyle(.red)
            }
            HStack {
                if !tab.hidden, tab.page != nil, !SummitCore.isSyncAuthorization(tab.address) {
                    Button(tab.pinID.isEmpty ? "Pin Tab" : "Unpin") {
                        browser.cards.dismissDetail()
                        if tab.pinID.isEmpty { browser.pin(tab, favorite: false) }
                        else { browser.pinChanged(browser.core.unpin(tab.pinID)) }
                    }
                }
                Button(tab.sound.muted ? "Unmute Tab" : "Mute Tab") { tab.setTabMuted(!tab.sound.muted) }
                Spacer()
                Button("Dismiss", systemImage: "xmark") { browser.cards.dismissDetail() }
                    .labelStyle(.iconOnly).focused($focused)
                    .onAppear { if browser.cards.locked { focused = true } }
            }
        }
        .task(id: tab.document) { memory = await browser.cards.memoryText(tab) }
        .padding(14).frame(width: 274)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 14))
        .shadow(color: .black.opacity(0.2), radius: 12, y: 4)
        .onHover { browser.cards.hover(tab, inside: $0) }
    }
}

struct CardOverlay: View {
    @ObservedObject var browser: Browser
    @ObservedObject var cards: TabCards
    let bounds: [Int64: Anchor<CGRect>]
    var body: some View {
        GeometryReader { box in
            if cards.switcher {
                let selected = browser.layout.cycleCurrent
                ZStack {
                    Color.black.opacity(0.17).onTapGesture { cards.finish(browser, commit: false) }
                    ScrollViewReader { proxy in
                        ScrollView {
                            LazyVGrid(columns: [GridItem(.adaptive(minimum: 164, maximum: 220))], spacing: 10) {
                                ForEach(browser.layout.cycleOrder, id: \.self) { number in
                                    if let tab = browser.tabByID(number.int64Value) {
                                        Button {
                                            cards.finish(browser, commit: false)
                                            browser.select(tab)
                                        } label: {
                                            CardPage(cards: cards, tab: tab).padding(10)
                                                .background(tab.number == selected ? Color.accentColor.opacity(0.23) : .clear,
                                                            in: RoundedRectangle(cornerRadius: 10))
                                        }.buttonStyle(.plain).id(tab.number)
                                    }
                                }
                            }.padding()
                        }.onAppear { proxy.scrollTo(selected) }
                        .onChange(of: selected) { _, id in proxy.scrollTo(id) }
                    }
                    .frame(maxWidth: min(940, box.size.width - 80), maxHeight: min(520, box.size.height - 80))
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 17))
                }
            } else if let id = cards.group,
                      let group = browser.layout.groups(browser.visibleTabs.numbers).first(where: { $0.number == id }) {
                let anchor = bounds[id].map { box[$0] }
                let width = min(312, box.size.width)
                let height = min(84 + 28 * CGFloat(min(group.count, 12)), box.size.height)
                let x = anchor.map { browser.verticalTabs ? $0.maxX + width / 2 : $0.midX } ?? box.size.width / 2
                let y = anchor.map { browser.verticalTabs ? $0.minY + height / 2 : $0.maxY + height / 2 } ?? box.size.height / 2
                if cards.locked {
                    Color.clear.contentShape(Rectangle()).onTapGesture { cards.dismissDetail() }
                }
                GroupPanel(browser: browser, group: group, locked: cards.locked).id(id)
                    .frame(width: width, height: height)
                    .position(x: max(width / 2, min(box.size.width - width / 2, x)),
                              y: max(height / 2, min(box.size.height - height / 2, y)))
            } else if let id = cards.detail, let tab = browser.tabByID(id), tab.hidden == browser.active.hidden {
                let anchor = bounds[id].map { box[$0] }
                let vertical = browser.verticalTabs
                let x = anchor.map { vertical ? $0.maxX + 147 : $0.midX } ?? box.size.width / 2
                let y = anchor.map { vertical ? $0.midY : $0.maxY + 142 } ?? box.size.height / 2
                DetailsCard(browser: browser, tab: tab).id(id)
                    .position(x: max(150, min(box.size.width - 150, x)), y: max(145, min(box.size.height - 145, y)))
            }
        }
        .background(TabKeys(browser: browser).frame(width: 0, height: 0))
        .onChange(of: browser.panel) { _, panel in
            if panel != nil { cards.dismissDetail() }
        }
        .onReceive(NotificationCenter.default.publisher(for: NSWindow.didResignKeyNotification)) { _ in
            cards.dismissDetail()
            cards.finish(browser, commit: false)
        }
    }
}
#endif

extension View {
    @ViewBuilder func tabDetails(_ tab: Tab, in browser: Browser) -> some View {
        #if os(macOS)
        self.anchorPreference(key: CardBounds.self, value: .bounds) { [tab.number: $0] }
            .onHover { browser.cards.hover(tab, inside: $0) }
        #else
        self
        #endif
    }
}

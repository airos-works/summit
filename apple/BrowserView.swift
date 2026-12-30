import SwiftUI
import ImageIO
import UniformTypeIdentifiers
import WebKit

#if os(macOS)
private struct WebSurface: NSViewRepresentable {
    let web: WKWebView
    func makeNSView(context: Context) -> WKWebView { web }
    func updateNSView(_ view: WKWebView, context: Context) {}
}
#else
private struct WebSurface: UIViewRepresentable {
    let web: WKWebView
    func makeUIView(context: Context) -> WKWebView { web }
    func updateUIView(_ view: WKWebView, context: Context) {}
}
#endif

struct BrowserView: View {
    @ObservedObject var browser: Browser
    @Environment(\.scenePhase) private var phase
    var body: some View {
        Chrome(browser: browser, tab: browser.active)
            .id(browser.active.id)
            .sheet(item: $browser.panel) { panel in
                LibraryPanel(browser: browser, tab: browser.active, panel: panel)
            }
            .sheet(item: $browser.extensionPopup) { popup in
                NavigationStack {
                    WebSurface(web: popup.web)
                        .navigationTitle(popup.name)
                        .toolbar {
                            ToolbarItem(placement: .confirmationAction) {
                                Button("Done") { browser.extensionPopup = nil }
                            }
                        }
                }
                #if os(macOS)
                .frame(minWidth: 380, idealWidth: 460, minHeight: 440, idealHeight: 580)
                #else
                .presentationDetents([.medium, .large])
                #endif
            }
            .alert("Summit", isPresented: Binding(get: { browser.notice != nil },
                                                 set: { if !$0 { browser.notice = nil } })) {
                Button("OK") { browser.notice = nil }
            } message: { Text(browser.notice ?? "") }
            .onOpenURL { url in
                if url.isWeb { browser.newTab().load(URLRequest(url: url)) }
            }
            .overlay {
                if phase != .active && browser.active.hidden {
                    ZStack {
                        Color.indigo.ignoresSafeArea()
                        Label("Private Browsing", systemImage: "lock.fill").foregroundStyle(.white)
                    }
                }
            }
    }
}

private struct Chrome: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    @State private var text = ""
    @State private var findText = ""
    @State private var reply = ""
    @State private var offline: OfflinePage?
    @State private var savingOffline = false
    @FocusState private var editing: Bool
    @FocusState private var finding: Bool
    @Environment(\.horizontalSizeClass) private var sizeClass
    private var compact: Bool { sizeClass == .compact }
    private var core: SummitCore { browser.core }

    var body: some View {
        VStack(spacing: 0) {
            #if os(macOS)
            if !compact { strip }
            #endif
            HStack(spacing: 10) {
                if !compact { controls }
                addressBar
                if !compact {
                    #if os(iOS)
                    share
                    #endif
                    more
                }
            }
            .padding(.horizontal, 12).padding(.vertical, 7)
            .background(tab.hidden ? Color.indigo.opacity(0.16) : .clear)
            if let prompt = tab.fieldPrompt { FieldBar(browser: browser, prompt: prompt) }
            if tab.loading { ProgressView(value: tab.progress).progressViewStyle(.linear) }
            else { Divider() }
            #if os(iOS)
            if !compact { strip }
            #else
            if browser.finding { findBar }
            #endif
            ZStack(alignment: .top) {
                HStack(spacing: 0) {
                    content.frame(maxWidth: .infinity, maxHeight: .infinity)
                    if !compact, let other = browser.tile {
                        Divider()
                        Tile(browser: browser, item: other)
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                    }
                }
                if editing { suggestions }
            }
            #if os(iOS)
            if browser.finding { findBar }
            #endif
            if compact {
                Divider()
                HStack(spacing: 0) { controls; Spacer(minLength: 0); more }
                    .padding(.horizontal, 10).frame(minHeight: 48)
            }
        }
        .buttonStyle(.borderless)
        .tint(tab.hidden ? .indigo : .accentColor)
        .modifier(UnloadConfirmation(browser: browser, inTabs: false))
        .sheet(item: $offline) { OfflineReader(browser: browser, copy: $0) }
        .onAppear { editing = browser.focusAddress }
        .onChange(of: browser.focusAddress) { _, value in editing = value }
        .onChange(of: editing) { _, value in
            browser.focusAddress = value
            if value { text = core.display(tab.address) }
        }
        .onChange(of: browser.finding) { _, value in finding = value }
        .onChange(of: tab.dialog?.id) { _, _ in reply = tab.dialog?.prompt ?? "" }
        .alert(tab.dialog?.host ?? "", isPresented: Binding(get: { tab.dialog != nil }, set: { _ in }),
               presenting: tab.dialog) { dialog in
            if dialog.prompt != nil { TextField("Response", text: $reply) }
            if dialog.cancellable {
                Button("Cancel", role: .cancel) { tab.dialog = nil; dialog.answer(nil) }
            }
            Button("OK") { tab.dialog = nil; dialog.answer(reply) }
        } message: { dialog in Text(dialog.text) }
    }

    private var strip: some View {
        ScrollViewReader { proxy in
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 4) {
                    Button(browser.activeSpace.name, systemImage: "square.stack.3d.up") { browser.panel = .spaces }
                    ForEach(browser.visibleTabs) { item in
                        TabChip(browser: browser, item: item, selected: item === tab).id(item.id)
                    }
                    tool("New Tab", "plus") { browser.newTab(hidden: tab.hidden) }
                }.padding(.horizontal, 8).padding(.top, 5)
            }
            .background(.quaternary.opacity(0.55))
            .onAppear { proxy.scrollTo(tab.id) }
        }
    }

    private func tool(_ name: String, _ symbol: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol).frame(minWidth: compact ? 44 : 24, minHeight: compact ? 44 : 28)
                .contentShape(Rectangle())
        }.accessibilityLabel(name).help(name)
    }

    #if os(iOS)
    @ViewBuilder private var share: some View {
        if let page = tab.page, let url = URL(string: core.share(page.address, privateMode: tab.hidden)) {
            ShareLink(item: url) {
                Image(systemName: "square.and.arrow.up").frame(width: 44, height: 44)
                    .contentShape(Rectangle())
            }.accessibilityLabel("Share")
        } else {
            tool("New Tab", "plus") { browser.newTab(hidden: tab.hidden) }
        }
    }
    #endif

    @ViewBuilder private func historyMenu(_ back: Bool) -> some View {
        if let web = tab.existingView {
            let pages = back ? Array(web.backForwardList.backList.reversed()) : web.backForwardList.forwardList
            ForEach(pages, id: \.self) { page in
                Button(page.title ?? core.display(page.url.absoluteString)) { web.go(to: page) }
            }
        }
    }

    @ViewBuilder private var controls: some View {
        tool("Back", "chevron.left") { tab.view.goBack() }.disabled(!tab.back).contextMenu { historyMenu(true) }
        if compact { Spacer(minLength: 0) }
        tool("Forward", "chevron.right") { tab.view.goForward() }.disabled(!tab.forward).contextMenu { historyMenu(false) }
        if compact { Spacer(minLength: 0) }
        #if os(iOS)
        if compact {
            share
            Spacer(minLength: 0)
            tool("Bookmarks", "book") { browser.panel = .bookmarks }
            Spacer(minLength: 0)
        }
        #else
        tool("New Tab", "plus") { browser.newTab(hidden: tab.hidden) }
        #endif
        tool("Tabs (\(browser.visibleTabs.count))", "square.on.square") { browser.panel = .tabs }
    }

    private var addressBar: some View {
        HStack(spacing: 6) {
            if tab.container != 0 {
                Image(systemName: "shippingbox.fill").foregroundStyle(.blue).accessibilityLabel("Isolated container")
            }
            Image(systemName: tab.hidden ? "theatermasks.fill" : (tab.address.hasPrefix("https:") ? "lock" : "globe"))
                .foregroundStyle(.secondary)
            TextField(tab.hidden ? "Private search or address" : "Search or enter address",
                      text: Binding(get: { editing ? text : core.display(tab.address) }, set: { text = $0 }))
                .textFieldStyle(.plain).focused($editing)
                .autocorrectionDisabled()
                #if os(iOS)
                .keyboardType(.webSearch).textInputAutocapitalization(.never).submitLabel(.go)
                #endif
                .onSubmit { editing = false; tab.open(text) }
            if editing {
                Button("Cancel") { editing = false }
            } else if let page = tab.page {
                tool("Bookmark", core.bookmarked(page.address) ? "star.fill" : "star") { browser.bookmark(page) }
                tool(tab.loading ? "Stop" : "Reload", tab.loading ? "xmark" : "arrow.clockwise") { tab.reload() }
            }
        }
        .padding(.horizontal, 10).frame(minHeight: compact ? 44 : 34)
        .background(.quaternary, in: RoundedRectangle(cornerRadius: 11))
        .overlay(RoundedRectangle(cornerRadius: 11).stroke(editing ? Color.accentColor : .clear, lineWidth: 2))
    }

    private var suggestions: some View {
        VStack(alignment: .leading, spacing: 0) {
            ForEach(core.suggest(text, privateMode: tab.hidden), id: \.address) { match in
                Button { editing = false; tab.open(match.address) } label: {
                    PageRow(page: match).padding(10).frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())
                }
                Divider()
            }
        }
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
        .shadow(color: .black.opacity(0.14), radius: 10, y: 5).padding(.horizontal)
    }

    private var findBar: some View {
        HStack {
            TextField("Find on page", text: $findText).focused($finding)
                .onSubmit { tab.find(findText, backwards: false) }
            tool("Previous", "chevron.up") { tab.find(findText, backwards: true) }
            tool("Next", "chevron.down") { tab.find(findText, backwards: false) }
            Button("Done") { browser.finding = false; tab.find("", backwards: false) }
        }.padding(8)
    }

    private var more: some View {
        Menu {
            Button("New Tab", systemImage: "plus") { browser.newTab() }
            Button("New Private Tab", systemImage: "theatermasks") { browser.newTab(hidden: true) }
            Button("Reopen Closed Tab", systemImage: "arrow.uturn.backward") { browser.reopen() }
            Divider()
            if let page = tab.page {
                #if os(macOS)
                if let url = URL(string: core.share(page.address, privateMode: tab.hidden)) {
                    ShareLink(item: url)
                }
                #else
                Button("Copy Address", systemImage: "doc.on.doc") {
                    UIPasteboard.general.string = core.share(page.address, privateMode: tab.hidden)
                }
                #endif
                if !tab.hidden && !core.syncDevices().isEmpty && !SummitCore.isSyncAuthorization(page.address) {
                    Menu("Send to Device", systemImage: "paperplane") {
                        ForEach(core.syncDevices(), id: \.identifier) { device in
                            Button(device.name) { browser.send(page, to: device) }
                        }
                    }
                }
                if !SummitCore.isSyncAuthorization(page.address) {
                    Button("Add to Reading List", systemImage: "eyeglasses") {
                        if core.readLater(page) == nil { browser.notice = "Could not add this page to the Reading List." }
                        browser.objectWillChange.send()
                    }
                    if !tab.hidden {
                        Button(savingOffline ? "Saving Offline Copy…" : "Save for Offline Reading", systemImage: "arrow.down.circle") {
                            savingOffline = true
                            Task {
                                let saved = await tab.saveOffline()
                                savingOffline = false
                                if browser.active === tab {
                                    browser.notice = saved ? "Saved an offline copy in the Reading List." : "Could not save an offline copy of this page."
                                }
                            }
                        }.disabled(savingOffline || tab.loading || tab.failure != nil || tab.existingView == nil)
                    }
                }
                Button(tab.reader ? "Show Original" : "Show Reader", systemImage: "doc.plaintext") {
                    Task { await tab.toggleReader() }
                }
                Button("Find on Page", systemImage: "magnifyingglass") { browser.finding = true }
                let site = core.ruleSite(page.address)
                if !tab.hidden && !site.isEmpty && core.blockTrackers {
                    let paused = core.blockingOff(page.address)
                    Button(paused ? "Block Trackers on \(site)" : "Allow Trackers on \(site)") {
                        core.setBlockingOff(!paused, address: page.address)
                        tab.view.reload()
                    }
                }
                let destinations = core.spaces.filter { $0.container != 0 }
                if !tab.hidden && !site.isEmpty && !destinations.isEmpty {
                    Menu("Always Open \(site) In") {
                        ForEach(destinations, id: \.identifier) { space in
                            Button(space.name) {
                                if core.assignSite(page.address, container: space.container), space.container != tab.container {
                                    tab.open(page.address)
                                }
                            }
                        }
                        Button("Remove Site Rule") { _ = core.assignSite(page.address, container: 0) }
                    }
                }
                Menu("Zoom \(Int(tab.zoom * 100))%") {
                    Button("Zoom In") { tab.adjustZoom(1) }
                    Button("Zoom Out") { tab.adjustZoom(-1) }
                    Button("Actual Size") { tab.adjustZoom(0) }
                }
                #if os(iOS)
                Button(tab.desktop ? "Use Default Website" : "Request Desktop Website") {
                    tab.desktop.toggle()
                    tab.view.reload()
                }
                #else
                Button("Print…", systemImage: "printer") { printPage(tab.view) }
                #endif
                Divider()
            }
            if #available(macOS 15.4, iOS 18.4, *), !tab.hidden {
                ExtensionActions(extensions: browser.extensions, tab: tab)
            }
            ForEach(Panel.allCases.filter { $0 != .tabs && (!tab.hidden || ($0 != .sync && $0 != .savedDetails)) }) { panel in
                Button(panel.rawValue, systemImage: panel.icon) { browser.panel = panel }
            }
            Divider()
            Button("Close Tab", systemImage: "xmark", role: .destructive) { browser.close(tab) }
        } label: {
            Image(systemName: "ellipsis.circle").frame(minWidth: compact ? 44 : 32, minHeight: compact ? 44 : 32)
        }.menuStyle(.borderlessButton).fixedSize().accessibilityLabel("More")
    }

    @ViewBuilder private var content: some View {
        if tab.pendingLoad != nil {
            ProgressView(browser.blockerStatus)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        } else if let failure = tab.failure {
            ContentUnavailableView {
                Label("Page couldn’t open", systemImage: "wifi.exclamationmark")
            } description: { Text(failure) } actions: {
                Button("Try Again") { tab.reload() }
                if let file = core.offlineFile(tab.address) {
                    Button("Read Offline") { offline = OfflinePage(file: file, address: tab.address) }
                }
            }
        } else if !tab.address.isEmpty || tab.existingView != nil {
            WebSurface(web: tab.view)
        } else {
            StartPage(browser: browser, tab: tab)
        }
    }
}

private struct Tile: View {
    @ObservedObject var browser: Browser
    @ObservedObject var item: Tab
    var body: some View {
        VStack(spacing: 0) {
            HStack {
                Button("Focus", systemImage: "arrow.left.arrow.right") { browser.select(item) }
                Text(browser.core.display(item.address)).lineLimit(1).truncationMode(.tail)
                Spacer()
                Button("End Split", systemImage: "rectangle") { browser.tile = nil }
            }.padding(8)
            Divider()
            if let failure = item.failure {
                Text(failure)
                Button("Reload") { item.reload() }
                Spacer()
            } else {
                WebSurface(web: item.view).id(item.id)
            }
        }
    }
}

private struct UnloadConfirmation: ViewModifier {
    @ObservedObject var browser: Browser
    let inTabs: Bool
    func body(content: Content) -> some View {
        content.confirmationDialog("Unload this tab?", isPresented: Binding(
            get: { browser.unloading != nil && (browser.panel == .tabs) == inTabs },
            set: { if !$0 { browser.unloading = nil } }), presenting: browser.unloading) { item in
            Button("Unload", role: .destructive) { browser.unload(item) }
        } message: { item in
            Text("Selecting “" + item.label + "” will reload the page. Unsaved changes, media playback and back history will be lost.")
        }
    }
}

private struct TabActions: View {
    @ObservedObject var browser: Browser
    @ObservedObject var item: Tab

    var body: some View {
        if let page = item.page, !SummitCore.isSyncAuthorization(page.address) {
            if !item.hidden {
                if item.pinID.isEmpty {
                    Button("Pin in This Space", systemImage: "pin") { browser.pin(item, favorite: false) }
                    Button("Add to Favorites", systemImage: "star") { browser.pin(item, favorite: true) }
                } else {
                    Button("Unpin", systemImage: "pin.slash") { browser.pinChanged(browser.core.unpin(item.pinID)) }
                }
            }
            Button("Duplicate Tab", systemImage: "plus.square.on.square") {
                browser.newTab(hidden: item.hidden, source: item).open(page.address)
            }
        }
        if browser.canUnload(item) {
            Button("Unload Tab…", systemImage: "moon") { browser.unloading = item }
        }
        Button("Close Tab", systemImage: "xmark", role: .destructive) { browser.close(item) }
    }
}

private struct TabChip: View {
    @ObservedObject var browser: Browser
    @ObservedObject var item: Tab
    let selected: Bool
    var body: some View {
        HStack(spacing: 6) {
            Button { browser.select(item) } label: {
                Label(item.label, systemImage: item.unloaded ? "moon" : item.hidden ? "theatermasks.fill" : item.pinID.isEmpty ? "globe" : "pin.fill")
                    .lineLimit(1).frame(width: 145, alignment: .leading).contentShape(Rectangle())
            }
            Button { browser.close(item) } label: { Image(systemName: "xmark").frame(width: 24, height: 24) }
                .accessibilityLabel("Close \(item.label)")
        }
        .contextMenu { TabActions(browser: browser, item: item) }
        .foregroundStyle(selected ? .primary : .secondary)
        .padding(.horizontal, 8).padding(.vertical, 4)
        .background(selected ? Color.accentColor.opacity(0.13) : .clear, in: RoundedRectangle(cornerRadius: 9))
    }
}

private struct PageRow: View {
    let page: SummitPage
    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(page.title.isEmpty ? page.address : page.title).lineLimit(1).foregroundStyle(.primary)
            Text(page.address).font(.caption).lineLimit(1).foregroundStyle(.secondary)
        }
    }
}

private struct StartPage: View {
    #if os(iOS)
    @ScaledMetric(relativeTo: .title2) private var shortcutSize = 24.0
    #endif

    // The same PNG is a file resource on all Apple targets. SwiftUI's
    // named image lookup can miss it when resolving an asset catalog.
    static let artwork: CGImage? = {
        guard let url = Bundle.main.url(forResource: "launcher", withExtension: "png"),
              let source = CGImageSourceCreateWithURL(url as CFURL, nil) else { return nil }
        return CGImageSourceCreateThumbnailAtIndex(source, 0, [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceThumbnailMaxPixelSize: 320
        ] as CFDictionary)
    }()

    private var logo: Image {
        if let image = Self.artwork { return Image(decorative: image, scale: 3) }
        return Image(systemName: "mountain.2.fill")
    }

    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    var body: some View {
        ScrollView {
            VStack(spacing: 20) {
                logo.resizable().scaledToFit().frame(width: 100, height: 100)
                Text(tab.hidden ? "Private Browsing" : "Summit").font(.largeTitle.bold())
                if tab.hidden {
                    Text("Private tabs share temporary website data until the last private tab closes. Bookmarks and downloaded files stay on this device.")
                        .foregroundStyle(.secondary).multilineTextAlignment(.center)
                }
                Button { browser.focusAddress = true } label: {
                    Label("Search or enter address", systemImage: "magnifyingglass")
                        .frame(maxWidth: .infinity, alignment: .leading).padding()
                        .background(.thinMaterial, in: Capsule())
                }
                #if os(iOS)
                // Equal columns and a shared symbol box keep the wide glasses
                // centered with the star and clock, even when captions wrap.
                HStack(alignment: .top, spacing: 8) {
                    ForEach([Panel.bookmarks, .reading, .history]) { panel in
                        Button { browser.panel = panel } label: {
                            VStack(spacing: 6) {
                                Image(systemName: panel.icon)
                                    .resizable().scaledToFit()
                                    .frame(width: shortcutSize * 1.4, height: shortcutSize)
                                    .accessibilityHidden(true)
                                Text(panel.rawValue).font(.caption)
                                    .multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true)
                            }
                            .frame(maxWidth: .infinity, minHeight: 44, alignment: .top)
                            .contentShape(Rectangle())
                        }
                    }
                }.frame(maxWidth: 332)
                #else
                HStack(spacing: 24) {
                    ForEach([Panel.bookmarks, .reading, .history]) { panel in
                        Button { browser.panel = panel } label: {
                            VStack(spacing: 6) {
                                Image(systemName: panel.icon).font(.title2)
                                Text(panel.rawValue).font(.caption)
                            }
                        }
                    }
                }
                #endif
                if !tab.hidden {
                    ForEach(browser.core.frequent, id: \.address) { site in
                        Button { tab.open(site.address) } label: {
                            PageRow(page: site).frame(maxWidth: .infinity, alignment: .leading)
                        }
                    }
                }
            }.frame(maxWidth: 520).padding(24).padding(.top, 36)
                .frame(maxWidth: .infinity)
        }.background(LinearGradient(colors: [.accentColor.opacity(0.10), .clear], startPoint: .top, endPoint: .bottom))
    }
}

private struct LibraryPanel: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    let panel: Panel
    @State private var query = ""
    @State private var clearing = false
    @State private var clearingDownloads = false
    @State private var offline: OfflinePage?
    @State private var onlyUnread = false
    @Environment(\.horizontalSizeClass) private var sizeClass
    @State private var importing = false
    @State private var exporting = false
    @State private var result = ""
    private var core: SummitCore { browser.core }
    private var pages: [SummitPage] {
        switch panel {
        case .bookmarks: core.bookmarks
        case .history: core.history
        case .reading: core.reading
        default: []
        }
    }

    var body: some View {
        NavigationStack {
            Group {
                switch panel {
                case .extensions:
                    if #available(macOS 15.4, iOS 18.4, *) {
                        ExtensionPanel(extensions: browser.extensions, page: browser.active.hidden ? "" : browser.active.address)
                    } else {
                        Text("Extensions require macOS 15.4 or iOS 18.4 or later.")
                    }
                case .spaces: SpacePanel(browser: browser)
                case .tabs: tabs.modifier(UnloadConfirmation(browser: browser, inTabs: true))
                case .sync: SyncSettings(browser: browser)
                case .savedDetails: SavedDetailsPanel(browser: browser)
                case .settings: settings
                case .downloads: downloads
                case .media:
                    Form {
                        Text(tab.metrics).textSelection(.enabled)
                        Text("These checks report the current page’s capabilities. Playback also depends on the service, license and connected displays.")
                            .foregroundStyle(.secondary)
                    }.formStyle(.grouped).task { await tab.inspectMedia() }
                default: saved
                }
            }
            .navigationTitle(panel.rawValue)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { browser.panel = nil } } }
            .confirmationDialog("Clear browsing history and recently closed tabs?", isPresented: $clearing) {
                Button("Clear History", role: .destructive) { browser.clearHistory() }
            }
        }
        #if os(macOS)
        .frame(width: 540, height: 550)
        #endif
    }

    private var tabs: some View {
        List {
            Button("New Tab", systemImage: "plus") { browser.newTab() }
            Button("New Private Tab", systemImage: "theatermasks") { browser.newTab(hidden: true) }
            Button(browser.activeSpace.name, systemImage: "square.stack.3d.up") { browser.panel = .spaces }
            Menu(tab.hidden ? "Sort Private Tabs" : "Sort Regular Tabs") {
                Button("By Website") { browser.sortTabs(byTitle: false) }
                Button("By Title") { browser.sortTabs(byTitle: true) }
            }
            if !tab.hidden { PinList(browser: browser) }
            ForEach(browser.visibleTabs) { item in
                HStack {
                    Button { browser.select(item) } label: {
                        Label(item.label, systemImage: item.hidden ? "theatermasks" : item.pinID.isEmpty ? "globe" : "pin.fill").lineLimit(1)
                    }
                    Spacer()
                    if item.unloaded { Image(systemName: "moon").accessibilityLabel("Unloaded") }
                    if item === tab { Image(systemName: "checkmark") }
                    else if sizeClass != .compact && item.hidden == tab.hidden && item.page != nil {
                        Button("Split", systemImage: "rectangle.split.2x1") { browser.split(with: item) }
                    }
                    Menu { TabActions(browser: browser, item: item) } label: {
                        Image(systemName: "ellipsis.circle")
                    }.accessibilityLabel("Tab Actions")
                    Button("Close", systemImage: "xmark") { browser.close(item) }.labelStyle(.iconOnly)
                }.buttonStyle(.borderless)
            }
        }
    }

    private var saved: some View {
        List {
            if panel == .bookmarks {
                HStack {
                    Button("Import…", systemImage: "square.and.arrow.down") { importing = true }
                    Spacer()
                    Button("Export…", systemImage: "square.and.arrow.up") { exporting = true }
                }.buttonStyle(.borderless)
                if !result.isEmpty { Text(result).foregroundStyle(.secondary) }
            }
            if panel == .history {
                Button("Clear History…", role: .destructive) { clearing = true }
            }
            if panel == .reading {
                Toggle("Unread Only", isOn: $onlyUnread)
            }
            ForEach(pages.filter { (!onlyUnread || core.unread($0.address))
                        && (query.isEmpty || ($0.title + " " + $0.address).localizedCaseInsensitiveContains(query)) },
                    id: \.address) { page in
                HStack {
                    if panel == .reading && core.unread(page.address) {
                        Circle().fill(Color.accentColor).frame(width: 7, height: 7).accessibilityLabel("Unread")
                    }
                    Button { tab.open(page.address) } label: { PageRow(page: page) }
                    Spacer()
                    if panel == .reading {
                        let file = core.offlineFile(page.address)
                        if let file {
                            Button("Read Offline", systemImage: "arrow.down.circle.fill") {
                                offline = OfflinePage(file: file, address: page.address)
                            }.labelStyle(.iconOnly)
                        }
                        Menu {
                            let unread = core.unread(page.address)
                            Button(unread ? "Mark as Read" : "Mark as Unread") {
                                core.markReading(page.address, read: unread)
                                browser.objectWillChange.send()
                            }
                            if file != nil {
                                Button("Remove Offline Copy", role: .destructive) {
                                    core.removeCopy(page.address)
                                    browser.objectWillChange.send()
                                }
                            }
                        } label: { Image(systemName: "ellipsis.circle") }.accessibilityLabel("Reading Options")
                    }
                    if panel != .history {
                        Button("Remove", systemImage: "trash", role: .destructive) {
                            if panel == .reading { core.removeReading(page.address); browser.objectWillChange.send() }
                            else { browser.bookmark(page) }
                        }.labelStyle(.iconOnly)
                    }
                }.buttonStyle(.borderless)
            }
            if pages.isEmpty { Text("Nothing saved yet").foregroundStyle(.secondary) }
        }.searchable(text: $query)
        .sheet(item: $offline) { OfflineReader(browser: browser, copy: $0) }
        .fileImporter(isPresented: $importing, allowedContentTypes: [.html, .json]) { selection in
            do {
                let url = try selection.get()
                let scoped = url.startAccessingSecurityScopedResource()
                defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                result = core.importBookmarks(url)
                browser.objectWillChange.send()
            } catch { result = error.localizedDescription }
        }
        .fileExporter(isPresented: $exporting, document: exporting ? BookmarkFile(data: core.exportBookmarks()) : nil,
                      contentType: .html, defaultFilename: "Summit Bookmarks") { export in
            if case .failure(let error) = export { result = error.localizedDescription }
        }
    }

    private var downloads: some View {
        List {
            ForEach(browser.visibleTransfers, id: \.self) { transfer in
                HStack {
                    VStack(alignment: .leading) {
                        Text(browser.transfers[transfer]?.lastPathComponent ?? "Downloading")
                        ProgressView(transfer.progress)
                    }
                    if transfer.webView != nil {
                        Button("Pause") { browser.pause(transfer) }
                    }
                    Button("Cancel") { browser.cancel(transfer) }
                }.buttonStyle(.borderless)
            }
            ForEach(browser.visiblePaused) { item in
                HStack {
                    Text(item.destination.lastPathComponent)
                    Spacer()
                    Button("Resume") { browser.resume(item) }
                    Button("Discard") { browser.paused.removeAll { $0.id == item.id } }
                }.buttonStyle(.borderless)
            }
            if !browser.downloads.isEmpty {
                Button("Clear Download History…", role: .destructive) { clearingDownloads = true }
                    .confirmationDialog("Clear this list and keep the downloaded files?", isPresented: $clearingDownloads) {
                        Button("Clear Download History", role: .destructive) { browser.clearDownloads() }
                    }
            }
            ForEach(browser.downloads, id: \.self) { file in
                HStack {
                    Text(file.lastPathComponent)
                    Spacer()
                    #if os(macOS)
                    Button("Show in Finder") { NSWorkspace.shared.activateFileViewerSelecting([file]) }
                    #else
                    ShareLink(item: file)
                    #endif
                }
            }
        }.overlay {
            if browser.visibleTransfers.isEmpty && browser.downloads.isEmpty && browser.visiblePaused.isEmpty {
                ContentUnavailableView("No downloads", systemImage: panel.icon)
            }
        }
    }

    private func preference<T>(_ path: ReferenceWritableKeyPath<SummitCore, T>) -> Binding<T> {
        Binding(get: { core[keyPath: path] }, set: { value in
            core[keyPath: path] = value
            browser.objectWillChange.send()
            browser.updateRules()
            browser.save()
        })
    }

    private func captureChoice(_ kind: String, origin: String) -> Binding<Int> {
        Binding(get: {
            guard let answer = core.answer(kind, origin: origin, privateMode: false) else { return 0 }
            return answer.boolValue ? 1 : -1
        }, set: { choice in
            core.remember(kind, origin: origin, answer: choice == 0 ? nil : NSNumber(value: choice > 0))
            browser.objectWillChange.send()
        })
    }

    @State private var clearData = false
    private var settings: some View {
        Form {
            Section("Saved details and sync") {
                if tab.hidden {
                    Text("Use a regular tab to manage saved details and sync.").foregroundStyle(.secondary)
                } else {
                    Button("Saved Details", systemImage: "key") { browser.panel = .savedDetails }
                    Button("Sync and Tabs from Other Devices", systemImage: "arrow.triangle.2.circlepath") {
                        browser.panel = .sync
                    }
                }
            }
            Section("Browsing") {
                Picker("Search engine", selection: preference(\.searchEngine)) {
                    ForEach(core.engines.keys.sorted(), id: \.self) { id in Text(core.engines[id]!).tag(id) }
                }
                Picker("Private search", selection: preference(\.privateEngine)) {
                    Text("Same as regular tabs").tag("")
                    ForEach(core.engines.keys.sorted(), id: \.self) { id in Text(core.engines[id]!).tag(id) }
                }
                Toggle("Restore tabs at launch", isOn: preference(\.restoreSession))
                Toggle("Allow audible autoplay in new tabs", isOn: preference(\.allowAutoplay))
            }
            let origin = SummitCore.permissionOrigin(tab.address)
            if !tab.hidden && origin.hasPrefix("https://") {
                Section("Permissions for \(origin)") {
                    ForEach(["camera", "microphone"], id: \.self) { kind in
                        Picker(kind.capitalized, selection: captureChoice(kind, origin: origin)) {
                            Text("Ask").tag(0)
                            Text("Block").tag(-1)
                            Text("Allow").tag(1)
                        }
                    }
                    Text("Applies to future requests. Private tabs always ask before granting access.")
                        .font(.caption).foregroundStyle(.secondary)
                }
            }
            Section("Privacy") {
                Toggle("Block trackers in regular tabs", isOn: preference(\.blockTrackers))
                Text("Private tabs always use the blocking lists.").font(.caption).foregroundStyle(.secondary)
                if browser.canUpdateFilters {
                    Toggle("Keep filter lists updated", isOn: $browser.updatesFilters)
                    if browser.updatesFilters {
                        TimelineView(.periodic(from: .now, by: 3)) { _ in
                            Text(SummitFilters.status()).font(.caption).foregroundStyle(.secondary)
                        }
                        NavigationLink("Filter Subscriptions and Personal Rules") { FilterSubscriptions(browser: browser) }
                        Button("Update Lists Now") { SummitFilters.update() }
                    }
                }
                if core.blockTrackers { Text(browser.blockerStatus).font(.caption).foregroundStyle(.secondary) }
                Toggle("Remove tracking parameters", isOn: preference(\.removeTracking))
                Toggle("Skip tracking redirects", isOn: preference(\.skipRedirects))
                Toggle("HTTPS-Only", isOn: preference(\.httpsOnly))
                Button("Clear History…", role: .destructive) { clearing = true }
                Button("Clear Website Data…", role: .destructive) { clearData = true }
                    .confirmationDialog("Clear cookies, cache and local site data? This signs you out of websites.",
                                        isPresented: $clearData) {
                        Button("Clear Website Data", role: .destructive) { Task { await browser.clearSiteData() } }
                    }
            }
        }.formStyle(.grouped)
    }
}

#if os(macOS)
@MainActor
private func printPage(_ view: WKWebView) {
    let operation = view.printOperation(with: NSPrintInfo.shared)
    operation.showsPrintPanel = true
    operation.run()
}
#endif

struct BrowserCommands: Commands {
    @FocusedObject private var browser: Browser?
    @Environment(\.openWindow) private var openWindow
    var body: some Commands {
        CommandGroup(replacing: .newItem) {
            #if os(macOS)
            Button("New Window") { openWindow(id: "browser") }.keyboardShortcut("n")
            #endif
            Button("New Tab") { browser?.newTab() }.keyboardShortcut("t")
            Button("New Private Tab") { browser?.newTab(hidden: true) }.keyboardShortcut("n", modifiers: [.command, .shift])
            Button("Reopen Closed Tab") { browser?.reopen() }.keyboardShortcut("t", modifiers: [.command, .shift])
            Button("Close Tab") { if let browser { browser.close(browser.active) } }.keyboardShortcut("w")
        }
        #if os(macOS)
        CommandGroup(replacing: .appSettings) {
            Button("Settings…") { browser?.panel = .settings }.keyboardShortcut(",")
        }
        CommandGroup(replacing: .printItem) {
            Button("Print…") { if let browser { printPage(browser.active.view) } }.keyboardShortcut("p")
        }
        #endif
        CommandMenu("Navigate") {
            Button("Open Location") { browser?.focusAddress = true }.keyboardShortcut("l")
            Button("Back") { browser?.active.view.goBack() }.keyboardShortcut("[")
            Button("Forward") { browser?.active.view.goForward() }.keyboardShortcut("]")
            Button("Reload") { browser?.active.reload() }.keyboardShortcut("r")
            Button("Find on Page") { browser?.finding = true }.keyboardShortcut("f")
            Button("Next Tab") { browser?.cycle(1) }.keyboardShortcut("]", modifiers: [.command, .shift])
            Button("Previous Tab") { browser?.cycle(-1) }.keyboardShortcut("[", modifiers: [.command, .shift])
            Button("Toggle Bookmark") {
                if let page = browser?.active.page { browser?.bookmark(page) }
            }.keyboardShortcut("d")
            Button("Zoom In") { browser?.active.adjustZoom(1) }.keyboardShortcut("=")
            Button("Zoom Out") { browser?.active.adjustZoom(-1) }.keyboardShortcut("-")
            Button("Actual Size") { browser?.active.adjustZoom(0) }.keyboardShortcut("0")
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

private struct SpacePanel: View {
    @ObservedObject var browser: Browser
    @State private var name = ""
    @State private var separate = false
    @State private var editing: String?
    @State private var removing: SummitSpace?

    var body: some View {
        Form {
            Section("Spaces") {
                ForEach(browser.core.spaces, id: \.identifier) { space in
                    HStack {
                        Button { browser.showSpace(space) } label: {
                            Label(space.name, systemImage: space.container == 0 ? "square.stack.3d.up" : "shippingbox")
                        }
                        if browser.active.space == space.identifier { Image(systemName: "checkmark") }
                        Spacer()
                        if !space.identifier.isEmpty {
                            Button("Rename") { editing = space.identifier; name = space.name }
                            if browser.core.spaces.count > 1 {
                                Button("Delete", role: .destructive) { removing = space }
                            }
                        }
                    }.buttonStyle(.borderless)
                }
            }
            Section(editing == nil ? "New Space" : "Rename Space") {
                TextField("Name", text: $name)
                if editing == nil {
                    Toggle("Open new tabs in a separate container", isOn: $separate)
                    Text("A container separates website data and sign-ins. History and bookmarks are shared.")
                        .font(.caption).foregroundStyle(.secondary)
                }
                Button(editing == nil ? "Create" : "Save") {
                    if let editing {
                        if browser.core.renameSpace(editing, name: name) { browser.objectWillChange.send() }
                        self.editing = nil
                        name = ""
                    } else {
                        browser.addSpace(name, separate: separate)
                    }
                }.disabled(name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                if editing != nil { Button("Cancel") { editing = nil; name = "" } }
            }
        }.formStyle(.grouped)
        .confirmationDialog("Delete this space?", isPresented: Binding(
            get: { removing != nil }, set: { if !$0 { removing = nil } }
        ), presenting: removing) { space in
            Button("Delete Space", role: .destructive) {
                browser.deleteSpace(space)
                editing = nil
                name = ""
            }
        } message: { _ in
            Text("Its tabs move to the first remaining space and keep their containers. Website data stays until cleared in Settings.")
        }
    }
}

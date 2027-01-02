import SwiftUI
import ImageIO
import UniformTypeIdentifiers
import WebKit

#if os(macOS)
private struct WebSurface: NSViewRepresentable {
    let web: WKWebView
    var pane: Tab?
    var container: NSView?
    final class Coordinator {
        var monitor: Any?
        deinit { if let monitor { NSEvent.removeMonitor(monitor) } }
    }
    func makeCoordinator() -> Coordinator {
        let coordinator = Coordinator()
        if let pane {
            coordinator.monitor = NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDown, .rightMouseDown]) {
                [weak web, weak pane] event in
                if let web, let pane, let browser = pane.browser, let window = web.window,
                   event.window === window, browser.active !== pane,
                   web.visibleRect.contains(web.convert(event.locationInWindow, from: nil)) {
                    browser.select(pane)
                }
                return event
            }
        }
        return coordinator
    }
    func makeNSView(context: Context) -> WebHost { WebHost() }
    func updateNSView(_ host: WebHost, context: Context) { host.page = container ?? web }
}
#else
private struct WebSurface: UIViewRepresentable {
    let web: WKWebView
    var pane: Tab?
    func makeUIView(context: Context) -> WebHost { WebHost() }
    func updateUIView(_ host: WebHost, context: Context) { host.page = web }
}
#endif

// SwiftUI also makes temporary views to measure layouts. Only a host
// actually in the window may move a live page out of its current pane.
#if os(macOS)
private typealias PlatformHost = NSView
#else
private typealias PlatformHost = UIView
#endif
private final class WebHost: PlatformHost {
    var page: PlatformHost? {
        didSet {
            if oldValue !== page, oldValue?.superview === self { oldValue?.removeFromSuperview() }
            attach()
        }
    }
    #if os(macOS)
    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        attach()
    }
    #else
    override func didMoveToWindow() {
        super.didMoveToWindow()
        attach()
    }
    #endif
    private func attach() {
        guard window != nil, let web = page, web.superview !== self else { return }
        web.removeFromSuperview()
        #if os(macOS)
        web.autoresizingMask = [.width, .height]
        #else
        web.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        #endif
        web.frame = bounds
        addSubview(web)
    }
}

struct BrowserView: View {
    @ObservedObject var browser: Browser
    @Environment(\.scenePhase) private var phase
    var body: some View {
        Chrome(browser: browser, tab: browser.active)
            #if os(iOS)
            // SwiftUI can keep the keyboard inset after UIKit has resigned
            // the address field. Lay out the page at its unobstructed size
            // throughout capture, without changing keyboard avoidance in forms.
            .ignoresSafeArea(browser.capturingFromAddress ? .keyboard : [], edges: .bottom)
            .modifier(PrintExport(browser: browser))
            #endif
            .overlay(alignment: .bottom) { CloseNotice(browser: browser) }
            .overlay(alignment: .bottom) { CaptureProgress(browser: browser) }
            .sheet(item: $browser.captured) { PicturePreview(picture: $0) }
            .confirmationDialog("Clear browsing history and recently closed tabs in all containers?",
                                isPresented: $browser.confirmHistoryClear, titleVisibility: .visible) {
                Button("Clear All History", role: .destructive) { browser.clearHistory() }
            }
            #if os(iOS)
            .alert(browser.capturePrompt?.message ?? "", isPresented: Binding(
                get: { browser.capturePrompt != nil }, set: { _ in }), presenting: browser.capturePrompt) { prompt in
                Button("Cancel", role: .cancel) { prompt.allowed = false }
                Button("Capture First Part") { prompt.allowed = true }
            }
            #else
            .overlay(alignment: .bottom) {
                if browser.undoableClose == nil, browser.captureMode == nil, browser.powerWarning != nil {
                    PowerNotice(browser: browser)
                }
            }
            .overlayPreferenceValue(CardBounds.self) { bounds in
                CardOverlay(browser: browser, cards: browser.cards, bounds: bounds)
            }
            .overlay(alignment: .top) {
                if let message = browser.backgroundMessage {
                    Text(message).lineLimit(1).padding(.horizontal, 14).padding(.vertical, 8)
                        .background(.regularMaterial, in: Capsule()).padding(.top, 12)
                        .allowsHitTesting(false)
                }
            }
            .sheet(item: $browser.editingPin) { PinForm(browser: browser, draft: $0) }
            #endif
            .modifier(BookmarkSheets(browser: browser))
            .alert(browser.resend?.question.title ?? "", isPresented: Binding(
                get: { browser.resend != nil }, set: { _ in }), presenting: browser.resend) { request in
                Button(request.question.cancel, role: .cancel) { request.answer(false) }
                    .keyboardShortcut(.defaultAction)
                Button(request.question.confirm, role: .destructive) { request.answer(true) }
            } message: { request in Text(request.question.message) }
            .modifier(SpaceDialogs(browser: browser))
            .modifier(PinFolderPrompt(browser: browser))
            .modifier(LiveFolderSheet(browser: browser))
            .sheet(item: $browser.feedSheet) { FeedReader(sheet: $0) }
            .sheet(item: $browser.tweakPanel) { PageTweaks(panel: $0) }
            .sheet(item: $browser.engineDraft) { EngineEditor(browser: browser, draft: $0) }
            .sheet(item: $browser.groupEditor) { GroupForm(browser: browser, edit: $0) }
            .confirmationDialog("Close all tabs in this group?", isPresented: Binding(
                get: { browser.closingGroup != nil }, set: { if !$0 { browser.closingGroup = nil } }),
                presenting: browser.closingGroup) { group in
                Button("Close \(group.count) Tabs", role: .destructive) {
                    browser.closeTogether(browser.groupMembers(group.number))
                }
            }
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
            .alert("Voice Unavailable", isPresented: Binding(get: { browser.missingVoice != nil },
                                                        set: { if !$0 { browser.missingVoice = nil } })) {
                Button("Read with Default Voice") { browser.speech?.useDefaultVoice() }
                Button("Cancel", role: .cancel) { browser.stopReading() }
            } message: {
                Text("No suitable voice is installed for \(browser.missingVoice ?? "this language"). You can add voices in Accessibility settings.")
            }
            .onOpenURL { browser.openExternal($0) }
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

private struct CopyLinkActions: View {
    @ObservedObject var browser: Browser
    var body: some View {
        Button("Copy Address") { browser.copyLink(.address) }
            .keyboardShortcut("c", modifiers: [.command, .shift])
        Button("Copy Clean Link") { browser.copyLink(.clean) }
            .keyboardShortcut("l", modifiers: [.command, .shift, .option])
        Button("Copy as Markdown") { browser.copyLink(.markdown) }
            .keyboardShortcut("c", modifiers: [.command, .shift, .option])
        Button("Copy Link with Highlight") { browser.copyLink(.highlight) }
            .disabled(browser.active.reader || browser.active.loading || browser.active.failure != nil)
    }
}

extension Browser {
    func addressCommands(_ text: String, for tab: Tab, compact: Bool) -> [SummitCommand] {
        guard !text.isEmpty, active === tab else { return [] }
        var available = ["new-tab", "new-private-window", "clear-history", "preferences", "close-tab",
                         "show-bookmarks", "show-history", "downloads", "show-reading-list", "media-controls"]
        if canShowLiveFolders { available.append("new-live-folder") }
        if tab.allowsFeeds { available.append("feeds") }
        #if os(macOS)
        available += ["new-small-window", "new-window", "task-manager", "focus-address", "scroll-top", "scroll-bottom"]
        if !smallWindow {
            available += ["vertical-tabs", "rename-tab", "tab-icon", "tidy-tabs", "compact-mode", "focus-mode", "bookmarks-bar"]
            if !peers(for: tab).isEmpty { available.append("merge-windows") }
        }
        #else
        available += ["rename-tab", "tab-icon", "tidy-tabs"]
        if UIDevice.current.userInterfaceIdiom == .pad && !compact {
            available.append("vertical-tabs")
            if verticalTabs { available.append("bookmarks-bar") }
        }
        #endif
        if showsSpaces && core.spaces.count > 1 { available += ["next-space", "previous-space"] }
        if let page = tab.page, !SummitCore.isSyncAuthorization(page.address) {
            available += ["reload", "reader", "find", "zoom-in", "zoom-out", "actual-size", "share",
                          "duplicate-tab", "add-reading-list", "copy-address", "copy-clean-link", "copy-markdown"]
            if !core.bookmarked(page.address) { available.append("bookmark") }
            if !tab.reader && !tab.loading && tab.failure == nil { available.append("copy-highlight-link") }
            if tab.tweak != nil { available.append("page-tweaks") }
            if EngineSource(tab) != nil { available.append("add-search-engine") }
            if tab.canExport {
                available.append("save-pdf")
                if speech == nil { available.append("start-speaking") }
                if captureMode == nil { available += ["capture-visible", "capture-page"] }
            }
            #if os(macOS)
            if !smallWindow { available.append("small-window") }
            if !tab.hidden && !tab.sound.site.isEmpty { available.append("mute-site") }
            if tab.existingView != nil && tab.failure == nil { available.append("picture-in-picture") }
            if !tab.loading && tab.failure == nil { available += ["find-selection", "jump-to-selection", "find-replace"] }
            if tab.canExport { available.append("save-page") }
            if tab.canEnterViewport || tab.viewport != nil { available.append("responsive-design") }
            if tab.canInspect {
                available.append("developer-tools")
                if tab.canExport { available.append("view-source") }
            }
            if tab.canExport && captureMode == nil { available.append("capture-area") }
            available += ["email-page", "print"]
            #else
            if tab.canExport && UIPrintInteractionController.isPrintingAvailable { available.append("print") }
            #endif
        }
        if tab.back { available.append("back") }
        if tab.forward { available.append("forward") }
        if matching(tab).count > 1 {
            available += ["next-tab", "previous-tab"]
            if !compact { available.append("split-view") }
        }
        if !compact && !paneTabs.isEmpty { available += ["next-pane", "previous-pane"] }
        if !layout.undoName.isEmpty { available.append("undo-tabs") }
        if !layout.redoName.isEmpty { available.append("redo-tabs") }
        if !tab.hidden {
            if #available(macOS 15.4, iOS 18.4, *) { available.append("extensions") }
            available.append("device-tabs")
            if canReopen { available.append("reopen-closed-tab") }
        }
        available += tabCommands(for: tab, compact: compact).keys
        return core.commands(text, available: available, page: tab.page != nil, privateMode: tab.hidden).filter {
            // Avoid scanning every page for duplicates on every keystroke.
            $0.identifier != "close-duplicate-tabs" || !batchTargets(.duplicates, at: tab).isEmpty
        }
    }
}

#if os(iOS)
private struct SharedAddress: Identifiable, UIViewControllerRepresentable {
    let id = UUID()
    let url: URL
    func makeUIViewController(context: Context) -> UIActivityViewController {
        UIActivityViewController(activityItems: [url], applicationActivities: nil)
    }
    func updateUIViewController(_ controller: UIActivityViewController, context: Context) {}
}
#endif

private struct Chrome: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    @State private var text = ""
    @State private var reply = ""
    @State private var offline: OfflinePage?
    @State private var savingOffline = false
    @FocusState private var editing: Bool
    @State private var dismissedSuggestions = false
    @State private var site: SummitSiteSearch?
    #if os(macOS)
    @State private var pageFrame = CGRect.zero
    @FocusState private var finding: Bool
    #else
    @State private var sharedAddress: SharedAddress?
    @State private var availableWidth: CGFloat = 0
    private var showTabletSidebar: Bool {
        UIDevice.current.userInterfaceIdiom == .pad && !compact && browser.verticalTabs && availableWidth >= 600
    }
    #endif
    @Environment(\.horizontalSizeClass) private var sizeClass
    private var compact: Bool { sizeClass == .compact }
    private var core: SummitCore { browser.core }
    private var sidebarAddress: Bool {
        #if os(macOS)
        browser.addressOnSide
        #else
        false
        #endif
    }

    private var showTop: Bool {
        #if os(macOS)
        browser.showTop
        #else
        true
        #endif
    }

    @Environment(\.layoutDirection) private var direction
    @ViewBuilder private var sidebar: some View {
            #if os(macOS)
            if browser.showSide {
                VerticalTabs(browser: browser) {
                    if sidebarAddress {
                        HStack(spacing: 5) {
                            tool("Back", "chevron.left") { tab.backOrForward(false) }.disabled(!tab.back).contextMenu { historyMenu(true) }
                            tool("Forward", "chevron.right") { tab.backOrForward(true) }.disabled(!tab.forward).contextMenu { historyMenu(false) }
                            tool("Downloads", "arrow.down.circle") { browser.panel = .downloads }
                            Spacer(minLength: 0)
                            more
                        }
                        addressBar
                    }
                }.buttonStyle(.borderless)
            }
            #else
            if showTabletSidebar {
                VerticalTabs(browser: browser, maximum: min(480, availableWidth / 2 - 18)) { EmptyView() }
                    .buttonStyle(.borderless)
            }
            #endif
    }

    var body: some View {
        // Keep the page subtree in the same SwiftUI slot when moving the
        // sidebar. The profile stores a physical side, even in RTL locales.
        let trailing = browser.sidebarRight != (direction == .rightToLeft)
        HStack(spacing: 0) {
            if !trailing { sidebar }
            toolbarAndPages
            if trailing { sidebar }
        }
        #if os(macOS)
        .coordinateSpace(name: "browserChrome")
        .background {
            if browser.autoHide { ChromePointer(browser: browser, pageFrame: pageFrame) }
        }
        #else
        .onGeometryChange(for: CGFloat.self) { $0.size.width } action: { availableWidth = $0 }
        #endif
    }

    private var pageArea: some View {
        ZStack(alignment: .top) {
            if !compact && !browser.paneTabs.isEmpty {
                TileArea(browser: browser, offline: $offline)
            } else {
                PageContent(browser: browser, tab: tab, offline: $offline, tiled: false)
                    .id(tab.number)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .modifier(TileDrop(browser: browser, tab: tab))
            }
            if editing && !dismissedSuggestions { suggestions }
        }
        #if os(macOS)
        .onGeometryChange(for: CGRect.self) { proxy in
            proxy.frame(in: .named("browserChrome"))
        } action: { pageFrame = $0 }
        #endif
    }

    private var contents: some View {
        VStack(spacing: 0) {
            #if os(macOS)
            if browser.focusMode && !showTop { Color.secondary.opacity(0.35).frame(height: 3) }
            if showTop && !browser.smallWindow && !browser.verticalTabs { strip }
            #endif
            if showTop && !sidebarAddress {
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
            }
            #if os(macOS)
            if showTop && !browser.smallWindow && !browser.verticalTabs && browser.barVisible {
                BookmarkBar(browser: browser)
            }
            #endif
            if let prompt = tab.fieldPrompt { FieldBar(browser: browser, prompt: prompt) }
            if showTop {
                #if os(macOS)
                Divider()
                #else
                Divider().overlay(alignment: .bottom) {
                    if tab.loading {
                        ProgressView(value: tab.progress).progressViewStyle(.linear)
                            .fixedSize(horizontal: false, vertical: true).allowsHitTesting(false)
                    }
                }
                #endif
            }
            #if os(iOS)
            if !compact && !showTabletSidebar { strip }
            #else
            if let editor = browser.pageEditor { ReplaceBar(editor: editor) }
            else if browser.finding { findBar }
            if let viewport = tab.viewport, let web = tab.existingView {
                ResponsiveBar(tab: tab, viewport: viewport, web: web).id(tab.number)
            }
            #endif
            pageArea
            if compact {
                Divider()
                HStack(spacing: 0) { controls; Spacer(minLength: 0); more }
                    .padding(.horizontal, 10).frame(minHeight: 48)
            }
        }
    }

    private var toolbarAndPages: some View {
        contents
        .buttonStyle(.borderless)
        .tint(tab.hidden ? .indigo : .accentColor)
        .modifier(UnloadConfirmation(browser: browser, inTabs: false))
        .modifier(TabBatchConfirmation(browser: browser, inTabs: false))
        .sheet(item: $offline) { OfflineReader(browser: browser, copy: $0) }
        .onChange(of: tab.number) { _, _ in
            site = nil
            text = browser.focusAddress ? core.display(tab.address) : ""
            #if os(macOS)
            finding = false
            #endif
            reply = tab.dialog?.prompt ?? ""
        }
        #if os(iOS)
        .sheet(item: $sharedAddress) { $0 }
        .onChange(of: browser.focusAddress, initial: true) { _, value in editing = value }
        #else
        .onChange(of: browser.focusAddress) { _, value in if !value { editing = false } }
        #endif
        .onChange(of: editing) { _, value in
            #if os(macOS)
            browser.updateAddressFocus(value)
            #else
            browser.focusAddress = value
            #endif
            dismissedSuggestions = false
            site = nil
            if value { text = core.display(tab.address) }
        }
        #if os(macOS)
        .onChange(of: browser.finding) { _, value in finding = value }
        #endif
        .onChange(of: tab.dialog?.id) { _, _ in reply = tab.dialog?.prompt ?? "" }
        .alert(tab.dialog?.host ?? "", isPresented: Binding(get: { tab.dialog != nil }, set: { _ in }),
               presenting: tab.dialog) { dialog in
            if dialog.prompt != nil { TextField("Response", text: $reply) }
            if dialog.cancellable {
                Button("Cancel", role: .cancel) { tab.dialog = nil; dialog.answer(nil) }
            }
            Button(dialog.confirm) { tab.dialog = nil; dialog.answer(reply) }
        } message: { dialog in Text(dialog.text) }
    }

    private var strip: some View {
        ScrollViewReader { proxy in
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 4) {
                    if browser.showsSpaces { Button(browser.activeSpace.name, systemImage: "square.stack.3d.up") { browser.panel = .spaces } }
                    StripEntries(browser: browser, vertical: false)
                    tool("New Tab", "plus") { browser.newBlankTab(hidden: tab.hidden) }
                        .contextMenu { ContainerActions(browser: browser) }
                }.padding(.horizontal, 8).padding(.top, 5)
            }
            .background(.quaternary.opacity(0.55))
            .onAppear { proxy.scrollTo(tab.number) }
            .onChange(of: tab.number) { _, number in proxy.scrollTo(number) }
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
        if let page = tab.page, !SummitCore.isSyncAuthorization(page.address),
           let url = URL(string: core.share(page.address, privateMode: tab.hidden)) {
            ShareLink(item: url) {
                Image(systemName: "square.and.arrow.up").frame(width: 44, height: 44)
                    .contentShape(Rectangle())
            }.accessibilityLabel("Share")
        } else {
            tool("New Tab", "plus") { browser.newBlankTab(hidden: tab.hidden) }
                .contextMenu { ContainerActions(browser: browser) }
        }
    }
    #endif

    @ViewBuilder private func historyMenu(_ back: Bool) -> some View {
        if let web = tab.existingView {
            let pages = back ? Array(web.backForwardList.backList.reversed()) : web.backForwardList.forwardList
            ForEach(pages, id: \.self) { page in
                Button(page.title ?? core.display(page.url.absoluteString)) { tab.go(to: page) }
            }
        }
    }

    @ViewBuilder private var controls: some View {
        #if os(macOS)
        if !browser.smallWindow {
            tool(browser.verticalTabs ? "Use Horizontal Tabs" : "Use Vertical Tabs", "sidebar.leading") { browser.verticalTabs.toggle() }
        }
        #endif
        tool("Back", "chevron.left") { tab.backOrForward(false) }.disabled(!tab.back).contextMenu { historyMenu(true) }
        if compact { Spacer(minLength: 0) }
        tool("Forward", "chevron.right") { tab.backOrForward(true) }.disabled(!tab.forward).contextMenu { historyMenu(false) }
        if compact { Spacer(minLength: 0) }
        #if os(iOS)
        if compact {
            share
            Spacer(minLength: 0)
            tool("Bookmarks", "book") { browser.panel = .bookmarks }
            Spacer(minLength: 0)
        }
        #else
        if browser.smallWindow {
            tool("Open in Main Window", "arrow.up.forward.app") { browser.smallWindowCommand() }
            tool(browser.keptAbove ? "Stop Keeping Above Other Windows" : "Keep Above Other Windows",
                 browser.keptAbove ? "pin.fill" : "pin") { browser.keptAbove.toggle() }
        } else {
            tool("New Tab", "plus") { browser.newBlankTab(hidden: tab.hidden) }
                .contextMenu { ContainerActions(browser: browser) }
        }
        #endif
        if !browser.smallWindow {
            tool("Tabs (\(browser.visibleTabs.count))", "square.on.square") { browser.panel = .tabs }
        }
    }

    private var siteHint: SummitSiteSearch? {
        guard editing, site == nil, !text.isEmpty else { return nil }
        return core.siteSearch(text, privateMode: tab.hidden)
    }

    private func enterSite(_ match: SummitSiteSearch) {
        site = match
        text = ""
        dismissedSuggestions = false
    }

    private func leaveSite() {
        text = site?.typed ?? ""
        site = nil
    }

    private func submit() {
        if let site {
            let destination = site.destination(text)
            editing = false
            browser.submitAddress(destination)
        } else if let learned = addressCommands.first, learned.preferred {
            run(learned)
        } else {
            editing = false
            browser.submitAddress(text)
        }
    }

    private var addressBar: some View {
        HStack(spacing: 6) {
            if tab.container != 0 {
                let name = browser.containerName(tab.container)
                Image(systemName: tab.temporary ? "timer" : "shippingbox.fill")
                    .foregroundStyle(.blue).accessibilityLabel(name).help(name)
            }
            if editing, let site {
                Button(action: leaveSite) {
                    HStack(spacing: 3) {
                        Text(site.label).lineLimit(1).truncationMode(.middle)
                        Image(systemName: "xmark.circle.fill")
                    }
                    .font(.callout.weight(.medium))
                    .foregroundStyle(Color.primary)
                    .padding(.horizontal, 7).padding(.vertical, 4)
                    .background(.tint.opacity(0.16), in: Capsule())
                }
                    .frame(maxWidth: compact || sidebarAddress ? 106 : 180)
                    .fixedSize(horizontal: true, vertical: false)
                    .accessibilityLabel("Leave " + site.label)
            } else {
                Image(systemName: tab.hidden ? "theatermasks.fill" : (tab.address.hasPrefix("https:") ? "lock" : "globe"))
                    .foregroundStyle(.secondary)
            }
            TextField(site != nil ? "Search" : (tab.hidden ? "Private search or address" : "Search or enter address"),
                      text: Binding(get: { editing ? text : core.display(tab.address) }, set: { text = $0 }))
                .textFieldStyle(.plain).focused($editing)
                .autocorrectionDisabled()
                .onKeyPress(.tab, phases: .down) { key in
                    guard key.modifiers.isEmpty, let match = siteHint else { return .ignored }
                    enterSite(match)
                    return .handled
                }
                // AppKit sends DEL for Backspace. SwiftUI's .delete is BS.
                .onKeyPress(keys: [.delete, KeyEquivalent("\u{7f}")], phases: .down) { key in
                    guard key.modifiers.isEmpty, site != nil, text.isEmpty else { return .ignored }
                    leaveSite()
                    return .handled
                }
                #if os(iOS)
                .keyboardType(.webSearch).textInputAutocapitalization(.never).submitLabel(.go)
                #else
                // Open Location can create the field as well as focus it.
                // Let AppKit attach the new control before requesting focus.
                .task(id: browser.focusAddress) {
                    guard browser.focusAddress else { return }
                    await Task.yield()
                    if !Task.isCancelled && browser.focusAddress { editing = true }
                }
                .onChange(of: text) { dismissedSuggestions = false }
                .onExitCommand {
                    if site != nil { leaveSite() }
                    else if !dismissedSuggestions && !text.isEmpty { dismissedSuggestions = true }
                    else {
                        editing = false
                        browser.resetChrome()
                    }
                }
                #endif
                .onSubmit(submit)
            if editing {
                Button("Cancel") { editing = false }
            } else if let page = tab.page {
                if !SummitCore.isSyncAuthorization(page.address) {
                    #if os(macOS)
                    if !sidebarAddress && !browser.smallWindow, let value = tab.tweak {
                        tool("Page Tweaks", value.empty ? "paintbrush" : "paintbrush.fill") { browser.showTweaks() }
                    }
                    #endif
                    FeedButton(tab: tab)
                    BookmarkStar(browser: browser, page: page)
                }
                tool(tab.loading ? "Stop" : "Reload", tab.loading ? "xmark" : "arrow.clockwise") { tab.reload() }
            }
        }
        .padding(.horizontal, 10).frame(minHeight: compact ? 44 : 34)
        .background(.quaternary, in: RoundedRectangle(cornerRadius: 11))
        .overlay(RoundedRectangle(cornerRadius: 11).stroke(editing ? Color.accentColor : .clear, lineWidth: 2))
    }

    private var addressCommands: [SummitCommand] {
        site == nil ? browser.addressCommands(text, for: tab, compact: compact) : []
    }

    private func run(_ command: SummitCommand) {
        if let result = command.calculation {
            #if os(macOS)
            NSPasteboard.general.clearContents()
            NSPasteboard.general.setString(result, forType: .string)
            #else
            UIPasteboard.general.string = result
            #endif
            editing = false
            return
        }
        if let address = command.createAddress {
            editing = false
            browser.submitAddress(address)
            return
        }
        if !tab.hidden { core.pickCommand(command.identifier, typed: text) }
        if command.identifier == "focus-address" {
            text = core.display(tab.address)
            editing = true
            return
        }
        editing = false
        switch command.identifier {
        #if os(macOS)
        case "new-window", "new-private-window":
            browser.requestWindow?(WindowRequest(hidden: command.identifier == "new-private-window"))
        case "mute-site": tab.toggleSiteMute()
        case "picture-in-picture": tab.togglePicture()
        case "developer-tools": tab.inspect(.tools)
        case "responsive-design": tab.toggleViewport()
        case "view-source": tab.inspect(.source)
        case "task-manager": TaskManagerWindow.shared.show()
        case "new-small-window": browser.openSmallWindow()
        case "small-window": browser.smallWindowCommand()
        case "compact-mode": browser.compactMode.toggle()
        case "focus-mode": browser.focusMode.toggle()
        case "merge-windows": browser.mergeWindows()
        case "find-selection": browser.selectionCommand(jump: false)
        case "jump-to-selection": browser.selectionCommand(jump: true)
        case "find-replace": browser.beginReplacing()
        case "share", "email-page": tab.sharePage(email: command.identifier == "email-page")
        case "save-page": tab.savePage(as: .archive)
        case "save-pdf": tab.savePage(as: .pdf)
        case "capture-area": browser.capture(.area)
        case "print": printPage(tab.view)
        case "scroll-top": tab.view.scrollToBeginningOfDocument(nil)
        case "scroll-bottom": tab.view.scrollToEndOfDocument(nil)
        #else
        case "new-private-window": browser.newBlankTab(hidden: true)
        case "print", "save-pdf": MobilePrintJob.begin(tab, save: command.identifier == "save-pdf")
        case "share":
            if let page = tab.page, !SummitCore.isSyncAuthorization(page.address),
               let url = URL(string: core.share(page.address, privateMode: tab.hidden)) {
                sharedAddress = SharedAddress(url: url)
            }
        #endif
        case "next-space", "previous-space": browser.cycleSpace(previous: command.identifier == "previous-space")
        case "close-tab": browser.userClose(tab)
        case "clear-history": browser.confirmHistoryClear = true
        case "preferences": browser.panel = .settings
        case "bookmarks-bar": browser.barVisible.toggle()
        case "capture-visible": browser.capture(.visible, fromAddress: true)
        case "capture-page": browser.capture(.full, fromAddress: true)
        case "bookmark":
            if let page = tab.page, !core.bookmarked(page.address) { browser.bookmark(page) }
        case "add-reading-list":
            if let page = tab.page { browser.readLater(page) }
        case "copy-address": browser.copyLink(.address)
        case "copy-clean-link": browser.copyLink(.clean)
        case "copy-markdown": browser.copyLink(.markdown)
        case "copy-highlight-link": browser.copyLink(.highlight)
        case "back": tab.backOrForward(false)
        case "forward": tab.backOrForward(true)
        case "vertical-tabs": browser.verticalTabs.toggle()
        case "tidy-tabs": Task { await browser.tidy() }
        case "rename-tab", "tab-icon": browser.editGroup(GroupEditor(customizing: tab))
        case "split-view":
            let peers = browser.matching(tab)
            if !browser.paneTabs.isEmpty { browser.separate(tab, all: true) }
            else if let index = peers.firstIndex(of: tab), peers.count > 1 {
                browser.join(tab, to: peers[(index + peers.count - 1) % peers.count], focus: true)
            }
        case "next-pane", "previous-pane": browser.selectPane(previous: command.identifier == "previous-pane")
        case "next-tab", "previous-tab": browser.cycle(command.identifier == "next-tab" ? 1 : -1)
        case "undo-tabs", "redo-tabs": browser.restoreLayout(redo: command.identifier == "redo-tabs")
        case "new-live-folder": browser.editLiveFolder()
        case "new-tab": browser.newBlankTab(hidden: tab.hidden)
        case "duplicate-tab": browser.duplicate(tab)
        case "reopen-closed-tab": browser.reopen()
        case "reload": tab.reload()
        case "find": browser.startFind()
        case "page-tweaks": browser.showTweaks()
        case "add-search-engine": browser.addSearchEngine()
        case "start-speaking": browser.readAloud(tab)
        case "feeds": browser.showFeeds()
        case "reader": Task { await tab.toggleReader() }
        case "zoom-in": tab.adjustZoom(1)
        case "zoom-out": tab.adjustZoom(-1)
        case "actual-size": tab.adjustZoom(0)
        case "show-history": browser.panel = .history
        case "show-reading-list": browser.panel = .reading
        case "show-bookmarks": browser.panel = .bookmarks
        case "media-controls": browser.panel = .media
        case "downloads": browser.panel = .downloads
        case "extensions": browser.panel = .extensions
        case "device-tabs": browser.panel = .sync
        default: browser.tabCommands(for: tab, compact: compact)[command.identifier]?()
        }
    }

    private var matchingTabs: [Tab] {
        guard site == nil, !text.isEmpty else { return [] }
        let tabs = browser.tabs.filter {
            $0 !== tab && $0.hidden == tab.hidden && $0.page != nil && !SummitCore.isSyncAuthorization($0.address)
        }
        return SummitCore.openTabs(tabs.compactMap(\.page), matching: text, limit: 3).map { tabs[$0.intValue] }
    }

    @ViewBuilder private var suggestions: some View {
        #if os(iOS)
        ViewThatFits(in: .vertical) {
            suggestionRows.fixedSize(horizontal: false, vertical: true)
            ScrollView { suggestionRows }
        }
        #else
        suggestionRows
        #endif
    }

    private var suggestionRows: some View {
        VStack(alignment: .leading, spacing: 0) {
            if let match = siteHint {
                Button { enterSite(match) } label: {
                    HStack {
                        Label(match.label, systemImage: "magnifyingglass").lineLimit(1)
                        Spacer()
                        if !compact { Label("Tab", systemImage: "arrow.right.to.line").font(.caption) }
                    }.padding(9).frame(minHeight: compact ? 44 : 0).contentShape(Rectangle())
                }
                Divider()
            }
            ForEach(addressCommands, id: \.identifier) { command in
                Button { run(command) } label: {
                    Label(command.title, systemImage: command.calculation != nil ? "doc.on.doc" :
                          command.createAddress != nil ? "arrow.up.right" : "command")
                        .padding(9).frame(minHeight: compact ? 44 : 0).frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())
                }
                Divider()
            }
            ForEach(matchingTabs) { target in
                Button { editing = false; browser.select(target) } label: {
                    Label("Switch to Tab · " + target.label, systemImage: "square.on.square")
                        .lineLimit(1).padding(9).frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())
                }
                Divider()
            }
            let query = site.map { $0.host + " " + text } ?? text
            ForEach(core.suggest(query, privateMode: tab.hidden, container: tab.container), id: \.address) { match in
                Button { editing = false; browser.submitAddress(match.address) } label: {
                    PageRow(page: match).padding(10).frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())
                }
                Divider()
            }
        }
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
        .shadow(color: .black.opacity(0.14), radius: 10, y: 5).padding(.horizontal)
    }

    #if os(macOS)
    private var findBar: some View {
        HStack {
            TextField("Find on page", text: $tab.findText).focused($finding)
                .onSubmit { tab.find(tab.findText, backwards: false) }
            tool("Previous", "chevron.up") { tab.find(tab.findText, backwards: true) }
            tool("Next", "chevron.down") { tab.find(tab.findText, backwards: false) }
            Button("Done") { browser.finding = false; tab.find("", backwards: false) }
        }.padding(8)
    }
    #endif

    private var more: some View {
        Menu {
            Button("New Tab", systemImage: "plus") { browser.newBlankTab() }
            ContainerActions(browser: browser)
            Button("New Private Tab", systemImage: "theatermasks") { browser.newBlankTab(hidden: true) }
            Button("Reopen Closed Tab", systemImage: "arrow.uturn.backward") { browser.reopen() }
                .disabled(!browser.canReopen)
            Divider()
            if let page = tab.page {
                if !SummitCore.isSyncAuthorization(page.address) {
                    #if os(macOS)
                    if let url = URL(string: core.share(page.address, privateMode: tab.hidden)) {
                        ShareLink(item: url)
                    }
                    #endif
                    Menu("Copy Link", systemImage: "doc.on.doc") {
                        CopyLinkActions(browser: browser)
                    }
                }
                if !tab.hidden && !core.syncDevices().isEmpty && !SummitCore.isSyncAuthorization(page.address) {
                    Menu("Send to Device", systemImage: "paperplane") {
                        ForEach(core.syncDevices(), id: \.identifier) { device in
                            Button(device.name) { browser.send(page, to: device) }
                        }
                    }
                }
                if !SummitCore.isSyncAuthorization(page.address) {
                    Button("Add to Reading List", systemImage: "eyeglasses") {
                        browser.readLater(page)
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
                SpeechAction(browser: browser, tab: tab)
                if tab.tweak != nil {
                    Button("Page Tweaks…", systemImage: "paintbrush") { browser.showTweaks() }
                }
                if EngineSource(tab) != nil {
                    Button("Add Search Engine…", systemImage: "plus.magnifyingglass") { browser.addSearchEngine() }
                }
                Button("Find on Page", systemImage: "magnifyingglass") { browser.startFind() }
                let site = core.ruleSite(page.address)
                if !tab.hidden && !site.isEmpty && core.blockTrackers {
                    let paused = core.blockingOff(page.address)
                    Button(paused ? "Block Trackers on \(site)" : "Allow Trackers on \(site)") {
                        core.setBlockingOff(!paused, address: page.address)
                        tab.reloadAfterSettingChange()
                    }
                }
                let destinations = core.containers
                if !tab.hidden && !site.isEmpty && !destinations.isEmpty {
                    Menu("Always Open \(site) In") {
                        ForEach(destinations, id: \.identifier) { space in
                            Button(space.name) {
                                if core.assignSite(page.address, container: space.container), space.container != tab.container {
                                    browser.reopen(tab, inContainer: space.container)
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
                    tab.reloadAfterSettingChange()
                }
                PrintActions(tab: tab)
                Menu("Capture Page", systemImage: "camera") {
                    ForEach(CaptureMode.allCases, id: \.self) { mode in
                        Button(mode.rawValue) { browser.capture(mode) }
                    }
                }.disabled(!tab.canExport || browser.captureMode != nil)
                #else
                Button("Print…", systemImage: "printer") { printPage(tab.view) }
                #endif
                Divider()
            }
            if #available(macOS 15.4, iOS 18.4, *), !tab.hidden {
                ExtensionActions(extensions: browser.extensions, tab: tab)
            }
            if browser.canShowLiveFolders {
                Button("New Live Folder…", systemImage: "folder.badge.plus") { browser.editLiveFolder() }
            }
            if tab.allowsFeeds {
                Button("Show Feeds", systemImage: "dot.radiowaves.left.and.right") { browser.showFeeds() }
            }
            ForEach(Panel.allCases.filter {
                $0 != .tabs && (browser.showsSpaces || $0 != .spaces) && (!tab.hidden || ($0 != .sync && $0 != .savedDetails))
            }) { panel in
                Button(panel.rawValue, systemImage: panel.icon) { browser.panel = panel }
            }
            Divider()
            Button("Close Tab", systemImage: "xmark", role: .destructive) { browser.userClose(tab) }
        } label: {
            Image(systemName: "ellipsis.circle").frame(minWidth: compact ? 44 : 32, minHeight: compact ? 44 : 32)
        }.menuStyle(.borderlessButton).fixedSize().accessibilityLabel("More")
    }

}

private struct PageContent: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    @Binding var offline: OfflinePage?
    let tiled: Bool
    var body: some View {
        if tab.pendingLoad != nil {
            ProgressView(browser.blockerStatus)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        } else if let failure = tab.failure {
            ContentUnavailableView {
                Label("Page couldn’t open", systemImage: "wifi.exclamationmark")
            } description: { Text(failure) } actions: {
                Button("Try Again") { tab.reload() }
                if let file = browser.core.offlineFile(tab.address) {
                    Button("Read Offline") { offline = OfflinePage(file: file, address: tab.address) }
                }
            }
        } else if !tab.address.isEmpty || tab.existingView != nil {
            #if os(macOS)
            WebSurface(web: tab.view, pane: tiled ? tab : nil, container: tab.pageContainer)
                // Each web view owns its meter, even in a split or with
                // the toolbar hidden. Never reserve space in the stack.
                .overlay(alignment: .top) {
                    if tab.loading {
                        Rectangle()
                            .fill(tab.hidden ? Color.indigo : Color.accentColor)
                            .scaleEffect(x: tab.progress, y: 1, anchor: .leading)
                            .background(Color.secondary.opacity(0.18))
                            .frame(height: 3)
                            .opacity(0.8)
                            #if DEBUG
                            .background(TabProbe(tab: tab, part: .meter))
                            #endif
                            .padding(.top, tiled ? 2 : 0)
                            .allowsHitTesting(false)
                            .accessibilityRepresentation { ProgressView("Loading page", value: tab.progress) }
                    }
                }
                .frame(maxWidth: tab.viewport.map { CGFloat($0.width) } ?? .infinity,
                       maxHeight: tab.viewport.map { CGFloat($0.height) } ?? .infinity)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(tab.viewport == nil ? Color.clear : Color.secondary.opacity(0.15))
            #else
            WebSurface(web: tab.view, pane: tiled ? tab : nil)
                .simultaneousGesture(TapGesture().onEnded { if tiled && browser.active !== tab { browser.select(tab) } })
            #endif
        } else {
            StartPage(browser: browser, tab: tab)
        }
    }
}

#if os(macOS)
private struct PageDropDelegate: DropDelegate {
    let browser: Browser
    let tab: Tab
    let size: CGSize
    @Binding var preview: SummitTileDrop?

    func dropEntered(info: DropInfo) {
        preview = SummitTileDrop(at: info.location, size: size)
    }

    func dropUpdated(info: DropInfo) -> DropProposal? {
        let next = SummitTileDrop(at: info.location, size: size)
        if next.frame != preview?.frame { preview = next }
        return DropProposal(operation: .move)
    }

    func dropExited(info: DropInfo) { preview = nil }

    func performDrop(info: DropInfo) -> Bool {
        preview = nil
        let providers = info.itemProviders(for: [TabDrag.contentType])
        guard providers.count == 1 else { return false }
        let edge = SummitTileDrop(at: info.location, size: size).edge
        _ = providers[0].loadTransferable(type: TabDrag.self) { result in
            guard let item = try? result.get() else { return }
            Task { @MainActor in
                _ = browser.dropped([item], on: tab, edge: edge)
            }
        }
        return true
    }
}
#endif

private struct TileDrop: ViewModifier {
    @ObservedObject var browser: Browser
    let tab: Tab
    @State private var preview: SummitTileDrop?
    func body(content: Content) -> some View {
        #if os(macOS)
        GeometryReader { area in
            content.frame(width: area.size.width, height: area.size.height)
                .overlay(alignment: .topLeading) {
                    if let frame = preview?.frame {
                        RoundedRectangle(cornerRadius: 10)
                            .fill(Color.accentColor.opacity(0.16))
                            .strokeBorder(Color.accentColor, lineWidth: 2)
                            .overlay {
                                Text("Drop to tile").font(.headline)
                                    .padding(.horizontal, 16).padding(.vertical, 9)
                                    .background(.regularMaterial, in: Capsule())
                            }
                            .frame(width: frame.width, height: frame.height)
                            .offset(x: frame.minX, y: frame.minY)
                            .allowsHitTesting(false)
                    }
                }
                .onDrop(of: [TabDrag.contentType], delegate: PageDropDelegate(
                    browser: browser, tab: tab, size: area.size, preview: $preview))
        }
        #else
        content
        #endif
    }
}

private struct TileArea: View {
    @ObservedObject var browser: Browser
    @Binding var offline: OfflinePage?
    var body: some View {
        GeometryReader { area in
            ZStack(alignment: .topLeading) {
                ForEach(browser.layout.panes(browser.active.number, size: area.size), id: \.number) { pane in
                    Group {
                        if pane.splitter {
                            PaneDivider(browser: browser, pane: pane, size: area.size)
                        } else if let item = browser.tabByID(pane.number) {
                            PageContent(browser: browser, tab: item, offline: $offline, tiled: true)
                                .frame(maxWidth: .infinity, maxHeight: .infinity)
                                .modifier(TileDrop(browser: browser, tab: item))
                                .overlay {
                                    if browser.active === item {
                                        Rectangle().strokeBorder(Color.accentColor, lineWidth: 2).allowsHitTesting(false)
                                    }
                                }
                                .overlay(alignment: .topTrailing) {
                                    if item.existingView == nil || item.failure != nil {
                                        Button("Focus") { browser.select(item) }.padding(8)
                                    }
                                }
                        }
                    }
                    .frame(width: max(0, pane.frame.width), height: max(0, pane.frame.height))
                    .clipped().offset(x: pane.frame.minX, y: pane.frame.minY)
                }
            }.frame(width: area.size.width, height: area.size.height, alignment: .topLeading)
                .coordinateSpace(name: "SummitPanes")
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
            Button("Unload", role: .destructive) { browser.confirmUnload(item) }
        } message: { item in
            Text("Selecting “" + item.label + "” will reload the page. Unsaved changes may be lost and media playback will stop.")
        }
    }
}

struct TabActions: View {
    @Environment(\.horizontalSizeClass) private var sizeClass
    @ObservedObject var browser: Browser
    @ObservedObject var item: Tab

    var body: some View {
        #if os(macOS)
        Button("New Tab") { browser.newBlankTab(hidden: item.hidden) }
        if let page = item.page, !SummitCore.isSyncAuthorization(page.address) {
            Button(item.loading ? "Stop Loading" : "Reload Tab") {
                if item.unloaded { item.activate() } else { item.reload() }
            }
        }
        if !browser.selectedAddresses(at: item).isEmpty {
            Button(browser.selection(at: item).count > 1 ? "Copy Addresses" : "Copy Address") {
                browser.copyLink(.address, from: item)
            }
        }
        Divider()
        #endif
        TabGroupMenu(browser: browser, tab: item)
        MoveToSpace(browser: browser, tab: item)
        ContainerActions(browser: browser, tab: item)
        #if os(macOS)
        if item.hidden == browser.active.hidden {
            Button("Show Tab Details", systemImage: "info.circle") {
                browser.panel = nil
                browser.cards.show(item)
            }
        }
        SoundCommands(tab: item)
        MoveTabActions(browser: browser, tab: item)
        TilingMenu(browser: browser, tab: item)
        #else
        if sizeClass == .regular { TilingMenu(browser: browser, tab: item) }
        #endif
        if let page = item.page, !SummitCore.isSyncAuthorization(page.address) {
            if !item.hidden {
                if item.pinID.isEmpty && !item.temporary {
                    Button("Pin in This Space", systemImage: "pin") { browser.pin(item, favorite: false) }
                    Button("Add to Favorites", systemImage: "star") { browser.pin(item, favorite: true) }
                } else if !item.pinID.isEmpty {
                    #if os(macOS)
                    if let pin = browser.savedPin(item) {
                        if pin.page.address != page.address {
                            Button("Back to Pinned Page", systemImage: "arrow.uturn.backward") {
                                browser.openPin(pin, reset: true)
                            }
                            Button("Use Current Page as Pin", systemImage: "pin") {
                                browser.useAsPin(item, address: page.address)
                            }.disabled(item.loading || item.failure != nil)
                            Button("Separate from Pin", systemImage: "rectangle.on.rectangle") {
                                browser.separateFromPin(item)
                            }
                        }
                        Button("Edit Pin…", systemImage: "pencil") {
                            browser.panel = nil
                            browser.editingPin = PinDraft(pin: pin)
                        }
                        if browser.core.unreadBadges {
                            Toggle("Show Unread Count for This Site", isOn: Binding(
                                get: { browser.core.showsUnread(forPin: item.pinID) },
                                set: { browser.showUnread($0, forPin: item.pinID) }))
                        }
                    }
                    #endif
                    Button("Unpin", systemImage: "pin.slash") { browser.pinChanged(browser.core.unpin(item.pinID)) }
                }
            }
            Button("Duplicate Tab", systemImage: "plus.square.on.square") {
                browser.duplicate(item)
            }
        }
        if browser.canUnload(item) {
            Button("Unload Tab…", systemImage: "moon") { browser.unloading = item }
        }
        Button("Close Tab", systemImage: "xmark", role: .destructive) { browser.userClose(item) }
        TabBatchMenu(browser: browser, tab: item)
        #if os(macOS)
        Button("Reopen Closed Tab") { browser.reopen() }.disabled(!browser.canReopen || item.hidden)
        Divider()
        if !item.hidden { Button("Bookmark All Tabs") { browser.bookmarkAllTabs() } }
        if item.hidden == browser.active.hidden {
            Menu("Sort and Tidy") {
                Button("Sort by Website") { browser.sortTabs(byTitle: false) }
                Button("Sort by Title") { browser.sortTabs(byTitle: true) }
                Button("Tidy Tabs") { browser.panel = nil; Task { await browser.tidy() } }
            }
        }
        #endif
    }
}

struct TabChip: View {
    @Environment(\.spaceSecondary) private var spaceSecondary
    @ObservedObject var browser: Browser
    @ObservedObject var item: Tab
    let selected: Bool
    let vertical: Bool
    let collapsed: Bool
    @State private var targeted = false
    private var icon: String {
        if item.unloaded { return "moon" }
        if item.hidden { return "theatermasks.fill" }
        if !item.pinID.isEmpty { return "pin.fill" }
        return browser.layout.tiles(item.number).isEmpty ? "globe" : "square.grid.2x2"
    }
    var body: some View {
        #if os(macOS)
        let pin = item.pinID.isEmpty || item.hidden ? nil : browser.core.pinLabel(item.pinID, title: item.title)
        let pinTitle = pin?.title ?? ""
        let label = item.tabName.isEmpty && !pinTitle.isEmpty ? pinTitle : item.label
        let count = pin?.count ?? 0
        #else
        let label = item.label
        let count = 0
        #endif
        HStack(spacing: 5) {
            Button { browser.clickTab(item) } label: {
                HStack(spacing: 6) {
                    if !collapsed || count == 0 {
                        if item.tabIcon.isEmpty { Image(systemName: icon).frame(width: 16) }
                        else { Text(item.tabIcon).lineLimit(1).frame(width: 22) }
                    }
                    if !collapsed { Text(label).lineLimit(1).truncationMode(.tail) }
                    #if os(macOS)
                    if let pin, count != 0 {
                        if count < 0 { Circle().fill(Color.accentColor).frame(width: 8, height: 8) }
                        else {
                            Text(pin.badge).font(.caption2.bold()).monospacedDigit().fixedSize()
                                .foregroundStyle(.white).padding(.horizontal, 4).frame(minWidth: 16, minHeight: 16)
                                .background(Color.accentColor, in: Capsule())
                        }
                    }
                    #endif
                }
                .frame(maxWidth: .infinity, minHeight: 24, alignment: collapsed ? .center : .leading)
                .contentShape(Rectangle())
            }.accessibilityLabel(label)
                .accessibilityValue(count == 0 ? "" : count < 0 ? "Unread" : "\(count) unread")
                .accessibilityAddTraits(browser.stripSelection(item) ? .isSelected : [])
                #if DEBUG && os(macOS)
                .background(TabProbe(tab: item, part: .button).allowsHitTesting(false))
                #endif
            if !collapsed {
                #if os(macOS)
                TabSpeaker(tab: item)
                #endif
                Button { browser.userClose(item) } label: { Image(systemName: "xmark").frame(width: 22, height: 24) }
                    .accessibilityLabel("Close \(item.label)")
            }
        }
        .buttonStyle(.plain)
        .foregroundStyle(selected ? Color.primary : spaceSecondary ?? Color.secondary)
        .padding(.horizontal, collapsed ? 3 : 8).padding(.vertical, 4)
        .frame(width: vertical ? nil : 186)
        .background(selected ? Color.accentColor.opacity(0.20) : browser.stripSelection(item) ? Color.accentColor.opacity(0.10) : .clear,
                    in: RoundedRectangle(cornerRadius: 8))
        .overlay {
            if !selected && browser.stripSelection(item) {
                RoundedRectangle(cornerRadius: 8).strokeBorder(Color.accentColor).allowsHitTesting(false)
            }
        }
        .contentShape(Rectangle())
        .tabDetails(item, in: browser)
        .contextMenu { TabActions(browser: browser, item: item) }
        .draggable(TabDrag(id: item.dragID))
        .overlay {
            if targeted {
                RoundedRectangle(cornerRadius: 8).strokeBorder(Color.accentColor, lineWidth: 2).allowsHitTesting(false)
            }
        }
        .dropDestination(for: StripDrop.self) { items, point in
            let fraction = vertical ? point.y / 32 : point.x / 186
            return browser.dropOnStrip(items, target: item, position: fraction)
        } isTargeted: { targeted = $0 }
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
    #else
    private let shortcutSize = 19.0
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
                if !tab.hidden {
                    ForEach(browser.core.frequent(in: tab.container), id: \.address) { site in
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
    @State private var chosenHistory: UInt32?
    @State private var clearingHistory: SummitSpace?
    private var historyContainer: UInt32 {
        let selected = chosenHistory ?? tab.container
        return !tab.hidden && core.hasOwnHistory(selected) ? selected : 0
    }
    @State private var offline: OfflinePage?
    @State private var onlyUnread = false
    @Environment(\.horizontalSizeClass) private var sizeClass
    private var core: SummitCore { browser.core }
    private var pages: [SummitPage] {
        switch panel {
        case .history: core.history(in: historyContainer)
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
                case .bookmarks: BookmarkLibrary(browser: browser)
                case .spaces: SpacePanel(browser: browser)
                case .tabs: tabs.modifier(UnloadConfirmation(browser: browser, inTabs: true))
                    .modifier(LiveFolderSheet(browser: browser, inTabs: true))
                    .modifier(TabBatchConfirmation(browser: browser, inTabs: true))
                case .sync: SyncSettings(browser: browser)
                case .savedDetails: SavedDetailsPanel(browser: browser)
                case .settings: settings
                case .downloads: downloads
                case .media: MediaPanel(browser: browser, tab: tab)
                default: saved
                }
            }
            .navigationTitle(panel.rawValue)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { browser.panel = nil } } }
            .confirmationDialog("Clear browsing history and recently closed tabs in all containers?",
                                isPresented: $clearing, titleVisibility: .visible) {
                Button("Clear All History", role: .destructive) { browser.clearHistory() }
            }
        }
        #if os(macOS)
        .frame(width: 540, height: 550)
        #endif
    }

    private var tabs: some View {
        List {
            Button("New Tab", systemImage: "plus") { browser.newBlankTab() }
            ContainerActions(browser: browser)
            Button("New Private Tab", systemImage: "theatermasks") { browser.newBlankTab(hidden: true) }
            if browser.showsSpaces { Button(browser.activeSpace.name, systemImage: "square.stack.3d.up") { browser.panel = .spaces } }
            Menu(tab.hidden ? "Sort Private Tabs" : "Sort Regular Tabs") {
                Button("By Website") { browser.sortTabs(byTitle: false) }
                Button("By Title") { browser.sortTabs(byTitle: true) }
            }
            verticalToggle
            if browser.canShowLiveFolders {
                Section("Live Folders") {
                    LiveFolderRows(browser: browser, service: browser.profile.liveFolders)
                    Button("New Live Folder…", systemImage: "folder.badge.plus") { browser.editLiveFolder() }
                }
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
                        if browser.paneTabs.contains(item) {
                            Button("Untile") { browser.separate(item, all: false) }
                        } else {
                            Button("Split", systemImage: "rectangle.split.2x1") { browser.join(item, to: tab) }
                        }
                    }
                    Menu { TabActions(browser: browser, item: item) } label: {
                        Image(systemName: "ellipsis.circle")
                    }.accessibilityLabel("Tab Actions")
                    Button("Close", systemImage: "xmark") { browser.userClose(item) }.labelStyle(.iconOnly)
                }.buttonStyle(.borderless)
            }
        }
    }

    @ViewBuilder private var verticalToggle: some View {
        #if os(iOS)
        if UIDevice.current.userInterfaceIdiom == .pad {
            Toggle("Vertical Tabs in Wide Windows", isOn: Binding(get: { browser.verticalTabs }, set: { browser.verticalTabs = $0 }))
        }
        #else
        Toggle("Vertical Tabs", isOn: Binding(get: { browser.verticalTabs }, set: { browser.verticalTabs = $0 }))
        #endif
    }

    @ViewBuilder private var historyControls: some View {
        let separate = core.containers.filter { core.hasOwnHistory($0.container) }
        if !tab.hidden && !separate.isEmpty {
            Picker("Show History", selection: Binding(get: { historyContainer }, set: { chosenHistory = $0 })) {
                Text("Shared").tag(UInt32(0))
                ForEach(separate, id: \.identifier) { owner in
                    Text(owner.name).tag(owner.container)
                }
            }
            if let selected = separate.first(where: { $0.container == historyContainer }) {
                Button("Clear This Container’s History…", role: .destructive) { clearingHistory = selected }
                    .confirmationDialog("Clear this container’s history?", isPresented: Binding(
                        get: { clearingHistory != nil }, set: { if !$0 { clearingHistory = nil } }
                    ), titleVisibility: .visible, presenting: clearingHistory) { owner in
                        Button("Clear History", role: .destructive) { browser.clearOwnHistory(owner.container) }
                        Button("Cancel", role: .cancel) {}
                    } message: { owner in
                        Text("Visits and recently closed tabs in “\(owner.name)” will be removed. Form suggestions will stay.")
                    }
            }
        }
        Button("Clear All History…", role: .destructive) { clearing = true }
    }

    private func openSaved(_ page: SummitPage) {
        if panel == .history, !tab.hidden, let url = URL(string: page.address) {
            let current = core.hasOwnHistory(tab.container) ? tab.container : 0
            if current != historyContainer {
                // A visit selected from a different history belongs to its
                // original store, even when the active space overrides it.
                browser.panel = nil
                browser.newTab(container: historyContainer).loadInContainer(url)
                return
            }
        }
        tab.open(page.address)
    }

    private var saved: some View {
        List {
            if panel == .history { historyControls }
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
                    Button { openSaved(page) } label: { PageRow(page: page) }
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
                    if panel == .reading {
                        Button("Remove", systemImage: "trash", role: .destructive) {
                            core.removeReading(page.address)
                            browser.objectWillChange.send()
                        }.labelStyle(.iconOnly)
                    }
                }.buttonStyle(.borderless)
            }
            if pages.isEmpty { Text("Nothing saved yet").foregroundStyle(.secondary) }
        }.searchable(text: $query)
        .sheet(item: $offline) { OfflineReader(browser: browser, copy: $0) }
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
            ContainerSettings(browser: browser)
            EngineSettings(browser: browser)
            Section("Browsing") {
                verticalToggle
                #if os(macOS)
                Toggle("Bookmarks Bar", isOn: browser.barBinding)
                Toggle("Sidebar on the Right", isOn: $browser.sidebarRight).disabled(!browser.verticalTabs)
                Toggle("Show the address field in the sidebar", isOn: preference(\.addressInSidebar))
                    .disabled(!browser.verticalTabs)
                Toggle("Show tab details on hover", isOn: preference(\.hoverCards))
                Toggle("Show tab cards when holding Control-Tab", isOn: preference(\.switcherCards))
                Toggle("Cycle through recently used tabs with Control-Tab", isOn: preference(\.recentTabOrder))
                Toggle("Open new tabs next to the current tab", isOn: preference(\.newTabsNextToCurrent))
                Toggle("Keep small windows above other windows", isOn: preference(\.smallWindowsAbove))
                Toggle("Return to the opening tab on close", isOn: preference(\.returnToOpener))
                Toggle("Show unread counts from pinned tab titles", isOn: preference(\.unreadBadges))
                Picker("Closing a pinned tab", selection: preference(\.pinnedClose)) {
                    Text("Unload and Return to Pinned Page").tag("reset")
                    Text("Unload Current Page").tag("unload")
                    Text("Close Tab").tag("close")
                }
                Picker("Switch to an open page", selection: preference(\.switchToOpen)) {
                    Text("Off").tag("off")
                    Text("In This Window").tag("window")
                    Text("In Any Window").tag("all")
                }
                #else
                if UIDevice.current.userInterfaceIdiom == .pad && browser.verticalTabs {
                    Toggle("Sidebar on the Right", isOn: $browser.sidebarRight)
                    Toggle("Bookmarks in Sidebar", isOn: browser.barBinding)
                }
                Toggle("Switch to an open page", isOn: Binding(
                    get: { core.switchToOpen != "off" },
                    set: { preference(\.switchToOpen).wrappedValue = $0 ? "window" : "off" }))
                Toggle("Pull down to reload", isOn: preference(\.pullToReload))
                #endif
                Toggle("Restore tabs at launch", isOn: preference(\.restoreSession))
                Toggle("Allow audible autoplay in new tabs", isOn: preference(\.allowAutoplay))
            }
            #if os(macOS)
            SoundSettings(browser: browser)
            #endif
            MemorySettings(browser: browser)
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
                Toggle("Refresh live folders", isOn: Binding(get: { core.refreshLiveFolders }, set: { enabled in
                    core.refreshLiveFolders = enabled
                    browser.profile.liveFolders.changed()
                })).disabled(!core.connectionsEnabled || !core.canEditLiveFolders)
                Toggle("Allow feed previews and updates", isOn: Binding(get: { core.refreshFeeds }, set: { enabled in
                    core.refreshFeeds = enabled
                    browser.profile.reader.connectionsChanged()
                })).disabled(!core.connectionsEnabled || core.feeds == nil)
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
                Button("Clear All History…", role: .destructive) { clearing = true }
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
            Button("New Window") { openWindow(id: "browser", value: WindowRequest()) }.keyboardShortcut("n")
            Button("New Private Window") { openWindow(id: "browser", value: WindowRequest(hidden: true)) }
                .keyboardShortcut("n", modifiers: [.command, .shift])
            if let browser, browser.smallWindow {
                Button("Open in Main Window") { browser.smallWindowCommand() }
                    .keyboardShortcut("n", modifiers: [.command, .option])
            } else {
                Button("New Small Window") {
                    if let browser { browser.openSmallWindow() }
                    else { openWindow(id: "browser", value: WindowRequest(small: true, focusAddress: true)) }
                }.keyboardShortcut("n", modifiers: [.command, .option])
                Button("Open in Small Window") { browser?.smallWindowCommand() }
                    .disabled(browser == nil)
            }
            #endif
            Button("New Tab") { browser?.newBlankTab() }.keyboardShortcut("t")
            Button("New Live Folder…") { browser?.editLiveFolder() }.disabled(browser?.canShowLiveFolders != true)
            if let browser { ContainerActions(browser: browser) }
            #if os(macOS)
            Button("New Private Tab") { browser?.newBlankTab(hidden: true) }.keyboardShortcut("t", modifiers: [.command, .option])
            #else
            Button("New Private Tab") { browser?.newBlankTab(hidden: true) }.keyboardShortcut("n", modifiers: [.command, .shift])
            #endif
            Button("Reopen Closed Tab") { browser?.reopen() }.keyboardShortcut("t", modifiers: [.command, .shift])
                .disabled(browser?.canReopen != true)
            Button("Close Tab") { if let browser { browser.userClose(browser.active) } }.keyboardShortcut("w")
        }
        #if os(macOS)
        desktopCommands
        #else
        CommandGroup(replacing: .printItem) {
            if let tab = browser?.active { PrintActions(tab: tab) }
        }
        #endif
        CommandMenu("Bookmarks") {
            if let browser {
                BookmarkMenu(browser: browser, tab: browser.active)
                Button("Show Feeds") { browser.showFeeds() }.disabled(!browser.active.allowsFeeds)
            }
        }
        CommandMenu("Navigate") {
            Button("Open Location") { browser?.focusAddress = true }.keyboardShortcut("l")
            Button("Back") { browser?.active.backOrForward(false) }.keyboardShortcut("[")
            Button("Forward") { browser?.active.backOrForward(true) }.keyboardShortcut("]")
            Button("Reload") { browser?.active.reload() }.keyboardShortcut("r")
            Button("Find on Page") { browser?.startFind() }.keyboardShortcut("f")
            Button("Next Tab") { browser?.cycle(1) }.keyboardShortcut("]", modifiers: [.command, .shift])
            Button("Previous Tab") { browser?.cycle(-1) }.keyboardShortcut("[", modifiers: [.command, .shift])
            Button("Zoom In") { browser?.active.adjustZoom(1) }.keyboardShortcut("=")
            Button("Zoom Out") { browser?.active.adjustZoom(-1) }.keyboardShortcut("-")
            Button("Actual Size") { browser?.active.adjustZoom(0) }.keyboardShortcut("0")
        }
    }

    #if os(macOS)
    // The SwiftUI SDK on the hosted Mac accepts at most ten entries
    // per CommandsBuilder. Keep the desktop additions in their own block.
    @CommandsBuilder private var desktopCommands: some Commands {
        CommandGroup(after: .sidebar) {
            if let browser {
                Button("Picture in Picture") { browser.active.togglePicture() }
                    .keyboardShortcut("p", modifiers: [.command, .shift])
                    .disabled(browser.active.existingView == nil || browser.active.failure != nil)
                Button("Page Tweaks…") { browser.showTweaks() }
                    .disabled(browser.active.tweak == nil)
                SoundCommands(tab: browser.active)
                Divider()
            }
            if let browser, browser.smallWindow {
                Toggle("Keep Above Other Windows", isOn: Binding(get: { browser.keptAbove }, set: { browser.keptAbove = $0 }))
            } else if let browser {
                if browser.showsSpaces { Menu("Spaces") { SpaceMenuItems(browser: browser) } }
                Toggle("Vertical Tabs", isOn: Binding(get: { browser.verticalTabs }, set: { browser.verticalTabs = $0 }))
                    .keyboardShortcut("v", modifiers: [.command, .option])
                Toggle("Sidebar on the Right", isOn: Binding(get: { browser.sidebarRight }, set: { browser.sidebarRight = $0 }))
                    .disabled(!browser.verticalTabs)
                Button(browser.core.verticalTabsCollapsed ? "Expand Sidebar" : "Collapse Sidebar") {
                    browser.changeSidebar(collapsed: !browser.core.verticalTabsCollapsed)
                }.keyboardShortcut("b", modifiers: [.command, .option]).disabled(!browser.verticalTabs)
                Divider()
                Toggle("Bookmarks Bar", isOn: browser.barBinding).keyboardShortcut("b", modifiers: [.command, .shift])
                Toggle("Compact Mode", isOn: Binding(get: { browser.compactMode }, set: { browser.compactMode = $0 }))
                    .keyboardShortcut("s", modifiers: [.command, .shift, .option])
                Toggle("Focus Mode", isOn: Binding(get: { browser.focusMode }, set: { browser.focusMode = $0 }))
                    .keyboardShortcut("f", modifiers: [.command, .shift])
            }
        }
        CommandMenu("Tabs") {
            if let browser, !browser.smallWindow {
                Button("Manage Tabs…") { browser.panel = .tabs }
                Button("Show Tab Details") { browser.cards.show(browser.active) }
                TabBatchMenu(browser: browser, tab: browser.active)
                Menu("Select Tab") {
                    ForEach(1...9, id: \.self) { number in
                        Button(number == 9 ? "Last Tab" : "Tab \(number)") { browser.selectNumber(number) }
                            .keyboardShortcut(KeyEquivalent(Character(String(number))))
                    }
                }
                Button("Tidy Tabs") { Task { await browser.tidy() } }
                Button("Undo " + (browser.layout.undoName.isEmpty ? "Tab Change" : browser.layout.undoName)) {
                    browser.restoreLayout(redo: false)
                }.disabled(browser.layout.undoName.isEmpty)
                Button("Redo " + (browser.layout.redoName.isEmpty ? "Tab Change" : browser.layout.redoName)) {
                    browser.restoreLayout(redo: true)
                }.disabled(browser.layout.redoName.isEmpty)
                Divider()
                TabGroupMenu(browser: browser, tab: browser.active)
            }
        }
        CommandGroup(after: .windowArrangement) {
            Button("Task Manager") { TaskManagerWindow.shared.show() }
                .keyboardShortcut(.escape, modifiers: .shift)
            if let browser, !browser.smallWindow {
                MoveToSpace(browser: browser, tab: browser.active)
                ContainerActions(browser: browser, tab: browser.active)
                MoveTabActions(browser: browser, tab: browser.active)
                Button("Merge All Windows") { browser.mergeWindows() }
                    .disabled(browser.peers(for: browser.active).isEmpty)
                Divider()
                Menu("Tiling") {
                    TilingMenu(browser: browser, tab: browser.active)
                    if !browser.paneTabs.isEmpty {
                        ForEach(PaneDirection.allCases, id: \.self) { direction in
                            Button(direction.label) {
                                if let target = browser.pane(towards: direction.rawValue) { browser.select(target) }
                            }.disabled(browser.pane(towards: direction.rawValue) == nil)
                        }
                    }
                    Button("Next Tile") { browser.selectPane(previous: false) }
                        .keyboardShortcut("]", modifiers: [.command, .option]).disabled(browser.paneTabs.isEmpty)
                    Button("Previous Tile") { browser.selectPane(previous: true) }
                        .keyboardShortcut("[", modifiers: [.command, .option]).disabled(browser.paneTabs.isEmpty)
                }
            }
        }
        CommandGroup(replacing: .appSettings) {
            Button("Settings…") { browser?.panel = .settings }.keyboardShortcut(",")
        }
        CommandGroup(after: .pasteboard) {
            if let browser {
                Group {
                    Button("Find and Replace…") { browser.beginReplacing() }
                        .keyboardShortcut("f", modifiers: [.command, .option])
                    Button("Find Next") { browser.findAgain(backwards: false) }.keyboardShortcut("g")
                    Button("Find Previous") { browser.findAgain(backwards: true) }
                        .keyboardShortcut("g", modifiers: [.command, .shift])
                    Button("Use Selection for Find") { browser.selectionCommand(jump: false) }.keyboardShortcut("e")
                    Button("Jump to Selection") { browser.selectionCommand(jump: true) }
                        .keyboardShortcut("j", modifiers: [.command, .shift])
                }.disabled(browser.active.page == nil || browser.active.loading)
                Button("Add Search Engine…") { browser.addSearchEngine() }
                SpeechAction(browser: browser, tab: browser.active)
                Divider()
            }
            if let browser, let page = browser.active.page, !SummitCore.isSyncAuthorization(page.address) {
                CopyLinkActions(browser: browser)
            }
        }
        CommandGroup(replacing: .saveItem) {
            if let tab = browser?.active {
                Button("Save Page As…") { tab.savePage(as: .archive) }
                    .keyboardShortcut("s").disabled(!tab.canExport)
                Button("Save as PDF…") { tab.savePage(as: .pdf) }
                    .keyboardShortcut("s", modifiers: [.command, .shift]).disabled(!tab.canExport)
                Menu("Capture Page") {
                    ForEach(CaptureMode.allCases, id: \.self) { mode in
                        Button(mode.rawValue) { browser?.capture(mode) }
                    }
                }.disabled(!tab.canExport || browser?.captureMode != nil)
                if let page = tab.page, !SummitCore.isSyncAuthorization(page.address) {
                    Button("Share…") { tab.sharePage(email: false) }
                    Button("E-mail Page Address…") { tab.sharePage(email: true) }
                }
            }
        }
        CommandGroup(replacing: .printItem) {
            Button("Print…") { if let browser { printPage(browser.active.view) } }.keyboardShortcut("p")
        }
        CommandMenu("Develop") {
            if let tab = browser?.active { DeveloperActions(tab: tab) }
        }
    }
    #endif
}

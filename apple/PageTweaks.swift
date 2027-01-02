import SwiftUI
import WebKit

// One per tab. Only the response's host is installed in its controller.
// No user-supplied program is ever registered as a document-start script.
@MainActor
final class PageAppearance {
    private static let styles = WKContentWorld.world(name: "works.airos.summit.styles")
    private static let programs = WKContentWorld.world(name: "works.airos.summit.siteScript")
    private var installed: SummitTweak?
    private var starts = Set<String>()
    private var ranCopy = false
    private var ranSticky = false
    private var lastRun: UUID?
    private var preparedURL: URL?
    private(set) var error = ""

    func detach() {
        installed = nil
        starts.removeAll()
        lastRun = nil
        preparedURL = nil
        error = ""
    }

    // The shared host validator accepts only ASCII host-name characters.
    private func guarded(_ code: String, for host: String) -> String {
        """
        (() => {
            if ((location.protocol !== 'https:' && location.protocol !== 'http:') ||
                location.hostname !== '\(host)' || self.origin === 'null') return;
            \(code)
        })()
        """
    }

    #if os(iOS)
    // Public WebKit has no user style sheet or textZoomFactor API. Keep our
    // constructed sheet separate from sheets owned by the site.
    private func mobileStyle(_ value: SummitTweak) -> String {
        var css = value.style
        if value.textSize != 100 {
            css += "\nhtml, body, body * { -webkit-text-size-adjust: \(value.textSize)% !important; }\n"
        }
        if value.dark {
            // Counter the page filter on replaced media. The Mac user
            // sheet inverts colours natively, leaving image pixels alone.
            func filter(_ meta: String) -> String {
                let root = ":root:not(:has(\(meta)))"
                return """
                \(root), \(root) :is(img, video, canvas, iframe) {
                    filter: invert(1) hue-rotate(180deg) !important;
                }
                """
            }
            let dark = "meta[name='color-scheme' i][content*='dark' i]"
            let darkOnly = dark + ":not([content*='light' i])"
            css += """
            @supports not (-apple-color-filter: apple-invert-lightness()) {
                @media (prefers-color-scheme: dark) { \(filter(dark)) }
                @media not (prefers-color-scheme: dark) { \(filter(darkOnly)) }
            }
            """
        }
        let literal = (try? JSONEncoder().encode(css)).map { String(decoding: $0, as: UTF8.self) } ?? "''"
        return guarded("""
            const previous = globalThis.summitSheet;
            const sheets = document.adoptedStyleSheets.filter(s => s !== previous);
            const css = \(literal);
            if (css) {
                const sheet = new CSSStyleSheet();
                sheet.replaceSync(css);
                sheets.push(sheet);
                globalThis.summitSheet = sheet;
            } else delete globalThis.summitSheet;
            document.adoptedStyleSheets = sheets;
            """, for: value.host)
    }
    #endif

    func prepare(_ tab: Tab, web: WKWebView, url: URL?) {
        guard tab.existingView === web else { return }
        preparedURL = url
        let next = url.flatMap { tab.browser?.core.tweak(for: $0.absoluteString) }.flatMap { $0.empty ? nil : $0 }
        if next == nil && installed == nil { return }
        let controller = web.configuration.userContentController
        if !starts.isEmpty {
            // Preserve autofill, mobile printing and any unrelated scripts.
            let keep = controller.userScripts.filter { !starts.contains($0.source) }
            controller.removeAllUserScripts()
            for script in keep { controller.addUserScript(script) }
            starts.removeAll()
        }
        installed = next
        #if os(macOS)
        controller.summitReplaceStyle(next?.style ?? "", pattern: next?.pattern ?? "")
        #endif
        guard let value = next else { return }
        func start(_ code: String, in world: WKContentWorld, main: Bool = true) {
            let script = WKUserScript(source: code, injectionTime: .atDocumentStart, forMainFrameOnly: main, in: world)
            controller.addUserScript(script)
            starts.insert(script.source)
        }
        #if os(iOS)
        if value.textSize != 100 || !value.style.isEmpty { start(mobileStyle(value), in: Self.styles, main: false) }
        #endif
        if value.hideSticky { start(guarded(value.stickyScript, for: value.host), in: Self.styles) }
        if value.allowCopy { start(guarded(value.copyScript, for: value.host), in: .page) }
    }

    func commit(_ tab: Tab, web: WKWebView) {
        guard tab.existingView === web else { return }
        error = ""
        // Back/forward history may commit with no new response. Recheck
        // the whole URL, including exclusions on a host with saved tweaks.
        if preparedURL != web.url { prepare(tab, web: web, url: web.url) }
        ranCopy = installed?.allowCopy == true
        ranSticky = installed?.hideSticky == true
        #if os(macOS)
        setSize(web)
        #endif
    }

    #if os(macOS)
    private func setSize(_ web: WKWebView) {
        let factor = Double(installed?.textSize ?? 100) / 100
        if abs(web.summitTextZoom - factor) > 0.001 { web.summitTextZoom = factor }
    }
    #endif

    func refresh(_ tab: Tab) {
        guard let web = tab.existingView, let url = web.url, !web.isLoading, !tab.reader,
              let current = tab.browser?.core.tweak(for: url.absoluteString) else { return }
        if installed == nil && current.empty { return }
        prepare(tab, web: web, url: url)
        #if os(macOS)
        setSize(web)
        #else
        web.evaluateJavaScript(mobileStyle(current), in: nil, in: Self.styles, completionHandler: nil)
        #endif
        if current.hideSticky && !ranSticky {
            ranSticky = true
            web.evaluateJavaScript(guarded(current.stickyScript, for: current.host), in: nil, in: Self.styles, completionHandler: nil)
        }
        if current.allowCopy && !ranCopy {
            ranCopy = true
            web.evaluateJavaScript(guarded(current.copyScript, for: current.host), in: nil, in: .page, completionHandler: nil)
        }
    }

    func finish(_ tab: Tab, web: WKWebView) {
        guard tab.existingView === web, lastRun != tab.document else { return }
        lastRun = tab.document
        guard installed != nil else { return }
        let stamp = tab.document
        Task { [weak tab] in
            guard let tab, tab.document == stamp else { return }
            await runProgram(tab)
        }
    }

    func runProgram(_ tab: Tab) async {
        error = ""
        guard let web = tab.existingView, !tab.reader, tab.failure == nil,
              let address = web.url?.absoluteString, address == tab.address,
              let current = tab.browser?.core.tweak(for: address) else { return }
        let code = current.program(tab.hidden, restricted: tab.temporary)
        guard !code.isEmpty else { return }
        let stamp = tab.document
        let result = try? await web.callAsyncJavaScript("if (location.href !== page) return ''; return " + code,
            arguments: ["page": address], in: nil, contentWorld: Self.programs)
        guard tab.existingView === web, tab.document == stamp, web.url?.absoluteString == address else { return }
        error = result as? String ?? "Could not run this site’s script."
    }
}

extension Tab {
    var tweak: SummitTweak? {
        guard canExport, !reader else { return nil }
        return browser?.core.tweak(for: address)
    }
}

extension Browser {
    func refreshTweaks(host: String? = nil) {
        for window in profile.browsers {
            for tab in window.tabs where host == nil || tab.existingView?.url?.host == host {
                tab.tweaks.refresh(tab)
            }
        }
    }

    func showTweaks() {
        guard let value = active.tweak else { return }
        tweakPanel = TweakPanel(tab: active, value: value)
    }
}

@MainActor
final class TweakPanel: ObservableObject, Identifiable {
    let tab: Tab
    private let document: UUID
    @Published private(set) var value: SummitTweak
    @Published private(set) var undo: SummitTweak?
    @Published var notice = ""

    init(tab: Tab, value: SummitTweak) {
        self.tab = tab
        self.document = tab.document
        self.value = value
        notice = tab.tweaks.error
    }

    var current: Bool { tab.document == document && tab.tweak?.host == value.host }
    var readOnly: Bool { tab.hidden || tab.temporary }

    @discardableResult
    func save(_ next: SummitTweak, reset: Bool = false) -> Bool {
        guard current, !readOnly, let browser = tab.browser else {
            notice = "Open Page Tweaks again in a regular tab."
            return false
        }
        notice = browser.core.save(next, replacing: value, privateMode: readOnly)
        guard notice.isEmpty else { return false }
        undo = reset ? value : nil
        value = next
        browser.refreshTweaks(host: next.host)
        return true
    }

    func look(dark: Bool? = nil, font: String? = nil, size: Int? = nil, sticky: Bool? = nil,
              copy: Bool? = nil, css: String? = nil) {
        guard let next = value.appearance(dark ?? value.dark, font: font ?? value.font,
            textSize: size ?? value.textSize, hideSticky: sticky ?? value.hideSticky,
            allowCopy: copy ?? value.allowCopy, css: css ?? value.css) else {
            notice = "CSS must fit in 32 KiB."
            return
        }
        if save(next), let css, css != next.css {
            notice = "Summit removed unsupported CSS, including any external resources."
        }
    }

    func applyProgram(_ source: String, approved: Bool, inPrivate: Bool) async {
        guard let next = value.changingScript(source, approved: approved, inPrivate: inPrivate) else {
            notice = "JavaScript must fit in 32 KiB and contain no null characters."
            return
        }
        guard save(next) else { return }
        await tab.tweaks.runProgram(tab)
        guard current, value === next else { return }
        notice = tab.tweaks.error
        if notice.isEmpty { notice = next.runScript ? "Script applied." : "Saved with execution off." }
    }

    func toggleEditing() async -> Bool? {
        guard current, let web = tab.existingView else { return nil }
        let result = try? await web.callAsyncJavaScript("if (location.href !== page) return null; return " + SummitTweak.editScript(),
            arguments: ["page": tab.address], in: nil, contentWorld: .defaultClient)
        guard current, let mode = result as? String else { return nil }
        return mode == "on"
    }
}

struct PageTweaks: View {
    @ObservedObject var panel: TweakPanel
    @ObservedObject private var tab: Tab
    @Environment(\.dismiss) private var dismiss
    @State private var css: String
    @State private var source: String
    @State private var approved: Bool
    @State private var inPrivate: Bool
    @State private var editing = false
    @State private var alreadyDark = false
    @State private var hidden: [SummitHiddenRule] = []
    @State private var counts: [String] = []
    @State private var confirmScript = false
    @State private var confirmRemove: SummitHiddenRule?
    @State private var applying = false
    private var value: SummitTweak { panel.value }

    init(panel: TweakPanel) {
        self.panel = panel
        tab = panel.tab
        _css = State(initialValue: panel.value.css)
        _source = State(initialValue: panel.value.script)
        _approved = State(initialValue: panel.value.runScript)
        _inPrivate = State(initialValue: panel.value.runInPrivate)
    }

    private static let fonts: [String] = {
        #if os(macOS)
        NSFontManager.shared.availableFontFamilies.sorted()
        #else
        UIFont.familyNames.sorted()
        #endif
    }()

    private var appearance: some View {
        Section {
            Toggle("Dark", isOn: Binding(get: { value.dark }, set: { panel.look(dark: $0) }))
            if alreadyDark { Text("This page already declares a dark appearance.").foregroundStyle(.secondary) }
            Picker("Font", selection: Binding(get: { value.font }, set: { panel.look(font: $0) })) {
                Text("Page Default").tag("")
                if !value.font.isEmpty && !Self.fonts.contains(value.font) { Text(value.font).tag(value.font) }
                ForEach(Self.fonts, id: \.self) { Text($0).tag($0) }
            }
            Stepper("Text Size · \(value.textSize)%", value: Binding(get: { value.textSize }, set: { panel.look(size: $0) }),
                    in: SummitTweak.minimumTextSize()...SummitTweak.maximumTextSize(), step: 5)
            Toggle("Hide Sticky Headers", isOn: Binding(get: { value.hideSticky }, set: { panel.look(sticky: $0) }))
            Toggle("Allow Copy and Paste", isOn: Binding(get: { value.allowCopy }, set: { panel.look(copy: $0) }))
        } header: {
            Text(value.host).textCase(nil)
        } footer: {
            Text(panel.readOnly ? "This tab uses saved settings. Change them in a regular tab."
                 : "Changes apply to this host. Reload to undo changes made by scripts or restore sticky headers.")
        }.disabled(panel.readOnly)
    }

    private func editor(_ label: String, text: Binding<String>) -> some View {
        TextEditor(text: text).accessibilityLabel(label)
            .font(.body.monospaced()).frame(minHeight: 110)
            .autocorrectionDisabled()
            #if os(iOS)
            .textInputAutocapitalization(.never)
            #endif
    }

    private func applyScript() {
        applying = true
        Task {
            await panel.applyProgram(source, approved: approved, inPrivate: inPrivate)
            applying = false
        }
    }

    private var custom: some View {
        Group {
            Section("Custom CSS") {
                editor("Custom CSS", text: $css)
                Button("Apply CSS") {
                    let previous = value
                    panel.look(css: css)
                    if value !== previous { css = value.css }
                }.disabled(css == value.css)
            }
            Section("JavaScript") {
                Text("Review the entire script before enabling it. Scripts can read and change the page, including form fields, and make network requests.")
                    .font(.callout).foregroundStyle(.secondary)
                editor("Site JavaScript", text: Binding(get: { source }, set: {
                    if !source.utf8.elementsEqual($0.utf8) { approved = false; inPrivate = false }
                    source = $0
                }))
                Toggle("Run on This Device", isOn: Binding(get: { approved }, set: {
                    approved = $0
                    if !$0 { inPrivate = false }
                })).disabled(source.isEmpty)
                Toggle("Also in Private Tabs", isOn: $inPrivate).disabled(!approved)
                Button(approved ? "Apply Script…" : "Save Script with Execution Off") {
                    if approved { confirmScript = true } else { applyScript() }
                }
                .confirmationDialog("Run this script on \(value.host)?", isPresented: $confirmScript,
                                    titleVisibility: .visible) {
                    Button("Apply Script") { applyScript() }
                } message: {
                    Text(inPrivate ? "It will also run on private visits on this device." : "It will run on regular visits on this device.")
                }
            }
        }
    }

    private var hiddenElements: some View {
        Section("Hidden Elements") {
            ForEach(Array(hidden.enumerated()), id: \.element.line) { index, entry in
                HStack {
                    VStack(alignment: .leading) {
                        Text(verbatim: entry.rule).font(.body.monospaced())
                        if counts.indices.contains(index), counts[index] != "-1" {
                            Text("Matches · " + counts[index]).foregroundStyle(.secondary)
                        }
                    }
                    Spacer()
                    Button("Show Again") { confirmRemove = entry }
                }
            }
        }
        .confirmationDialog("Remove this personal rule?", isPresented: Binding(get: { confirmRemove != nil },
            set: { if !$0 { confirmRemove = nil } }), titleVisibility: .visible, presenting: confirmRemove) { entry in
            Button("Remove Rule", role: .destructive) {
                guard panel.current, !panel.readOnly, tab.browser?.updatesFilters == true,
                      let revised = entry.removing(from: SummitFilters.personalRules()) else {
                    panel.notice = "The page or filter list changed. Reopen Page Tweaks."
                    return
                }
                let result = SummitFilters.saveRules(revised)
                panel.notice = result.isEmpty ? "Reload after the filter lists finish updating." : result
                Task { await inspect() }
            }
        } message: { entry in Text(verbatim: entry.rule) }
    }

    private func inspect() async {
        guard panel.current, let web = tab.existingView else { return }
        let facts = try? await web.evaluateJavaScript("""
            (() => {
                const theme = document.querySelector('meta[name="color-scheme" i]')?.content.toLowerCase() || '';
                return [document.designMode === 'on', theme.includes('dark') &&
                    (!theme.includes('light') || matchMedia('(prefers-color-scheme: dark)').matches)];
            })()
            """, in: nil, contentWorld: .defaultClient) as? [Bool]
        guard panel.current else { return }
        editing = facts?.first ?? false
        alreadyDark = facts?.last ?? false
        guard !panel.readOnly, tab.browser?.updatesFilters == true else { return }
        hidden = value.hiddenRules(SummitFilters.personalRules())
        counts = []
        guard !hidden.isEmpty else { return }
        let result = try? await web.evaluateJavaScript(SummitTweak.countsScript(hidden), in: nil, contentWorld: .defaultClient)
        if panel.current, let result = result as? String { counts = result.components(separatedBy: ",") }
    }

    private func reset() {
        let old = panel.undo
        guard panel.save(old ?? value.reset(), reset: old == nil) else { return }
        css = value.css
        source = value.script
        approved = value.runScript
        inPrivate = value.runInPrivate
        if old?.runScript == true { Task { await tab.tweaks.runProgram(tab) } }
    }

    var body: some View {
        NavigationStack {
            Form {
                appearance
                Section {
                    Button(editing ? "Finish Editing Text" : "Edit Text") {
                        Task {
                            if let next = await panel.toggleEditing() {
                                editing = next
                                if next { dismiss() }
                            }
                        }
                    }
                } footer: { Text("Edits last until the page reloads.") }
                if !panel.readOnly {
                    if !hidden.isEmpty { hiddenElements }
                    custom
                    Section {
                        Button(panel.undo == nil ? "Reset Site" : "Undo Reset", action: reset)
                            .disabled(value.empty && panel.undo == nil)
                    }
                }
            }
            .disabled(applying || !panel.current)
            .formStyle(.grouped)
            .navigationTitle("Page Tweaks")
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } } }
            .task { await inspect() }
            .onChange(of: panel.current) { _, current in if !current { dismiss() } }
            .alert("Page Tweaks", isPresented: Binding(get: { !panel.notice.isEmpty }, set: { if !$0 { panel.notice = "" } })) {
                Button("OK") {}
            } message: { Text(verbatim: panel.notice) }
        }
        #if os(macOS)
        .frame(minWidth: 440, idealWidth: 490, minHeight: 330, idealHeight: 560)
        #endif
    }
}

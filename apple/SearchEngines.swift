import SwiftUI
import WebKit

// Only an explicit page action captures a source. Settings always starts blank.
@MainActor
struct EngineSource {
    private weak var tab: Tab?
    private let document: UUID
    private let address: String

    init?(_ tab: Tab) {
        guard tab.canExport, !tab.reader, !tab.hidden, !tab.temporary else { return nil }
        self.tab = tab
        document = tab.document
        address = tab.address
    }

    func offer(in browser: Browser) async -> SummitEngine? {
        guard let tab, let web = tab.existingView else { return nil }
        func current() -> Bool {
            !Task.isCancelled && tab.browser === browser && tab.canExport && !tab.reader &&
                !tab.hidden && !tab.temporary && tab.document == document && tab.address == address &&
                tab.existingView === web
        }
        guard current() else { return nil }
        let world = WKContentWorld.world(name: "works.airos.summit.openSearch")
        guard let json = try? await web.evaluateJavaScript(SummitEngine.linksScript(), in: nil, contentWorld: world) as? String,
              current(), let link = SummitEngine.firstLink(json, page: address) else { return nil }

        // Keep WebKit's origin and cookie checks. Count decompressed bytes even
        // when the server omits Content-Length. Never buffer an unlimited body.
        let script = """
            if (location.href !== page) return null;
            const controller = new AbortController();
            const timeout = setTimeout(() => controller.abort(), 8000);
            try {
                const response = await fetch(link, { credentials: 'same-origin', redirect: 'error',
                    signal: controller.signal, referrerPolicy: 'no-referrer' });
                if (!response.ok || !response.body) return null;
                const reader = response.body.getReader();
                const data = new Uint8Array(limit);
                let length = 0;
                for (;;) {
                    const { value, done } = await reader.read();
                    if (done) return new TextDecoder('utf-8', { fatal: true }).decode(data.subarray(0, length));
                    if (length + value.length > limit) return null;
                    data.set(value, length);
                    length += value.length;
                }
            } finally {
                clearTimeout(timeout);
                controller.abort();
            }
            """
        let arguments: [String: Any] = ["link": link, "page": address, "limit": SummitEngine.descriptionLimit()]
        guard let xml = try? await web.callAsyncJavaScript(script, arguments: arguments, in: nil, contentWorld: world) as? String,
              current() else { return nil }
        return SummitEngine.parse(xml)
    }
}

struct EngineDraft: Identifiable {
    let id = UUID()
    var original: SummitEngine?
    var source: EngineSource?
}

extension Browser {
    func addSearchEngine() {
        engineDraft = EngineDraft(source: EngineSource(active))
    }

    fileprivate func refreshEngines() {
        for window in profile.browsers { window.objectWillChange.send() }
    }
}

struct EngineEditor: View {
    let browser: Browser
    let draft: EngineDraft
    @Environment(\.dismiss) private var dismiss
    @State private var name = ""
    @State private var keyword = ""
    @State private var address = ""
    @State private var suggestions = ""
    @State private var problem = ""
    @State private var hint = ""
    @State private var ready = false

    var body: some View {
        NavigationStack {
            Form {
                if ready {
                    Section {
                        if !hint.isEmpty { Text(hint).foregroundStyle(.secondary) }
                        TextField("Name", text: $name)
                        TextField("Keyword (optional)", text: $keyword)
                        TextField("Search address", text: $address, axis: .vertical)
                            .lineLimit(2...5)
                        TextField("Suggestions address (optional)", text: $suggestions, axis: .vertical)
                            .lineLimit(1...4)
                    } footer: {
                        Text(verbatim: "Put %s where the search terms go, as in https://example.org/find?q=%s. Use the keyword in the address field. The optional suggestions address is saved for sync. Use HTTPS for suggestions.")
                    }
                    if !problem.isEmpty { Text(problem).foregroundStyle(.red) }
                } else {
                    ProgressView("Looking for a search engine…")
                }
            }
            .formStyle(.grouped)
            .autocorrectionDisabled()
            #if os(iOS)
            .textInputAutocapitalization(.never)
            #endif
            .navigationTitle(draft.original == nil ? "Add Search Engine" : "Edit Search Engine")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") {
                        problem = browser.core.saveEngine(draft.original, name: name, keyword: keyword,
                                                          address: address, suggestions: suggestions)
                        if problem.isEmpty { browser.refreshEngines(); dismiss() }
                    }.disabled(!ready)
                }
            }
        }
        #if os(macOS)
        .frame(width: 510, height: 420)
        #endif
        .task {
            guard !ready else { return }
            var engine = draft.original
            if let source = draft.source {
                engine = await source.offer(in: browser)
                guard !Task.isCancelled else { return }
                hint = engine == nil ? "No usable search engine found. Enter one manually."
                    : "Check where this site will send your searches before saving."
            }
            name = engine?.name ?? ""
            keyword = engine?.keyword ?? ""
            address = engine?.address ?? ""
            suggestions = engine?.suggestions ?? ""
            ready = true
        }
    }
}

struct EngineSettings: View {
    @ObservedObject var browser: Browser
    @State private var draft: EngineDraft?
    @State private var removal: SummitEngine?
    @State private var changed = false
    private var core: SummitCore { browser.core }

    private func choice(_ key: ReferenceWritableKeyPath<SummitCore, String>) -> Binding<String> {
        Binding(get: { core[keyPath: key] }, set: { value in
            core[keyPath: key] = value
            browser.refreshEngines()
        })
    }

    var body: some View {
        let engines = core.engines.sorted { $0.value.localizedStandardCompare($1.value) == .orderedAscending }
        Section("Search") {
            Picker("Search engine", selection: choice(\.searchEngine)) {
                ForEach(engines, id: \.key) { Text($0.value).tag($0.key) }
            }
            Picker("Private search", selection: choice(\.privateEngine)) {
                Text("Same as regular tabs").tag("")
                ForEach(engines.filter { !$0.key.hasPrefix("extension:") }, id: \.key) { Text($0.value).tag($0.key) }
            }
            ForEach(core.customEngines, id: \.identifier) { item in
                HStack {
                    Button { draft = EngineDraft(original: item) } label: {
                        VStack(alignment: .leading) {
                            Text(item.name)
                            Text(item.keyword.isEmpty ? item.address : item.keyword + " · " + item.address)
                                .font(.caption).foregroundStyle(.secondary).lineLimit(1)
                        }.frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())
                    }.accessibilityHint("Edit search engine")
                    Button("Remove " + item.name, systemImage: "trash", role: .destructive) { removal = item }
                        .labelStyle(.iconOnly)
                }.buttonStyle(.borderless)
            }
            Button("Add Search Engine…", systemImage: "plus") { draft = EngineDraft() }
        }
        .sheet(item: $draft) { EngineEditor(browser: browser, draft: $0) }
        .confirmationDialog("Remove “\(removal?.name ?? "")”?", isPresented: Binding(
            get: { removal != nil }, set: { if !$0 { removal = nil } }), titleVisibility: .visible, presenting: removal) { item in
            Button("Remove Search Engine", role: .destructive) {
                changed = !core.removeEngine(item)
                browser.refreshEngines()
            }
        }
        .alert("This search engine has changed or was removed.", isPresented: $changed) { Button("OK") {} }
    }
}

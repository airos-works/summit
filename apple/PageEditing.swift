import SwiftUI
import WebKit

extension Tab {
    func useSelection(jump: Bool) async -> Bool {
        guard let web = existingView, !loading, failure == nil else { return false }
        let generation = document
        let result = try? await web.evaluateJavaScript(SummitPageEdit.selectionScript(jump), in: nil,
                                                       contentWorld: .defaultClient)
        guard document == generation, web === existingView, browser?.active === self else { return false }
        if jump { return result as? Bool == true }
        guard let selection = result as? String else { return false }
        let text = SummitPageEdit.findText(selection)
        guard !text.isEmpty else { return false }
        findText = text
        return true
    }
}

extension Browser {
    func selectionCommand(jump: Bool) {
        guard let tab = active else { return }
        let generation = tab.document
        Task {
            if !(await tab.useSelection(jump: jump)), active === tab, generation == tab.document {
                notice = "Nothing is selected on this page."
            }
        }
    }

    func findAgain(backwards: Bool) {
        if active.findText.isEmpty { finding = true }
        else { active.find(active.findText, backwards: backwards) }
    }

    func beginReplacing() {
        guard let tab = active, tab.page != nil, !tab.loading, tab.failure == nil else { return }
        pageEditor?.close(returnFocus: false)
        finding = false
        let editor = PageEditor(tab: tab)
        pageEditor = editor
        editor.start(.start)
    }
}

// Keep the field reference and the shared script's undo state together in
// one isolated world. Each step belongs to a single foreground document.
@MainActor
final class PageEditor: ObservableObject {
    weak var tab: Tab?
    private let generation: UUID
    // "summit-" worlds in APIContentWorld enable AllowElementUserInfo,
    // incompatible with WKContentWorld.world(name:) on Cocoa.
    private static let world = WKContentWorld.world(name: "works.airos.summit.replace")
    private var job: Task<Void, Never>?
    @Published var query = ""
    @Published var replacement = ""
    @Published var matchCase = false
    @Published var wholeWord = false
    @Published private(set) var ready = false
    @Published private(set) var busy = false
    @Published private(set) var status = ""
    @Published private(set) var replaced = 0
    @Published private(set) var canUndo = false
    @Published private(set) var seconds = 0
    var current: Bool {
        guard let tab, let owner = tab.browser else { return false }
        return owner.pageEditor === self && owner.active === tab && generation == tab.document
            && !tab.loading && tab.failure == nil && tab.existingView?.isLoading == false
    }

    init(tab: Tab) {
        self.tab = tab
        generation = tab.document
    }

    func close(returnFocus: Bool = true) {
        job?.cancel()
        if returnFocus, current, let web = tab?.existingView {
            web.window?.makeFirstResponder(web)
            web.evaluateJavaScript(script(.end), in: nil, in: Self.world, completionHandler: nil)
        }
        if tab?.browser?.pageEditor === self { tab?.browser?.pageEditor = nil }
    }

    private func script(_ action: SummitEditAction, withoutUndo: Bool = false) -> String {
        SummitPageEdit.script(action, find: query, replacement: replacement, matchCase: matchCase,
                              wholeWord: wholeWord, withoutUndo: withoutUndo)
    }

    func start(_ action: SummitEditAction, continuing: Bool = false, withoutUndo: Bool = false) {
        guard current, !busy, action == .start || ready else { return }
        job?.cancel()
        seconds = 0
        if !continuing && (action == .replace || action == .replaceAll || action == .undoAll) {
            replaced = 0
            canUndo = false
        }
        busy = action != .count
        job = Task {
            if action == .count { try? await Task.sleep(for: .milliseconds(100)) }
            defer { if !Task.isCancelled { busy = false } }
            while current, !Task.isCancelled, let web = tab?.existingView {
                let code = script(action, withoutUndo: withoutUndo)
                let value = try? await web.evaluateJavaScript(code,
                                                             in: nil, contentWorld: Self.world)
                guard !Task.isCancelled, current else { return }
                guard let json = value as? String, let result = SummitPageEdit(result: json) else {
                    status = "Couldn’t check this field."
                    ready = false
                    return
                }
                status = result.status
                if action == .start { ready = result.ready }
                guard result.ready else { return }
                if action == .start {
                    query = result.selection
                    if !query.isEmpty { status = "" }
                }
                replaced += result.replaced
                if action == .replaceAll && replaced > 0 { canUndo = !withoutUndo }
                if result.askBeforeContinuing {
                    seconds = max(1, result.seconds)
                    return
                }
                if !result.moreSteps { return }
                try? await Task.sleep(for: .milliseconds(20))
            }
        }
    }

    func stop() {
        job?.cancel()
        busy = false
        seconds = 0
        start(.count)
    }
}

struct ReplaceBar: View {
    @ObservedObject var editor: PageEditor
    @FocusState private var focused: Bool
    var body: some View {
        VStack(spacing: 6) {
            HStack {
                TextField("Find in field", text: $editor.query)
                    .focused($focused)
                    .onSubmit {
                        if !editor.query.isEmpty { editor.start(Browser.actionModifiers.contains(.shift) ? .previous : .next) }
                    }
                TextField("Replace with", text: $editor.replacement)
                    .onSubmit { if !editor.query.isEmpty { editor.start(.replace) } }
                HStack {
                    Button("Previous", systemImage: "chevron.up") { editor.start(.previous) }
                    Button("Next", systemImage: "chevron.down") { editor.start(.next) }
                }.labelStyle(.iconOnly).disabled(editor.query.isEmpty)
                Button("Replace") { editor.start(.replace) }.disabled(editor.query.isEmpty)
                Button("Replace All") { editor.start(.replaceAll) }.disabled(editor.query.isEmpty)
            }.disabled(!editor.ready || editor.busy || editor.seconds > 0)
            HStack {
                Group {
                    Toggle("Match Case", isOn: $editor.matchCase)
                    Toggle("Whole Words", isOn: $editor.wholeWord)
                }.disabled(editor.busy || !editor.ready || editor.seconds > 0)
                Spacer()
                if editor.replaced > 0 { Text("Replaced \(editor.replaced)") }
                if editor.canUndo && !editor.busy && editor.seconds == 0 {
                    Button("Undo") { editor.start(.undoAll) }
                }
                Text(editor.status).foregroundStyle(.secondary).lineLimit(2).help(editor.status)
                if editor.busy { ProgressView().controlSize(.small) }
                Button("Done") { editor.close() }.keyboardShortcut(.cancelAction)
            }
            if editor.seconds > 0 {
                HStack {
                    Text("About \(editor.seconds) seconds left with Undo.")
                    Button("Stop") { editor.stop() }
                    Button("Continue") { editor.start(.replaceAll, continuing: true) }
                    Button("Continue Without Undo") {
                        editor.start(.replaceAll, continuing: true, withoutUndo: true)
                    }
                }
            }
        }
        .textFieldStyle(.roundedBorder).padding(8)
        .onChange(of: editor.ready) { _, ready in focused = ready }
        .onChange(of: editor.query) { _, _ in editor.start(.count) }
        .onChange(of: editor.matchCase) { _, _ in editor.start(.count) }
        .onChange(of: editor.wholeWord) { _, _ in editor.start(.count) }
    }
}

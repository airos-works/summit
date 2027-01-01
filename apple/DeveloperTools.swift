import SwiftUI
import WebKit

extension Tab {
    enum DeveloperAction { case source, tools, console, pick }

    var canInspect: Bool {
        guard !hidden, !reader, failure == nil, browser?.active === self,
              let web = existingView, let url = web.url, url.isWeb,
              !SummitCore.isSyncAuthorization(url.absoluteString),
              !SummitCore.isSyncAuthorization(address) else { return false }
        return true
    }

    func inspect(_ action: DeveloperAction) {
        guard canInspect, let web = existingView, let inspector = web.summitInspector else { return }
        // Enable the local frontend on demand. Do not enable remote
        // inspection or make the page inspectable by another application.
        usedInspector = true
        web.configuration.preferences.summitDeveloperExtras(true)
        switch action {
        case .tools: inspector.show()
        case .console: inspector.showConsole()
        case .pick: inspector.toggleElementSelection()
        case .source:
            // Use the loaded main resource, even for a POST. Reissuing
            // the request or serializing the live DOM can change the text.
            guard canExport, let frame = web.summitMainFrame else { return }
            inspector.showSource(frame)
        }
    }
}

struct DeveloperActions: View {
    @ObservedObject var tab: Tab
    var body: some View {
        Group {
            Button("View Page Source") { tab.inspect(.source) }
                .keyboardShortcut("u").disabled(!tab.canExport)
            Button("Developer Tools") { tab.inspect(.tools) }
                .keyboardShortcut("i", modifiers: [.command, .shift])
            Button("Show JavaScript Console") { tab.inspect(.console) }
                .keyboardShortcut("j", modifiers: [.command, .option])
            Button("Select Element") { tab.inspect(.pick) }
                .keyboardShortcut("i", modifiers: [.command, .option])
        }.disabled(!tab.canInspect)
        Divider()
        Button(tab.viewport == nil ? "Enter Responsive Design Mode" : "Exit Responsive Design Mode") {
            tab.toggleViewport()
        }
        .keyboardShortcut("r", modifiers: [.command, .option])
        .disabled(tab.viewport == nil && !tab.canEnterViewport)
    }
}

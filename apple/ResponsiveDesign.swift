import SwiftUI
import WebKit

extension Tab {
    var canEnterViewport: Bool { canInspect && !loading && browser?.captureMode == nil }

    func toggleViewport() {
        if viewport != nil { applyViewport(nil) }
        else if canEnterViewport { applyViewport(browser?.lastViewport) }
    }

    func applyViewport(_ next: SummitViewport?) {
        guard let browser, browser.active === self, let web = existingView else { return }
        let oldAgent = viewport?.userAgent
        viewport = next
        if let next { browser.lastViewport = next }
        guard next?.userAgent != oldAgent else { return }
        web.customUserAgent = next?.userAgent
        // Keep the current document for dimension-only changes. Never
        // repeat a form submission to apply a different browser identity.
        if failure == nil { reloadAfterSettingChange() }
    }
}

struct ResponsiveBar: View {
    @ObservedObject var tab: Tab
    let viewport: SummitViewport
    let web: WKWebView
    private static let devices = SummitViewport.devices()
    private static let agents = SummitViewport.agents()
    @State private var width = ""
    @State private var height = ""
    @State private var shown = CGSize.zero
    @Environment(\.displayScale) private var scale

    private func refresh() {
        width = String(viewport.width)
        height = String(viewport.height)
    }

    private func submit() {
        guard let w = Int32(width), let h = Int32(height) else { refresh(); return }
        tab.applyViewport(viewport.sized(w, h))
    }

    var body: some View {
        HStack(spacing: 8) {
            ScrollView(.horizontal) {
                HStack(spacing: 8) {
                    Picker("Device", selection: Binding(get: { viewport.device }, set: {
                        tab.applyViewport(viewport.choosingDevice($0))
                    })) {
                        ForEach(Self.devices.indices, id: \.self) { Text(Self.devices[$0]).tag($0) }
                        Text("Custom").tag(-1)
                    }.labelsHidden().fixedSize()
                    TextField("Width", text: $width).accessibilityLabel("Viewport width").frame(width: 54)
                    Text("×")
                    TextField("Height", text: $height).accessibilityLabel("Viewport height").frame(width: 54)
                    Button("Rotate", systemImage: "rotate.right") {
                        tab.applyViewport(viewport.sized(Int32(viewport.height), Int32(viewport.width)))
                    }.labelStyle(.iconOnly).help("Rotate")
                    Picker("User agent", selection: Binding(get: { viewport.agent }, set: {
                        tab.applyViewport(viewport.choosingAgent($0))
                    })) {
                        ForEach(Self.agents.indices, id: \.self) { Text(Self.agents[$0]).tag($0) }
                    }.fixedSize()
                    Text("@\(scale, format: .number)×").foregroundStyle(.secondary)
                    if shown.width > 0 && (Int(shown.width) < viewport.width || Int(shown.height) < viewport.height) {
                        Text("Available \(Int(shown.width)) × \(Int(shown.height))")
                    }
                }
                .padding(.vertical, 5)
                .onSubmit(submit)
                .disabled(tab.loading)
            }.fixedSize(horizontal: false, vertical: true)
            Button("Exit") { tab.applyViewport(nil) }
        }
        .padding(.horizontal, 12)
        .background(.bar)
        .onChange(of: viewport, initial: true) { refresh(); shown = web.bounds.size }
        .onReceive(NotificationCenter.default.publisher(for: NSView.frameDidChangeNotification, object: web)) { _ in
            shown = web.bounds.size
        }
    }
}

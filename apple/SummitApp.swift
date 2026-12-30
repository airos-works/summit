import SwiftUI
import WebKit
#if os(macOS)
import MachO

// dyld can load a system dependency if a development framework is
// incomplete. Check the actual images before opening any profile.
private func matchingFrameworks() -> Bool {
    let root = Bundle(for: WKWebView.self).bundleURL.deletingLastPathComponent().resolvingSymlinksInPath()
    let required: Set<String> = ["JavaScriptCore", "WebCore", "WebKit"]
    var found = Set<String>()
    for index in 0..<_dyld_image_count() {
        guard let image = _dyld_get_image_name(index) else { continue }
        let url = URL(fileURLWithPath: String(cString: image))
        let name = url.lastPathComponent
        guard required.contains(name) else { continue }
        let local = root.appending(path: name + ".framework").appending(path: name)
        guard url.resolvingSymlinksInPath().path == local.resolvingSymlinksInPath().path else { return false }
        found.insert(name)
    }
    return found == required
}
#endif

@main
struct SummitApp: App {

    #if os(macOS)
    init() {
        let selector = NSSelectorFromString("summitEngineIdentity")
        guard let expected = Bundle.main.object(forInfoDictionaryKey: "SummitEngineIdentity") as? String,
              expected.count == 64, WKWebView.responds(to: selector),
              let actual = WKWebView.perform(selector)?.takeUnretainedValue() as? String,
              actual == expected, matchingFrameworks() else {
            fputs("Summit needs matching patched WebKit. Launch with tools/apple/run.sh.\n", stderr)
            exit(78)
        }
    }

    #endif

    var body: some Scene {
        #if os(macOS)
        WindowGroup("Summit", id: "browser") { BrowserScene() }
            .defaultSize(width: 1220, height: 820)
            .commands { BrowserCommands() }
            // Summit restores the regular windows saved in the profile.
            .restorationBehavior(.disabled)
            .defaultLaunchBehavior(.presented)
        #else
        WindowGroup { BrowserScene() }
            .commands { BrowserCommands() }
        #endif
    }

}

private struct BrowserScene: View {
    @StateObject private var browser = Browser()
    @Environment(\.scenePhase) private var phase
    @Environment(\.openWindow) private var openWindow
    var body: some View {
        BrowserView(browser: browser)
            .focusedSceneObject(browser)
            #if os(macOS)
            .frame(minWidth: 690, minHeight: 430)
            .onReceive(NotificationCenter.default.publisher(for: NSWindow.didBecomeKeyNotification)) { note in
                // The shared session restores the browser windows, including
                // the selected tab. Never restore a private window via AppKit.
                if let window = note.object as? NSWindow, window.canBecomeMain {
                    window.isRestorable = false
                }
            }
            .onAppear {
                for _ in 0..<browser.remainingWindows() { openWindow(id: "browser") }
            }
            .onDisappear { browser.detach() }
            .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
                browser.flush()
            }
            #endif
            .onChange(of: phase) { _, value in
                if value != .active { browser.flush() }
                if #available(macOS 15.4, iOS 18.4, *), value == .active {
                    browser.extensions.focus(browser)
                }
            }
    }
}

#if DEBUG
let smokeProfileURL = URL.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)
#endif

@MainActor
func openProfile() -> SummitCore {
    let root = URL.applicationSupportDirectory
    #if DEBUG
    if CommandLine.arguments.contains("--summit-smoke") || CommandLine.arguments.contains("--summit-check-playback") {
        return SummitCore(folder: smokeProfileURL)
    }
    #endif
    return SummitCore(folder: root.appending(path: "works.airos.summit", directoryHint: .isDirectory))
}

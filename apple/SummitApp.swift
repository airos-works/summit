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
        // Summit controls tab grouping and window merges, including privacy boundaries.
        NSWindow.allowsAutomaticWindowTabbing = false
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
        WindowGroup("Summit", id: "browser", for: WindowRequest.self) { request in
            BrowserScene(request: request.wrappedValue)
        }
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

// SwiftUI identifies a new window by a unique request. The request carries
// only process-local IDs, never a page, URL or private browsing history.
struct WindowRequest: Codable, Hashable {
    var id = UUID()
    var tab: UUID?
    var hidden = false
    var small = false
    var focusAddress = false

    #if os(macOS)
    // WebKit needs the configured child view synchronously, before
    // SwiftUI attaches the window. Keep it out of the Codable request.
    @MainActor private static var pending = [UUID: Browser]()

    @MainActor func stage(_ browser: Browser) {
        Self.pending[id] = browser
        Task { @MainActor [id] in
            try? await Task.sleep(for: .seconds(30))
            Self.pending.removeValue(forKey: id)?.detach()
        }
    }

    @MainActor static func browser(for request: WindowRequest?) -> Browser {
        if let request, let browser = pending.removeValue(forKey: request.id) { return browser }
        return Browser(restore: request == nil, hidden: request?.hidden ?? false, small: request?.small ?? false)
    }
    #endif
}

private struct BrowserScene: View {
    let request: WindowRequest?
    @StateObject private var browser: Browser
    init(request: WindowRequest? = nil) {
        self.request = request
        #if os(macOS)
        _browser = StateObject(wrappedValue: WindowRequest.browser(for: request))
        #else
        _browser = StateObject(wrappedValue: Browser(restore: true, hidden: false))
        #endif
    }
    @Environment(\.scenePhase) private var phase
    @Environment(\.openWindow) private var openWindow
    var body: some View {
        BrowserView(browser: browser)
            .focusedSceneObject(browser)
            #if os(macOS)
            .frame(minWidth: browser.smallWindow ? 480 : 690, minHeight: browser.smallWindow ? 300 : 430)
            .background(WindowAnchor(browser: browser, request: request).frame(width: 0, height: 0))
            .onReceive(NotificationCenter.default.publisher(for: NSWindow.didBecomeKeyNotification)) { note in
                if browser.smallWindow { browser.applyWindowLevel() }
                if let window = note.object as? NSWindow, window === browser.nativeWindow {
                    browser.objectWillChange.send()
                }
            }
            .onReceive(NotificationCenter.default.publisher(for: NSApplication.didResignActiveNotification)) { _ in
                if browser.smallWindow { browser.applyWindowLevel() }
            }
            .onAppear {
                browser.requestWindow = { [openWindow] request in openWindow(id: "browser", value: request) }
                for _ in 0..<browser.remainingWindows() { openWindow(id: "browser") }
            }
            .onDisappear { browser.detach() }
            .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
                browser.flush()
            }
            #endif
            .onChange(of: phase) { _, value in
                if value != .active { browser.flush() }
                if value == .background || (value != .active && browser.active.hidden) { browser.stopReading() }
                if #available(macOS 15.4, iOS 18.4, *), value == .active {
                    browser.extensions.focus(browser.privateWindow ? nil : browser)
                }
            }
    }
}

let smokeProfileURL = URL.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)

// Also allow an optimized test build to use a fresh profile without
// compiling the debug-only smoke harness or the playback observer.
let usesTestProfile: Bool = {
    #if DEBUG || SUMMIT_TEST_PROFILE
    if CommandLine.arguments.contains("--summit-test-profile") { return true }
    #endif
    #if DEBUG
    return CommandLine.arguments.contains("--summit-smoke") || CommandLine.arguments.contains("--summit-check-playback")
    #else
    return false
    #endif
}()

@MainActor
func openProfile() -> SummitCore {
    let root = URL.applicationSupportDirectory
    if usesTestProfile { return SummitCore(folder: smokeProfileURL) }
    return SummitCore(folder: root.appending(path: "works.airos.summit", directoryHint: .isDirectory))
}

#if os(macOS)
private struct WindowAnchor: NSViewRepresentable {
    @ObservedObject var browser: Browser
    let request: WindowRequest?

    final class Anchor: NSView {
        weak var browser: Browser?
        var request: WindowRequest?
        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            guard let browser, let window else { return }
            window.isRestorable = false
            guard browser.nativeWindow !== window else { return }
            browser.nativeWindow = window
            // Attach only once the destination actually exists. The source
            // keeps the page if a window could not be opened.
            Task { @MainActor [weak browser, weak window, request] in
                guard let browser, let window, browser.nativeWindow === window else { return }
                browser.windowReady(request)
            }
        }
    }

    func makeNSView(context: Context) -> Anchor {
        let anchor = Anchor()
        anchor.browser = browser
        anchor.request = request
        return anchor
    }
    func updateNSView(_ anchor: Anchor, context: Context) {}
}
#endif

import AppKit
import WebKit

extension Browser {
    private static var placement = 0

    func positionSmallWindow() {
        guard let window = nativeWindow, let display = (window.screen ?? NSScreen.main)?.visibleFrame else { return }
        let width = min(760, display.width - 40)
        let height = min(620, display.height - 80)
        let step = CGFloat(Self.placement % 6) * 24
        Self.placement += 1
        let x = min(display.maxX - width, floor(display.midX - width / 2) + step)
        let y = max(display.minY, floor(display.maxY - (display.height - height) / 3) - height - step)
        window.setFrame(NSRect(x: x, y: y, width: width, height: height), display: true)
        applyWindowLevel()
    }

    func applyWindowLevel() {
        guard smallWindow, let window = nativeWindow else { return }
        // Keep Summit's sheets and file panels accessible even when
        // other applications' windows should stay behind this page.
        let other = NSApp.keyWindow
        let panel = NSApp.isActive && other != nil &&
            !BrowserProfile.shared.browsers.contains { $0.nativeWindow === other }
        window.level = keptAbove && !panel ? .floating : .normal
        if keptAbove { window.collectionBehavior.insert(.canJoinAllSpaces) }
        else { window.collectionBehavior.remove(.canJoinAllSpaces) }
    }

    func bringForward() {
        nativeWindow?.deminiaturize(nil)
        nativeWindow?.makeKeyAndOrderFront(nil)
    }

    func mainWindow(hidden: Bool) -> Browser? {
        let candidates = BrowserProfile.shared.browsers.filter {
            !$0.smallWindow && $0 !== self && $0.active?.hidden == hidden && !$0.tabs.isEmpty &&
                $0.panel == nil && $0.nativeWindow?.attachedSheet == nil
        }
        for window in NSApp.orderedWindows {
            if let result = candidates.first(where: { $0.nativeWindow === window }) { return result }
        }
        // Include minimized and not-yet-attached windows. A folder can
        // open several tabs before SwiftUI has shown the first one.
        return candidates.first
    }

    func launchWindow(small: Bool, hidden: Bool, configuration: WKWebViewConfiguration? = nil) -> Browser {
        let request = WindowRequest(hidden: hidden, small: small, focusAddress: configuration == nil)
        let child = Browser(restore: false, hidden: hidden, small: small, configuration: configuration)
        child.requestWindow = requestWindow
        request.stage(child)
        requestWindow?(request)
        return child
    }

    @discardableResult
    func openSmallWindow(url: URL? = nil, configuration: WKWebViewConfiguration? = nil) -> Browser {
        let child = launchWindow(small: true, hidden: active.hidden, configuration: configuration)
        child.active.space = active.space
        child.active.container = active.container
        if let url, url.isWeb, !SummitCore.isSyncAuthorization(url.absoluteString) {
            child.active.open(url.absoluteString)
        }
        return child
    }

    func smallWindowCommand() {
        if !smallWindow {
            openSmallWindow(url: active.page.flatMap { URL(string: $0.address) })
        } else if let main = mainWindow(hidden: active.hidden), main.nativeWindow != nil {
            if !transfer([active], to: main) { notice = "Finish any open dialogs before moving this page." }
        } else {
            // Transfer only when the new window exists. A failed request
            // must leave the live page in this window.
            requestWindow?(WindowRequest(tab: active.dragID, hidden: active.hidden))
        }
    }
}

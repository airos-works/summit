import SwiftUI

enum ChromeEdge { case top, side }

// Keep the tracking area behind the web views so a click or drag at the
// edge still goes to the page. Only wake up for an edge dwell or a reveal.
struct ChromePointer: NSViewRepresentable {
    let browser: Browser
    let pageOrigin: CGPoint

    func makeNSView(context: Context) -> TrackingView { TrackingView() }
    func updateNSView(_ view: TrackingView, context: Context) {
        view.browser = browser
        view.pageOrigin = pageOrigin
        if !browser.autoHide { view.stop() }
    }

    final class TrackingView: NSView {
        weak var browser: Browser?
        var pageOrigin = CGPoint.zero
        private var edge: ChromeEdge?
        private var entered = Duration.zero
        private var left: Duration?
        private var timer: Task<Void, Never>?
        private var menus = 0
        private let start = ContinuousClock.now
        private var now: Duration { start.duration(to: .now) }
        override var isFlipped: Bool { true }
        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override init(frame: NSRect) {
            super.init(frame: frame)
            addTrackingArea(NSTrackingArea(rect: .zero, options: [.inVisibleRect, .activeInKeyWindow,
                .mouseMoved, .mouseEnteredAndExited, .enabledDuringMouseDrag], owner: self, userInfo: nil))
            NotificationCenter.default.addObserver(self, selector: #selector(began),
                name: NSMenu.didBeginTrackingNotification, object: nil)
            NotificationCenter.default.addObserver(self, selector: #selector(ended),
                name: NSMenu.didEndTrackingNotification, object: nil)
            NotificationCenter.default.addObserver(self, selector: #selector(resigned),
                name: NSWindow.didResignKeyNotification, object: nil)
        }
        required init?(coder: NSCoder) { nil }
        @objc private func began() { menus += 1 }
        @objc private func ended() { menus = max(0, menus - 1) }
        @objc private func resigned(_ note: Notification) {
            if note.object as? NSWindow === window { edge = nil }
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if window == nil { stop() }
        }
        func stop() {
            timer?.cancel()
            timer = nil
            edge = nil
            left = nil
        }

        override func mouseEntered(with event: NSEvent) { moved(event) }
        override func mouseMoved(with event: NSEvent) { moved(event) }
        override func mouseExited(with event: NSEvent) { edge = nil }
        private func moved(_ event: NSEvent) {
            guard let browser, browser.autoHide else { return }
            let point = convert(event.locationInWindow, from: nil)
            let next = bounds.contains(point) ? browser.edge(at: point) : nil
            if next != edge { edge = next; entered = now }
            guard timer == nil, edge != nil || !browser.revealed.isEmpty else { return }
            timer = Task { [weak self] in
                while !Task.isCancelled {
                    do { try await Task.sleep(for: .milliseconds(40)) } catch { return }
                    guard let self else { return }
                    self.tick()
                }
            }
        }

        private func tick() {
            guard let browser, browser.autoHide, let window else { stop(); return }
            // Use the same event stream for entry and cancellation. The
            // out-of-stream position can already belong to another event.
            if let edge, now - entered >= .milliseconds(120) {
                self.edge = nil
                if edge == .top || (browser.verticalTabs && !browser.focusMode) {
                    browser.revealed.insert(edge)
                }
                left = nil
                return
            }
            if browser.revealed.isEmpty {
                if edge == nil { stop() }
                return
            }
            let point = convert(window.mouseLocationOutsideOfEventStream, from: nil)
            let inside = bounds.contains(point)
            let overTop = browser.showTop && point.y <= max(6, pageOrigin.y)
            let overSide = browser.showSide && point.x <= pageOrigin.x + 2
            if (inside && (overTop || overSide)) || browser.focusAddress || menus > 0
                || window.attachedSheet != nil || NSEvent.pressedMouseButtons != 0 {
                left = nil
                return
            }
            if let left {
                if now - left >= .milliseconds(inside ? 150 : 1000) {
                    browser.revealed.removeAll()
                    stop()
                }
            } else { left = now }
        }
    }
}

extension Browser {
    func edge(at point: CGPoint) -> ChromeEdge? {
        guard autoHide, point.y >= 0, point.x >= 0 else { return nil }
        if point.y < 6 && !showTop { return .top }
        if point.x < 6 && verticalTabs && !focusMode && !showSide { return .side }
        return nil
    }
}

import UIKit
import WebKit

// Follow WebKit's own scroll gesture. Don't take its scroll delegate or
// install a recognizer that competes with links, selection or page scripts.
@MainActor
final class PullToReload: NSObject {
    private weak var tab: Tab?
    private weak var web: WKWebView?
    private var drag: UUID?
    private var origin: CGPoint?
    private var ready = false
    private var check: Task<Void, Never>?
    private let sign = UIImageView()

    init(_ tab: Tab, in web: WKWebView) {
        self.tab = tab
        self.web = web
        super.init()
        sign.isUserInteractionEnabled = false
        sign.backgroundColor = .secondarySystemBackground
        sign.contentMode = .center
        sign.bounds.size = CGSize(width: 40, height: 40)
        sign.layer.cornerRadius = 20
        sign.layer.shadowOpacity = 0.15
        sign.layer.shadowRadius = 3
        sign.layer.shadowOffset = CGSize(width: 0, height: 1)
        web.scrollView.panGestureRecognizer.addTarget(self, action: #selector(pan(_:)))
    }

    func detach() {
        web?.scrollView.panGestureRecognizer.removeTarget(self, action: #selector(pan(_:)))
        cancel()
        web = nil
    }

    func cancel() {
        check?.cancel()
        check = nil
        drag = nil
        origin = nil
        ready = false
        sign.removeFromSuperview()
    }

    private func current(_ document: UUID) -> Bool {
        guard let tab, let web, tab.existingView === web, tab.document == document,
              let browser = tab.browser, browser.active === tab, browser.panel == nil,
              !browser.focusAddress, !browser.finding, browser.resend == nil,
              tab.dialog == nil, tab.fieldPrompt == nil, !tab.reader, tab.failure == nil,
              web.window != nil, !web.scrollView.isZooming, !web.scrollView.isZoomBouncing,
              web.url?.isWeb == true else { return false }
        return browser.core.mayPull(inFullScreen: web.fullscreenState != .notInFullscreen,
                                    selecting: false, loading: tab.loading || web.isLoading)
    }

    @objc private func pan(_ gesture: UIPanGestureRecognizer) {
        guard let web, let tab else { cancel(); return }
        let scroll = web.scrollView
        let translation = gesture.translation(in: web)
        let top = scroll.contentOffset.y + scroll.adjustedContentInset.top
        if gesture.state == .began {
            cancel()
            guard gesture.numberOfTouches == 1, top <= 0, translation.y > abs(translation.x),
                  current(tab.document) else { return }
            drag = tab.document
            let point = gesture.location(in: web)
            origin = CGPoint(x: point.x - translation.x, y: point.y - translation.y)
        }
        guard let document = drag else { return }
        guard current(document), gesture.numberOfTouches <= 1, top <= 0,
              translation.y > abs(translation.x) else { cancel(); return }
        switch gesture.state {
        case .began, .changed:
            // Only count a gesture if the root scroller is actually bouncing.
            let y = SummitCore.pullSign(translation.y)
            ready = top < 0 && SummitCore.pullReloads(translation.y)
            guard y > 0, top < 0 else { sign.removeFromSuperview(); return }
            sign.image = UIImage(systemName: ready ? "arrow.clockwise" : "arrow.down")
            sign.tintColor = ready ? web.tintColor : .secondaryLabel
            sign.center = CGPoint(x: web.bounds.midX, y: scroll.adjustedContentInset.top + y - 22)
            if sign.superview == nil { web.addSubview(sign) }
        case .ended:
            let complete = ready && top < 0 && SummitCore.pullReloads(translation.y)
            let point = origin
            cancel()
            if complete, let point { check = Task { [weak self] in await self?.finish(document, at: point) } }
        default:
            cancel()
        }
    }

    // Validate the page again after the finger lifts. If WebKit cannot
    // answer or the document changes, leave the page alone.
    func finish(_ document: UUID, at point: CGPoint? = nil) async {
        guard current(document), let web, let tab else { return }
        let origin = point ?? CGPoint(x: web.bounds.midX, y: web.bounds.midY)
        let result = try? await web.callAsyncJavaScript("""
            const selected = document.getSelection();
            if (selected && !selected.isCollapsed) return 'skip';
            const focused = document.activeElement;
            if (focused && focused.selectionStart != null && focused.selectionStart !== focused.selectionEnd) return 'skip';
            const view = window.visualViewport;
            let node = document.elementFromPoint(x * (view?.width || innerWidth), y * (view?.height || innerHeight));
            if (!node || getComputedStyle(document.documentElement).overscrollBehaviorY !== 'auto') return 'skip';
            for (; node; node = node.parentElement) {
                const style = getComputedStyle(node);
                if (node.matches('iframe,frame,object,embed')) return 'skip';
                if (!/^(auto|manipulation)$/.test(style.touchAction) && !style.touchAction.split(' ').includes('pan-y')) return 'skip';
                if (node === document.documentElement || node === document.body || /(auto|scroll)/.test(style.overflowY)) {
                    if (node.scrollTop > 0 || style.overscrollBehaviorY !== 'auto') return 'skip';
                }
            }
            if (document.fullscreenElement || window.scrollY > 0) return 'skip';
            if (document.designMode === 'on' || document.querySelector('[contenteditable]:not([contenteditable="false"])')
                || Array.from(document.querySelectorAll('input[type=file]')).some(field => field.files.length)) return 'ask';
            return \(SummitCore.editedFormScript()) ? 'ask' : 'reload';
            """, arguments: ["x": origin.x / max(1, web.bounds.width), "y": origin.y / max(1, web.bounds.height)],
            in: nil, contentWorld: .defaultClient)
        guard !Task.isCancelled, current(document), let action = result as? String else { return }
        if action == "reload" { tab.reload() }
        else if action == "ask" {
            tab.dialog = WebDialog(host: "Reload this page?", text: "You may lose changes you made to a form.",
                                   prompt: nil, cancellable: true, confirm: "Reload") { [weak self, weak tab] answer in
                if answer != nil, self?.current(document) == true { tab?.reload() }
            }
        }
    }
}

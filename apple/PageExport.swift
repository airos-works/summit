import SwiftUI
import UniformTypeIdentifiers
import WebKit

enum PageFormat: String, CaseIterable {
    case archive = "webarchive", html, txt, pdf
    var name: String {
        switch self {
        case .archive: "Web Archive"
        case .html: "HTML (current document)"
        case .txt: "Plain Text"
        case .pdf: "PDF"
        }
    }
    var type: UTType {
        switch self {
        case .archive: UTType(filenameExtension: rawValue) ?? .data
        case .html: .html
        case .txt: UTType(filenameExtension: "txt") ?? .plainText
        case .pdf: .pdf
        }
    }
}

// Keep the save panel's file type and its suggested suffix together. A
// page-provided title supplies a leaf name, never a destination path.
@MainActor
private final class PageSavePanel: NSObject {
    let panel = NSSavePanel()
    private let choices = NSPopUpButton()
    private(set) var format: PageFormat

    init(title: String, format: PageFormat) {
        self.format = format
        super.init()
        panel.title = format == .pdf ? "Save as PDF" : "Save Page As"
        panel.canCreateDirectories = true
        panel.directoryURL = .downloadsDirectory
        panel.allowedContentTypes = [format.type]
        let cleaned = title.components(separatedBy: CharacterSet(charactersIn: "/:\\")
            .union(.controlCharacters)).joined(separator: "-")
            .trimmingCharacters(in: CharacterSet.whitespacesAndNewlines.union(CharacterSet(charactersIn: ".")))
        let name = (cleaned.isEmpty ? "Page" : cleaned) + "." + format.rawValue
        panel.nameFieldStringValue = SummitCore.filename(name, number: 1)
        if format != .pdf {
            choices.addItems(withTitles: PageFormat.allCases.map(\.name))
            choices.selectItem(withTitle: format.name)
            choices.target = self
            choices.action = #selector(changeFormat)
            let stack = NSStackView(views: [NSTextField(labelWithString: "Format"), choices])
            stack.edgeInsets = NSEdgeInsets(top: 4, left: 8, bottom: 8, right: 8)
            stack.setFrameSize(stack.fittingSize)
            panel.accessoryView = stack
        }
    }

    @objc private func changeFormat() {
        guard PageFormat.allCases.indices.contains(choices.indexOfSelectedItem) else { return }
        let previous = panel.nameFieldStringValue
        let suffix = "." + format.rawValue
        let base = previous.lowercased().hasSuffix(suffix) ? String(previous.dropLast(suffix.count)) : previous
        format = PageFormat.allCases[choices.indexOfSelectedItem]
        panel.allowedContentTypes = [format.type]
        panel.nameFieldStringValue = base + "." + format.rawValue
    }
}

extension Tab {
    var canExport: Bool {
        guard let page, !SummitCore.isSyncAuthorization(page.address), let web = existingView,
              !loading, !web.isLoading, failure == nil, browser?.active === self else { return false }
        return reader || web.url?.absoluteString == page.address
    }

    func exportPage(_ format: PageFormat) async throws -> Data {
        guard canExport, let web = existingView else { throw CocoaError(.fileReadUnknown) }
        let generation = document
        let location = web.url
        let bytes: Data
        switch format {
        case .pdf: bytes = try await web.pdf()
        case .archive:
            bytes = try await withCheckedThrowingContinuation { continuation in
                web.createWebArchiveData { continuation.resume(with: $0) }
            }
        case .html, .txt:
            // Encode the current DOM without touching the displayed document.
            let code = format == .txt ? "document.body.innerText" : """
                (() => {
                    const root = document.documentElement.cloneNode(true);
                    root.querySelectorAll('meta[charset],meta[http-equiv="content-type" i]').forEach(m => m.remove());
                    const meta = document.createElement('meta');
                    meta.setAttribute('charset', 'utf-8');
                    root.querySelector('head')?.prepend(meta);
                    return '<!doctype html>\\n' + root.outerHTML;
                })()
                """
            guard let text = try await web.evaluateJavaScript(code, in: nil, contentWorld: .defaultClient) as? String
                else { throw CocoaError(.fileReadUnknown) }
            bytes = Data(text.utf8)
        }
        guard !Task.isCancelled, generation == document, existingView === web, web.url == location, canExport,
              format == .txt || !bytes.isEmpty else { throw CocoaError(.userCancelled) }
        return bytes
    }

    func savePage(as format: PageFormat) {
        guard canExport, let browser, let window = browser.nativeWindow, window.attachedSheet == nil else { return }
        let generation = document
        let location = address
        let sheet = PageSavePanel(title: label, format: format)
        sheet.panel.beginSheetModal(for: window) { result in
            guard result == .OK, let url = sheet.panel.url else { return }
            Task { @MainActor in
                do {
                    guard self.browser === browser, self.document == generation, self.address == location,
                          self.canExport else { throw CocoaError(.userCancelled) }
                    let bytes = try await self.exportPage(sheet.format)
                    try await Task.detached(priority: .utility) { try bytes.write(to: url, options: .atomic) }.value
                } catch {
                    if browser.active === self {
                        browser.notice = "Couldn’t save the page. " + error.localizedDescription
                    }
                }
            }
        }
    }

    func sharePage(email: Bool) {
        guard let page, !SummitCore.isSyncAuthorization(page.address), let browser, let web = existingView,
              let url = URL(string: browser.core.share(page.address, privateMode: hidden)) else { return }
        if email {
            guard let service = NSSharingService(named: .composeEmail), service.canPerform(withItems: [url]) else {
                browser.notice = "No email service is available."
                return
            }
            // A page may use its original URL as its title.
            service.subject = label == page.address ? url.absoluteString : label
            service.perform(withItems: [url])
        } else {
            let picker = NSSharingServicePicker(items: [url])
            let anchor = NSRect(x: web.bounds.midX, y: web.isFlipped ? web.bounds.minY : web.bounds.maxY, width: 1, height: 1)
            picker.show(relativeTo: anchor, of: web, preferredEdge: .minY)
        }
    }
}

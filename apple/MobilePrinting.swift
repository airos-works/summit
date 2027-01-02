import SwiftUI
import UniformTypeIdentifiers
import WebKit

struct PrintActions: View {
    @ObservedObject var tab: Tab
    var body: some View {
        Group {
            if UIPrintInteractionController.isPrintingAvailable {
                Button("Print…", systemImage: "printer") { MobilePrintJob.begin(tab, save: false) }
                    .keyboardShortcut("p")
            }
            Button("Save as PDF…", systemImage: "doc.richtext") { MobilePrintJob.begin(tab, save: true) }
                .keyboardShortcut("s", modifiers: [.command, .shift])
        }.disabled(!tab.canExport)
    }
}

struct PrintedPDF: FileDocument {
    static var readableContentTypes: [UTType] { [.pdf] }
    let name: String
    let data: Data
    init(name: String, data: Data) {
        self.name = name
        self.data = data
    }
    init(configuration: ReadConfiguration) throws {
        guard let bytes = configuration.file.regularFileContents else { throw CocoaError(.fileReadCorruptFile) }
        name = configuration.file.preferredFilename ?? "Page.pdf"
        data = bytes
    }
    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

struct PrintExport: ViewModifier {
    @ObservedObject var browser: Browser
    func body(content: Content) -> some View {
        content.fileExporter(isPresented: Binding(get: { browser.printedPDF != nil },
            set: { if !$0 { browser.printedPDF = nil } }), document: browser.printedPDF,
            contentType: .pdf, defaultFilename: browser.printedPDF?.name) { result in
            if case let .failure(error) = result { browser.notice = error.localizedDescription }
        }
    }
}

// Printing uses WebKit's paginated print layout, including @media print
// and forced page breaks. WKWebView.pdf() produces a continuous snapshot.
private final class PaperRenderer: UIPrintPageRenderer {
    private let bounds: CGRect
    override var paperRect: CGRect { bounds }
    override var printableRect: CGRect { bounds.insetBy(dx: 36, dy: 36) }
    init(size: CGSize) {
        bounds = CGRect(origin: .zero, size: size)
        super.init()
    }
}

@MainActor
final class MobilePrintJob: NSObject, UIPrintInteractionControllerDelegate {
    // UIKit has one print controller even when Summit has several scenes.
    private static var current: MobilePrintJob?
    private static var lastDismissal: ContinuousClock.Instant?
    #if DEBUG
    static var inspectPreview: ((UIPrintInteractionController, CGSize) -> Void)?
    #endif
    private weak var tab: Tab?
    private let document: UUID
    private let location: URL?
    private let title: String
    private var paper: CGSize = .zero
    private var waiting = true
    private var controller: UIPrintInteractionController?

    static func jobName(_ tab: Tab) -> String {
        if tab.hidden { return "Private page" }
        let cleaned = tab.title.components(separatedBy: CharacterSet(charactersIn: "/:\\")
            .union(.controlCharacters)).joined(separator: "-")
            .trimmingCharacters(in: CharacterSet.whitespacesAndNewlines.union(CharacterSet(charactersIn: ".")))
        return cleaned.isEmpty ? "Page" : String(cleaned.prefix(100))
    }

    private init(_ tab: Tab, web: WKWebView) {
        self.tab = tab
        document = tab.document
        location = web.url
        title = Self.jobName(tab)
    }

    private static func allowed(_ tab: Tab) -> Bool {
        guard let browser = tab.browser, tab.canExport, browser.panel == nil,
              browser.extensionPopup == nil, browser.printedPDF == nil,
              browser.resend == nil, tab.dialog == nil, tab.fieldPrompt == nil,
              let window = tab.existingView?.window, window.isKeyWindow,
              window.windowScene?.activationState == .foregroundActive else { return false }
        return true
    }

    static func begin(_ tab: Tab, save: Bool, fromPage: Bool = false) {
        guard current == nil, allowed(tab), let web = tab.existingView,
              save || UIPrintInteractionController.isPrintingAvailable else { return }
        if fromPage, let lastDismissal, lastDismissal.duration(to: .now) < .seconds(2) {
            // Like Android, require two quiet seconds after the last request.
            Self.lastDismissal = .now
            return
        }
        let job = MobilePrintJob(tab, web: web)
        current = job
        // Use the same CSSOM query and sheet dimensions as the Android port.
        web.evaluateJavaScript(SummitCore.paperScript(), in: nil, in: .defaultClient) { [weak job] result in
            job?.prepare((try? result.get()) as? String ?? "", save: save)
        }
        Task { [weak job] in
            try? await Task.sleep(for: .milliseconds(1500))
            job?.prepare("", save: save)
        }
    }

    private func prepare(_ hint: String, save: Bool) {
        guard Self.current === self, waiting else { return }
        waiting = false
        guard let tab, let web = tab.existingView, let browser = tab.browser, Self.allowed(tab),
              document == tab.document, web.url == location else { finish(); return }
        let letter = ["US", "CA", "MX", "PH"].contains(Locale.current.region?.identifier ?? "")
        let fallback = letter ? CGSize(width: 612, height: 792) : CGSize(width: 595.5, height: 842.25)
        paper = SummitCore.paperSize(hint, fallback: fallback)
        if paper.width <= 72 || paper.height <= 72 { paper = fallback }
        if save {
            defer { finish() }
            let bytes = Self.pdf(web, size: paper)
            guard Self.current === self, tab.existingView === web, document == tab.document,
                  web.url == location, Self.allowed(tab) else { return }
            guard let bytes else { browser.notice = "Couldn’t prepare this page as a PDF."; return }
            browser.printedPDF = PrintedPDF(name: SummitCore.filename(title + ".pdf", number: 1), data: bytes)
            return
        }
        let print = UIPrintInteractionController.shared
        controller = print
        let info = UIPrintInfo(dictionary: nil)
        info.jobName = title
        info.outputType = .general
        info.orientation = paper.width > paper.height ? .landscape : .portrait
        print.printInfo = info
        print.delegate = self
        print.showsPaperSelectionForLoadedPapers = true
        let formatter = web.viewPrintFormatter()
        formatter.perPageContentInsets = UIEdgeInsets(top: 36, left: 36, bottom: 36, right: 36)
        print.printFormatter = formatter
        #if DEBUG
        if let inspect = Self.inspectPreview {
            inspect(print, paper)
            finish()
            return
        }
        #endif
        let completion: UIPrintInteractionController.CompletionHandler = { [weak self] _, _, error in
            guard let self, Self.current === self else { return }
            if let error { self.tab?.browser?.notice = error.localizedDescription }
            self.finish()
        }
        let anchor = CGRect(x: web.bounds.maxX - 24, y: web.bounds.minY, width: 1, height: 1)
        let shown = UIDevice.current.userInterfaceIdiom == .pad
            ? print.present(from: anchor, in: web, animated: true, completionHandler: completion)
            : print.present(animated: true, completionHandler: completion)
        if !shown { finish(); browser.notice = "Couldn’t open the print dialog." }
    }

    static func pdf(_ web: WKWebView, size: CGSize) -> Data? {
        let renderer = PaperRenderer(size: size)
        renderer.addPrintFormatter(web.viewPrintFormatter(), startingAtPageAt: 0)
        let count = renderer.numberOfPages
        guard count > 0 else { return nil }
        renderer.prepare(forDrawingPages: NSRange(location: 0, length: count))
        return UIGraphicsPDFRenderer(bounds: renderer.paperRect).pdfData { context in
            for index in 0..<count {
                context.beginPage()
                renderer.drawPage(at: index, in: renderer.printableRect)
            }
        }
    }

    func printInteractionController(_ printInteractionController: UIPrintInteractionController,
                                    choosePaper paperList: [UIPrintPaper]) -> UIPrintPaper {
        UIPrintPaper.bestPaper(forPageSize: paper, withPapersFrom: paperList)
    }

    func printInteractionControllerParentViewController(_ printInteractionController: UIPrintInteractionController)
        -> UIViewController? { tab?.existingView?.window?.rootViewController }

    static func cancel(_ tab: Tab) {
        tab.printOnFinish = false
        guard let job = current, job.tab === tab else { return }
        job.controller?.dismiss(animated: false)
        job.finish()
    }

    private func finish() {
        guard Self.current === self else { return }
        if let controller {
            controller.delegate = nil
            controller.printFormatter = nil
            controller.printInfo = nil
            Self.lastDismissal = .now
        }
        Self.current = nil
    }
}

// Public WKUIDelegate on iOS has no print callback. A page can request
// the standard dialog for itself, never select a printer or save a file.
@MainActor
final class PagePrintRequest: NSObject, WKScriptMessageHandler {
    private weak var tab: Tab?
    private init(_ tab: Tab) { self.tab = tab }
    static func install(_ controller: WKUserContentController, tab: Tab) {
        controller.add(PagePrintRequest(tab), contentWorld: .page, name: "summitPrint")
        controller.addUserScript(WKUserScript(source: """
            window.print = function print() { window.webkit.messageHandlers.summitPrint.postMessage(null); };
            """, injectionTime: .atDocumentStart, forMainFrameOnly: true, in: .page))
    }
    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage) {
        guard message.frameInfo.isMainFrame, let tab, let web = message.webView,
              web === tab.existingView, web.url?.isWeb == true, !tab.reader,
              tab.browser?.active === tab else { return }
        // A receipt can call print while its images are still loading.
        // Never carry that request into a new document or another tab.
        if web.isLoading || tab.loading {
            tab.printOnFinish = true
            return
        }
        MobilePrintJob.begin(tab, save: false, fromPage: true)
    }
}

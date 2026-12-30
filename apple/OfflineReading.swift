import PDFKit
import SwiftUI
import WebKit

extension Tab {
    @discardableResult
    func saveOffline() async -> Bool {
        guard !hidden, let browser, let page, let web = existingView,
              !web.isLoading, !loading, failure == nil,
              reader || web.url?.absoluteString == page.address,
              !SummitCore.isSyncAuthorization(page.address),
              let id = browser.core.readLater(page),
              let capture = browser.core.beginCopy(id, address: page.address, privateMode: hidden)
        else { return false }

        let generation = document
        // Navigation, closing the tab or deleting the entry while WebKit
        // renders must never attach another page's contents to this link.
        guard let data = try? await web.pdf(), document == generation, existingView === web,
              self.page?.address == page.address, !web.isLoading, !Task.isCancelled,
              await Task.detached(priority: .utility, operation: { capture.stage(data) }).value,
              !Task.isCancelled, browser.core.finishCopy(capture) else {
            browser.objectWillChange.send()
            return false
        }
        browser.objectWillChange.send()
        return true
    }
}

struct OfflinePage: Identifiable {
    let id = UUID()
    let file: URL
    let address: String
}

// Use a native PDF view for local copies. No website origin, cookies,
// extensions, script handlers or active browsing context are needed.
private final class PageView: PDFView {
    private var previousWidth: CGFloat = 0
    private func fitWidth() {
        guard let page = document?.page(at: 0), bounds.width > 0, previousWidth != bounds.width else { return }
        let width = page.bounds(for: .mediaBox).width
        guard width > 0 else { return }
        previousWidth = bounds.width
        let scale = max(0.05, (bounds.width - 12) / width)
        minScaleFactor = scale * 0.5
        maxScaleFactor = scale * 6
        scaleFactor = scale
    }
    #if os(macOS)
    override func layout() { super.layout(); fitWidth() }
    #else
    override func layoutSubviews() { super.layoutSubviews(); fitWidth() }
    #endif
}

private struct DocumentSurface {
    let document: PDFDocument
    func makeView() -> PDFView {
        let view = PageView()
        view.displayMode = .singlePageContinuous
        view.document = document
        return view
    }
}

#if os(macOS)
extension DocumentSurface: NSViewRepresentable {
    func makeNSView(context: Context) -> PDFView { makeView() }
    func updateNSView(_ view: PDFView, context: Context) {}
}
#else
extension DocumentSurface: UIViewRepresentable {
    func makeUIView(context: Context) -> PDFView { makeView() }
    func updateUIView(_ view: PDFView, context: Context) {}
}
#endif

struct OfflineReader: View {
    @ObservedObject var browser: Browser
    let copy: OfflinePage
    @Environment(\.dismiss) private var dismiss
    @State private var document: PDFDocument?
    @State private var failed = false

    var body: some View {
        VStack(spacing: 0) {
            HStack {
                Label("Offline Copy", systemImage: "arrow.down.circle.fill").font(.headline)
                Spacer()
                Button("Done") { dismiss() }.keyboardShortcut(.defaultAction)
            }.padding()
            Text(browser.core.display(copy.address)).font(.caption).lineLimit(1)
                .truncationMode(.middle).foregroundStyle(.secondary).padding(.horizontal).padding(.bottom, 8)
            Divider()
            if let document {
                DocumentSurface(document: document)
            } else if failed {
                ContentUnavailableView("Saved copy unavailable", systemImage: "doc.badge.ellipsis",
                    description: Text("Open the original page and save it again."))
            } else { ProgressView().frame(maxWidth: .infinity, maxHeight: .infinity) }
        }
        #if os(macOS)
        .frame(minWidth: 640, minHeight: 600)
        #endif
        .task {
            let data = await Task.detached(priority: .userInitiated) { [copy] in
                try? Data(contentsOf: copy.file, options: .mappedIfSafe)
            }.value
            guard !Task.isCancelled, let data, let pdf = PDFDocument(data: data), pdf.pageCount > 0 else {
                failed = true
                return
            }
            document = pdf
            if !browser.active.hidden {
                browser.core.markReading(copy.address, read: true)
                browser.objectWillChange.send()
            }
        }
    }
}

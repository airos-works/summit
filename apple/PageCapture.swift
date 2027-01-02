import SwiftUI
import WebKit
import UniformTypeIdentifiers

enum CaptureMode: String, CaseIterable {
    case visible = "Capture Visible Page", full = "Capture Full Page"
    #if os(macOS)
    case area = "Capture Area"
    #endif
}

struct PagePicture: Identifiable {
    let id = UUID()
    let image: CGImage
    let filename: String
    let privatePage: Bool

    func png() throws -> Data {
        #if os(macOS)
        guard let data = NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:])
            else { throw CocoaError(.fileWriteUnknown) }
        #else
        guard let data = UIImage(cgImage: image).pngData() else { throw CocoaError(.fileWriteUnknown) }
        #endif
        return data
    }
}

extension Tab {
    // Keep the picker and the scroll restoration state separate from page
    // scripts, extensions and other browser tools.
    private static let captureWorld = WKContentWorld.world(name: "SummitPageCapture")

    func picture(_ mode: CaptureMode) async throws -> PagePicture {
        guard canExport, let web = existingView, let window = web.window else { throw CancellationError() }
        let generation = document, location = address, zoom = web.pageZoom
        func displayScale() -> CGFloat {
            #if os(macOS)
            return window.backingScaleFactor
            #else
            return web.traitCollection.displayScale
            #endif
        }
        let scale = displayScale()
        let size = web.bounds.size
        #if os(iOS)
        let offset = web.scrollView.contentOffset
        let magnification = web.scrollView.zoomScale
        #endif
        func validate() throws {
            guard !Task.isCancelled, canExport, document == generation, address == location, existingView === web,
                  web.window === window, web.pageZoom == zoom, displayScale() == scale,
                  web.bounds.size == size else { throw CancellationError() }
        }
        func script(_ code: String) async throws -> Any? {
            try validate()
            let value = try await web.evaluateJavaScript(code, in: nil, contentWorld: Self.captureWorld)
            try validate()
            return value
        }
        func restore() async {
            guard mode != .visible, document == generation, existingView === web else { return }
            let code = mode == .full ? SummitCapture.restore() : SummitCapture.stopArea()
            _ = try? await web.evaluateJavaScript(code, in: nil, contentWorld: Self.captureWorld)
            #if os(iOS)
            // After a PDF render WebKit can report the original scrollY while
            // UIKit is still showing a different part of the page. Keep the
            // native position in sync even on cancellation or a tab switch.
            guard document == generation, address == location, existingView === web,
                  web.pageZoom == zoom, web.scrollView.zoomScale == magnification,
                  web.bounds.size == size else { return }
            if web.scrollView.contentOffset != offset {
                web.scrollView.setContentOffset(offset, animated: false)
            }
            #endif
        }
        func take() async throws -> CGImage {
            #if os(macOS)
            var area: String?
            if mode == .area {
                window.makeFirstResponder(web)
                _ = try await script(SummitCapture.startArea())
                repeat {
                    try await Task.sleep(for: .milliseconds(100))
                    guard let result = try await script(SummitCapture.readArea()) as? String else { throw CancellationError() }
                    if !SummitCapture.picking(result) { area = result }
                } while area == nil
            }
            #else
            let area: String? = nil
            // A phone can show a scaled-down desktop layout or a pinch-zoomed
            // region. The native bounds describe exactly the visible part.
            if mode == .visible {
                guard let image = try await web.takeSnapshot(configuration: nil).cgImage
                    else { throw CocoaError(.fileReadUnknown) }
                return image
            }
            #endif
            if mode == .full {
                while try await script(SummitCapture.prepare()) as? Bool == true {
                    try await Task.sleep(for: .milliseconds(60))
                }
                _ = try await script(SummitCapture.hideFixed())
            }
            guard let metrics = try await script(SummitCapture.metrics()) as? String,
                  let plan = SummitCapture(metrics: metrics, zoom: zoom, scale: scale, full: mode == .full, area: area)
                else {
                    if area != nil { throw CancellationError() }
                    throw CocoaError(.fileReadUnknown)
                }
            #if os(macOS)
            if mode != .full {
                let config = WKSnapshotConfiguration()
                config.rect = plan.rectangle(at: 0)
                let picture = try await web.takeSnapshot(configuration: config)
                guard let image = picture.cgImage(forProposedRect: nil, context: nil, hints: nil)
                    else { throw CocoaError(.fileReadUnknown) }
                return image
            }
            #endif
            if !plan.question.isEmpty {
                #if os(macOS)
                guard window.attachedSheet == nil else { throw CancellationError() }
                let alert = NSAlert()
                alert.messageText = plan.question
                alert.addButton(withTitle: "Cancel")
                alert.addButton(withTitle: "Capture First Part")
                guard await alert.beginSheetModal(for: window) == .alertSecondButtonReturn else { throw CancellationError() }
                #else
                guard let browser else { throw CancellationError() }
                let prompt = CapturePrompt(plan.question)
                browser.capturePrompt = prompt
                defer { browser.capturePrompt = nil }
                while prompt.allowed == nil {
                    try await Task.sleep(for: .milliseconds(100))
                    try validate()
                }
                guard prompt.allowed == true else { throw CancellationError() }
                #endif
                try validate()
            }
            // WKSnapshotConfiguration clips to the view on Mac. WebKit's
            // PDF renderer paints document rectangles, including offscreen
            // content. Rasterize one bounded tile at a time at display scale.
            guard let context = CGContext(data: nil, width: plan.width, height: plan.height, bitsPerComponent: 8,
                bytesPerRow: 0, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)
                else { throw CocoaError(.fileReadTooLarge) }
            context.setFillColor(gray: 1, alpha: 1)
            context.fill(CGRect(x: 0, y: 0, width: plan.width, height: plan.height))
            for index in 0..<plan.tileCount {
                try validate()
                let rect = plan.rectangle(at: index)
                let config = WKPDFConfiguration()
                config.rect = rect
                let bytes = try await web.pdf(configuration: config)
                guard let source = CGDataProvider(data: bytes as CFData), let pdf = CGPDFDocument(source),
                      let tile = pdf.page(at: 1), pdf.numberOfPages == 1, tile.getBoxRect(.mediaBox).size == rect.size
                    else { throw CocoaError(.fileReadCorruptFile) }
                context.saveGState()
                context.translateBy(x: 0, y: CGFloat(plan.height) - rect.maxY * scale)
                context.scaleBy(x: scale, y: scale)
                context.drawPDFPage(tile)
                context.restoreGState()
            }
            guard let image = context.makeImage() else { throw CocoaError(.fileReadUnknown) }
            return image
        }
        let image: CGImage
        do { image = try await take() }
        catch {
            await restore()
            throw error
        }
        await restore()
        try validate()
        let filename = hidden ? "Private page.png" : SummitCapture.filename(label, address: address)
        return PagePicture(image: image, filename: filename, privatePage: hidden)
    }
}

extension Browser {
    func capture(_ mode: CaptureMode, fromAddress: Bool = false) {
        guard captureTask == nil, captured == nil, let tab = active, tab.canExport else { return }
        #if os(macOS)
        guard nativeWindow?.attachedSheet == nil else { return }
        #else
        let document = tab.document
        let dismissAddress = fromAddress || focusAddress
        capturingFromAddress = dismissAddress
        if dismissAddress { focusAddress = false }
        #endif
        captureMode = mode
        captureTask = Task {
            defer {
                #if os(iOS)
                capturingFromAddress = false
                #endif
                captureTask = nil
                captureMode = nil
            }
            do {
                #if os(iOS)
                if dismissAddress, let web = tab.existingView, let window = web.window {
                    // The software keyboard shrinks the page while entering a
                    // command. The keyboard guide can clear before SwiftUI
                    // has resized the page, so wait for stable bounds too.
                    let keyboard = window.keyboardLayoutGuide
                    window.endEditing(true)
                    var stable = 0
                    for _ in 0..<30 {
                        let size = web.bounds.size
                        try await Task.sleep(for: .milliseconds(50))
                        window.layoutIfNeeded()
                        if keyboard.layoutFrame.height <= window.safeAreaInsets.bottom + 1,
                           web.bounds.size == size {
                            stable += 1
                            if stable == 4 { break }
                        } else { stable = 0 }
                    }
                    guard tab.document == document, active === tab, web.window === window else { return }
                    guard stable == 4 else { throw CocoaError(.fileReadUnknown) }
                }
                #endif
                captured = try await tab.picture(mode)
            }
            catch is CancellationError { }
            catch {
                if !Task.isCancelled && active === tab { notice = "Couldn’t capture the page. " + error.localizedDescription }
            }
        }
    }
}

struct CaptureProgress: View {
    @ObservedObject var browser: Browser
    var body: some View {
        if let mode = browser.captureMode {
            HStack {
                if mode == .full { ProgressView().controlSize(.small) }
                #if os(macOS)
                Text(mode == .area ? SummitCapture.areaHint() : "Capturing page…")
                #else
                Text("Capturing page…")
                #endif
                Button("Cancel") { browser.captureTask?.cancel() }.keyboardShortcut(.cancelAction)
            }.padding(10).background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12)).padding()
        }
    }
}

#if os(macOS)
struct PicturePreview: View {
    let picture: PagePicture
    @Environment(\.dismiss) private var dismiss
    @State private var failure = ""
    @State private var busy = false
    @State private var copied = false

    private func output(to url: URL?) {
        busy = true
        failure = ""
        Task {
            defer { busy = false }
            do {
                let bytes = try await Task.detached(priority: .userInitiated) { [picture] in
                    let bytes = try picture.png()
                    if let url { try bytes.write(to: url, options: .atomic) }
                    return bytes
                }.value
                if url != nil { dismiss(); return }
                let board = NSPasteboard.general
                board.clearContents()
                guard board.setData(bytes, forType: .png) else { throw CocoaError(.fileWriteUnknown) }
                copied = true
            } catch { failure = error.localizedDescription }
        }
    }

    var body: some View {
        VStack(spacing: 14) {
            Image(decorative: picture.image, scale: 1).resizable().scaledToFit()
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            if !failure.isEmpty { Text(failure).foregroundStyle(.red) }
            HStack {
                Text("\(picture.image.width) × \(picture.image.height) pixels").foregroundStyle(.secondary)
                Spacer()
                if busy { ProgressView().controlSize(.small) }
                Button("Done") { dismiss() }.keyboardShortcut(.cancelAction)
                Button(copied ? "Copied" : "Copy") { output(to: nil) }.keyboardShortcut("c")
                Button("Save…") {
                    let panel = NSSavePanel()
                    panel.allowedContentTypes = [.png]
                    panel.directoryURL = .downloadsDirectory
                    panel.nameFieldStringValue = picture.filename
                    if panel.runModal() == .OK, let url = panel.url { output(to: url) }
                }.keyboardShortcut(.defaultAction)
            }.disabled(busy)
        }.padding(18).frame(minWidth: 520, idealWidth: 640, minHeight: 350, idealHeight: 480)
    }
}
#endif

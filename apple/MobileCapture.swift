import Photos
import SwiftUI
import UniformTypeIdentifiers

@MainActor
final class CapturePrompt {
    let message: String
    var allowed: Bool?
    init(_ message: String) { self.message = message }
}

// Hand the system PNG data only when the user chooses a destination.
// Never stage the screenshot in Downloads or in the browsing profile.
extension PagePicture: Transferable {
    static var transferRepresentation: some TransferRepresentation {
        DataRepresentation(exportedContentType: .png) { picture in
            try picture.png()
        }.suggestedFileName { $0.filename }
    }

    // A long document can exceed the display's maximum texture dimension.
    // Scale only the preview. Copy, Photos and Share use every captured row.
    func thumbnail() -> CGImage? {
        let factor = min(1, 2048 / CGFloat(max(image.width, image.height)))
        if factor == 1 { return image }
        let width = max(1, Int(CGFloat(image.width) * factor))
        let height = max(1, Int(CGFloat(image.height) * factor))
        guard let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
            bytesPerRow: 0, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)
            else { return nil }
        context.interpolationQuality = .high
        context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
        return context.makeImage()
    }
}

struct PicturePreview: View {
    let picture: PagePicture
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var phase
    @State private var preview: CGImage?
    @State private var failure = ""
    @State private var busy = false
    @State private var copied = false
    @State private var saved = false

    private func output(toPhotos: Bool) {
        guard !busy else { return }
        busy = true
        failure = ""
        Task {
            defer { busy = false }
            if toPhotos {
                let access = await PHPhotoLibrary.requestAuthorization(for: .addOnly)
                guard access == .authorized || access == .limited else {
                    failure = "Allow Summit to add pictures in Settings, or use Share to save to Files."
                    return
                }
            }
            do {
                let bytes = try await Task.detached(priority: .userInitiated) { [picture] in
                    try picture.png()
                }.value
                if toPhotos {
                    let filename = picture.filename
                    try await PHPhotoLibrary.shared().performChanges {
                        let options = PHAssetResourceCreationOptions()
                        options.originalFilename = filename
                        PHAssetCreationRequest.forAsset().addResource(with: .photo, data: bytes, options: options)
                    }
                    saved = true
                } else {
                    UIPasteboard.general.setItems([[UTType.png.identifier: bytes]], options: [.localOnly: picture.privatePage])
                    copied = true
                }
            } catch { failure = error.localizedDescription }
        }
    }

    var body: some View {
        NavigationStack {
            VStack(spacing: 12) {
                Group {
                    if let preview {
                        Image(decorative: preview, scale: 1).resizable().scaledToFit()
                    } else if failure.isEmpty { ProgressView() }
                }.frame(maxWidth: .infinity, maxHeight: .infinity)
                Text("\(picture.image.width) × \(picture.image.height) pixels")
                    .font(.caption).foregroundStyle(.secondary)
                if !failure.isEmpty { Text(failure).font(.callout).foregroundStyle(.red) }
                if busy { ProgressView() }
                ViewThatFits(in: .horizontal) {
                    HStack { actions }.fixedSize()
                    VStack { actions }
                }
                .buttonStyle(.bordered)
                .disabled(busy)
            }
            .padding()
            .navigationTitle("Page Capture")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }.disabled(busy)
                }
            }
            .task {
                preview = await Task.detached(priority: .userInitiated) { [picture] in picture.thumbnail() }.value
                if preview == nil { failure = "Preview unavailable. You can still save or share the image." }
            }
        }
        .interactiveDismissDisabled(busy)
        .overlay {
            if picture.privatePage && phase != .active {
                Color.indigo.ignoresSafeArea()
            }
        }
    }

    @ViewBuilder private var actions: some View {
        Button(copied ? "Copied" : "Copy", systemImage: "doc.on.doc") { output(toPhotos: false) }
        ShareLink(item: picture, preview: SharePreview(picture.filename, image: Image(systemName: "photo")))
        Button(saved ? "Saved" : "Save to Photos", systemImage: saved ? "checkmark" : "photo") {
            output(toPhotos: true)
        }.disabled(saved)
    }
}

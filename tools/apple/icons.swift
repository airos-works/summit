// Compile Summit's existing launcher artwork into Xcode's app icon sizes.
import Foundation
import CoreGraphics
import ImageIO

let input = URL(fileURLWithPath: CommandLine.arguments[1])
let catalog = URL(fileURLWithPath: CommandLine.arguments[2])
let mac = CommandLine.arguments[3] == "Darwin"
let folder = catalog.appendingPathComponent("AppIcon.appiconset")
try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
guard let source = CGImageSourceCreateWithURL(input as CFURL, nil),
      let original = CGImageSourceCreateImageAtIndex(source, 0, nil) else { throw CocoaError(.fileReadCorruptFile) }

func write(_ data: Data, to output: URL) throws {
    if (try? Data(contentsOf: output)) != data { try data.write(to: output, options: .atomic) }
}

let info: [String: Any] = ["author": "xcode", "version": 1]
func metadata(_ contents: [String: Any], in directory: URL) throws {
    try write(JSONSerialization.data(withJSONObject: contents, options: [.sortedKeys, .prettyPrinted]),
              to: directory.appendingPathComponent("Contents.json"))
}

var images = [[String: String]]()
for size in mac ? [16, 32, 128, 256, 512] : [1024] {
    for scale in mac ? [1, 2] : [1] {
        let pixels = size * scale
        let filename = "Summit-\(pixels).png"
        let alpha: CGImageAlphaInfo = mac ? .premultipliedLast : .noneSkipLast
        guard let context = CGContext(data: nil, width: pixels, height: pixels, bitsPerComponent: 8,
                                      bytesPerRow: 0, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: alpha.rawValue) else { throw CocoaError(.fileWriteUnknown) }
        let bounds = CGRect(x: 0, y: 0, width: pixels, height: pixels)
        context.interpolationQuality = .high
        if !mac {
            context.setFillColor(CGColor(gray: 1, alpha: 1))
            context.fill(bounds)
        }
        context.draw(original, in: bounds)
        let data = NSMutableData()
        guard let output = CGImageDestinationCreateWithData(data, "public.png" as CFString, 1, nil),
              let image = context.makeImage() else { throw CocoaError(.fileWriteUnknown) }
        CGImageDestinationAddImage(output, image, nil)
        guard CGImageDestinationFinalize(output) else { throw CocoaError(.fileWriteUnknown) }
        try write(data as Data, to: folder.appendingPathComponent(filename))
        var entry = ["filename": filename, "size": "\(size)x\(size)", "idiom": mac ? "mac" : "universal"]
        if mac { entry["scale"] = "\(scale)x" } else { entry["platform"] = "ios" }
        images.append(entry)
    }
}
try metadata(["info": info, "images": images], in: folder)
try metadata(["info": info], in: catalog)

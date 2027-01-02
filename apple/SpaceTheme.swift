import SwiftUI

private extension Color {
    init(rgb: UInt32) {
        self.init(.sRGB, red: Double(rgb >> 16) / 255, green: Double(rgb >> 8 & 255) / 255,
                  blue: Double(rgb & 255) / 255)
    }
    func rgb(_ environment: EnvironmentValues) -> UInt32 {
        let value = resolve(in: environment)
        func byte(_ channel: Float) -> UInt32 { UInt32((min(1, max(0, channel)) * 255).rounded()) }
        return byte(value.red) << 16 | byte(value.green) << 8 | byte(value.blue)
    }
}

private struct SecondaryInk: EnvironmentKey {
    static let defaultValue: Color? = nil
}

extension EnvironmentValues {
    var spaceSecondary: Color? {
        get { self[SecondaryInk.self] }
        set { self[SecondaryInk.self] = newValue }
    }
}

// Reuse the contrast calculation through page progress updates and sidebar
// resizes. Geometry changes only the endpoints, never the gradient stops.
@MainActor
private final class SidebarPalette {
    private struct Key: Equatable {
        let colors: [NSNumber]
        let angle, strength, grain: Int
        let dark: Bool
        let accent: UInt32
    }
    private var last: (Key, SummitSidebarPaint)?
    func paint(_ theme: SummitSpaceTheme, dark: Bool, accent: UInt32) -> SummitSidebarPaint {
        let key = Key(colors: theme.colors, angle: theme.angle, strength: theme.strength, grain: theme.grain,
                      dark: dark, accent: accent)
        if let last, last.0 == key { return last.1 }
        let paint = theme.paint(dark: dark, accent: accent)
        last = (key, paint)
        return paint
    }
}

struct SpaceBackground: ViewModifier {
    let space: SummitSpace?
    @Environment(\.self) private var environment
    @State private var palette = SidebarPalette()

    func body(content: Content) -> some View {
        let enabled = environment.colorSchemeContrast != .increased
        let paint = enabled ? space?.theme.map {
            palette.paint($0, dark: environment.colorScheme == .dark, accent: Color.accentColor.rgb(environment))
        } : nil
        content
            .environment(\.spaceSecondary, paint.map { Color.primary.opacity($0.secondary) })
            .background {
                if let paint { SidebarGradient(paint: paint) }
                else {
                    Rectangle().fill(.quaternary.opacity(0.45))
                    if enabled, let space, !space.color.isEmpty { space.tint.opacity(0.09) }
                }
            }
    }
}

struct SidebarGradient: View {
    let paint: SummitSidebarPaint
    @Environment(\.displayScale) private var scale
    private static let tile: CGImage? = {
        let n = SummitSidebarPaint.grainSize
        guard let provider = CGDataProvider(data: SummitSidebarPaint.grainTile as CFData) else { return nil }
        return CGImage(width: n, height: n, bitsPerComponent: 8, bitsPerPixel: 16, bytesPerRow: n * 2,
                       space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.last.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }()

    var body: some View {
        GeometryReader { proxy in
            let size = proxy.size
            let line = paint.line(in: size).map(\.doubleValue)
            let width = max(1, size.width), height = max(1, size.height)
            LinearGradient(colors: paint.stops.map { Color(rgb: $0.uint32Value) },
                           startPoint: UnitPoint(x: line[0] / width, y: line[1] / height),
                           endPoint: UnitPoint(x: line[2] / width, y: line[3] / height))
            if paint.grain > 0, let tile = Self.tile {
                Image(decorative: tile, scale: scale).resizable(resizingMode: .tile)
                    .interpolation(.none).opacity(paint.grain)
            }
        }.allowsHitTesting(false).accessibilityHidden(true)
    }
}

struct SpaceThemeForm: View {
    @ObservedObject var browser: Browser
    let space: SummitSpace
    @Environment(\.self) private var environment
    @State private var colors: [UInt32]
    @State private var angle: Double
    @State private var strength: Double
    @State private var grain: Double

    init(browser: Browser, space: SummitSpace) {
        self.browser = browser
        self.space = space
        let theme = space.theme
        _colors = State(initialValue: theme?.colors.map(\.uint32Value) ?? [space.rgb])
        _angle = State(initialValue: Double(theme?.angle ?? 180))
        _strength = State(initialValue: Double(theme?.strength ?? 50))
        _grain = State(initialValue: Double(theme?.grain ?? 0))
    }

    private func preview(_ paint: SummitSidebarPaint, dark: Bool) -> some View {
        VStack(alignment: .leading, spacing: 7) {
            Text(dark ? "Dark" : "Light").font(.caption.bold()).textCase(.uppercase)
            Label(space.name, systemImage: "square.stack.3d.up")
                .padding(6).frame(maxWidth: .infinity, alignment: .leading)
                .background(Color.accentColor.opacity(0.20), in: RoundedRectangle(cornerRadius: 6))
            Label("Reading List", systemImage: "eyeglasses").opacity(paint.secondary).padding(.leading, 6)
        }.lineLimit(1).padding(10).frame(maxWidth: .infinity, alignment: .leading)
            .foregroundStyle(dark ? Color.white : Color.black)
            .background { SidebarGradient(paint: paint) }
            .clipShape(RoundedRectangle(cornerRadius: 10))
    }

    private func slider(_ title: String, _ value: Binding<Double>, angle: Bool = false) -> some View {
        let text = "\(Int(value.wrappedValue))" + (angle ? "°" : "%")
        return HStack {
            Text(title).frame(minWidth: 65, alignment: .leading)
            Slider(value: value, in: 0...(angle ? 359 : 100), step: 1)
                .accessibilityLabel(title).accessibilityValue(text)
            Text(text).monospacedDigit().frame(width: 52, alignment: .trailing)
        }
    }

    private func save(_ theme: SummitSpaceTheme?) {
        browser.spaceEditor = nil
        if browser.core.changeSpaceTheme(space.identifier, theme: theme) { browser.spacesChanged() }
    }

    var body: some View {
        let theme = SummitSpaceTheme(colors: colors.map { NSNumber(value: $0) }, angle: Int(angle),
                                     strength: Int(strength), grain: Int(grain))
        let accent = Color.accentColor.rgb(environment)
        let light = theme.paint(dark: false, accent: accent)
        let dark = theme.paint(dark: true, accent: accent)
        NavigationStack {
            Form {
                Section {
                    let layout = environment.dynamicTypeSize.isAccessibilitySize
                        ? AnyLayout(VStackLayout()) : AnyLayout(HStackLayout())
                    layout {
                        preview(light, dark: false)
                        preview(dark, dark: true)
                    }
                } footer: {
                    if environment.colorSchemeContrast == .increased {
                        Text("Increase Contrast turns off sidebar themes.")
                    } else if light.lowered || dark.lowered {
                        Text("Summit reduces the effect where needed to keep text readable.")
                    } else { Text(" ") }
                }
                Section {
                    ForEach(colors.indices, id: \.self) { i in
                        ColorPicker("Color \(i + 1)", selection: Binding(
                            get: { Color(rgb: colors.indices.contains(i) ? colors[i] : 0) },
                            set: { if colors.indices.contains(i) { colors[i] = $0.rgb(environment) } }
                        ), supportsOpacity: false)
                    }
                    HStack {
                        Button("Add Color") { if colors.count < 3 { colors.append(colors.count == 1 ? 0x69cdbd : 0xe7a975) } }
                            .disabled(colors.count >= 3)
                        Spacer()
                        Button("Remove Last") { if colors.count > 1 { colors.removeLast() } }.disabled(colors.count <= 1)
                    }.buttonStyle(.borderless)
                }
                Section {
                    slider("Angle", $angle, angle: true)
                    slider("Strength", $strength)
                    slider("Grain", $grain)
                }
                Button("No Theme") { save(nil) }.disabled(space.theme == nil)
            }
            .formStyle(.grouped)
            .navigationTitle("Theme for \(space.name)")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { browser.spaceEditor = nil } }
                ToolbarItem(placement: .confirmationAction) { Button("Save") { save(theme) } }
            }
        }
        #if os(macOS)
        .frame(width: 470, height: 570)
        #endif
    }
}

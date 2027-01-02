import SwiftUI
import WebKit

enum PlayerCommand: String {
    case status, play, pause, backward, forward, previous, next, mute, unmute, seek, volume, picture
}

struct PlayerState {
    let document: UUID
    let title, artist: String
    let paused, muted, seekable, previous, next, picture, inPicture: Bool
    let elapsed, duration, volume: Double

    init?(_ value: Any?, document: UUID) {
        guard let fields = value as? [String: Any], fields["player"] as? Bool == true,
              let paused = fields["paused"] as? Bool, let muted = fields["muted"] as? Bool,
              let time = fields["time"] as? Double, time.isFinite,
              let length = fields["duration"] as? Double, length.isFinite,
              let level = fields["level"] as? Double, (0...100).contains(level) else { return nil }
        self.document = document
        self.paused = paused
        self.muted = muted
        title = fields["title"] as? String ?? ""
        artist = fields["artist"] as? String ?? ""
        elapsed = max(0, time)
        duration = length
        volume = level
        seekable = length > 0 && fields["seekable"] as? Bool == true
        previous = fields["previous"] as? Bool == true
        next = fields["next"] as? Bool == true
        picture = fields["pipAvailable"] as? Bool == true
        inPicture = fields["inPicture"] as? Bool == true
    }
}

extension Browser {
    // Do not create a web view to poll a restored or unloaded tab.
    var mediaTabs: [Tab] {
        tabs.filter { $0.hidden == active.hidden && $0.existingView != nil && $0.failure == nil }
    }
}

extension Tab {
    // The patched engine reserves names beginning with "summit-" for
    // worlds with non-default options. WKContentWorld requires defaults.
    private static let playerWorld = WKContentWorld.world(name: "works.airos.summit.media")
    private static let playerScript = SummitCore.mediaScript()

    #if os(macOS)
    func togglePicture() {
        let expected = document
        Task {
            guard let browser, browser.active === self, let web = existingView, document == expected else { return }
            let result = try? await web.callAsyncJavaScript(SummitCore.pictureScript(), arguments: [:],
                                                           in: nil, contentWorld: Self.playerWorld)
            guard document == expected, existingView === web, browser.active === self else { return }
            if result as? Bool != true { browser.notice = "No video is available for Picture in Picture on this page." }
        }
    }
    #endif

    func player(_ command: PlayerCommand, document expected: UUID, value: Int = 0) async throws -> PlayerState? {
        guard let web = existingView, document == expected, failure == nil, !Task.isCancelled,
              let browser, browser.active.hidden == hidden, browser.tabs.contains(where: { $0 === self }) else { return nil }
        let result = try await web.callAsyncJavaScript(Self.playerScript,
            arguments: ["command": command.rawValue, "value": value], in: nil, contentWorld: Self.playerWorld)
        guard existingView === web, document == expected, browser.active.hidden == hidden, !Task.isCancelled else { return nil }
        if command == .picture {
            guard result as? Bool == true else { throw CocoaError(.featureUnsupported) }
            return try await player(.status, document: expected)
        }
        return PlayerState(result, document: expected)
    }
}

struct MediaPanel: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    @State private var players: [UUID: PlayerState] = [:]
    @State private var acting = Set<UUID>()
    @State private var revision = 0
    @State private var message = ""

    var body: some View {
        Form {
            Section(tab.hidden ? "Private media" : "Media controls") {
                let playing = browser.mediaTabs.filter { players[$0.document] != nil }
                if playing.isEmpty {
                    Text("No active audio or video found. Some embedded players use their own controls.")
                        .foregroundStyle(.secondary)
                }
                ForEach(playing) { item in
                    if let state = players[item.document] {
                        PlayerCard(tab: item, state: state, show: { browser.select(item) }) { command, value in
                            perform(command, value, on: item, document: state.document)
                        }.id(state.document).disabled(acting.contains(state.document))
                    }
                }
                if !message.isEmpty { Text(message).foregroundStyle(.secondary) }
            }
            Section("Current page") {
                Text(tab.metrics).textSelection(.enabled)
                Text("Playback also depends on the service, license and connected displays.")
                    .foregroundStyle(.secondary)
            }
        }
        .formStyle(.grouped)
        .task(id: tab.document) { await tab.inspectMedia() }
        .background {
            // Independent tasks keep a slow web process from delaying the
            // other cards. SwiftUI cancels them when the sheet goes away.
            ZStack {
                ForEach(browser.mediaTabs) { item in
                    PlayerProbe(tab: item, players: $players, acting: $acting, revision: $revision)
                }
            }.allowsHitTesting(false)
        }
    }

    private func perform(_ command: PlayerCommand, _ value: Int, on item: Tab, document: UUID) {
        guard browser.panel == .media, acting.insert(document).inserted else { return }
        message = ""
        revision &+= 1
        Task {
            defer { acting.remove(document) }
            do {
                let result = try await item.player(command, document: document, value: value)
                players[document] = result
                if command == .volume, let result, abs(result.volume - Double(value)) > 1 {
                    message = "Use the device volume buttons for this player."
                }
            } catch {
                message = command == .picture ? "Picture in Picture is unavailable for this video." : "The player didn’t respond."
            }
        }
    }
}

private struct PlayerProbe: View {
    @ObservedObject var tab: Tab
    @Binding var players: [UUID: PlayerState]
    @Binding var acting: Set<UUID>
    @Binding var revision: Int

    var body: some View {
        let document = tab.document
        Color.clear.task(id: document) {
            defer { players.removeValue(forKey: document) }
            while !Task.isCancelled && document == tab.document {
                if !acting.contains(document) {
                    let start = revision
                    let result = try? await tab.player(.status, document: document)
                    // Avoid overwriting a newer command with a late status response.
                    if !Task.isCancelled && document == tab.document && start == revision,
                       result != nil || players[document] != nil {
                        players[document] = result
                    }
                }
                try? await Task.sleep(for: .seconds(1))
            }
        }
    }
}

private struct PlayerCard: View {
    @ObservedObject var tab: Tab
    let state: PlayerState
    let show: () -> Void
    let send: (PlayerCommand, Int) -> Void
    @State private var position: Double?
    @State private var volume: Double?

    private func stamp(_ seconds: Double) -> String {
        let total = Int(min(999_999_999, max(0, seconds)))
        if total >= 3600 { return String(format: "%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60) }
        return String(format: "%d:%02d", total / 60, total % 60)
    }

    private func button(_ title: String, _ icon: String, _ command: PlayerCommand) -> some View {
        Button { send(command, 0) } label: {
            Image(systemName: icon).frame(minWidth: 40, minHeight: 40).contentShape(Rectangle())
        }.accessibilityLabel(title).help(title)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                VStack(alignment: .leading) {
                    Text(state.title.isEmpty ? tab.label : state.title).font(.headline).lineLimit(2)
                    if !state.artist.isEmpty { Text(state.artist).foregroundStyle(.secondary).lineLimit(1) }
                }
                Spacer()
                Button("Show Tab", action: show).buttonStyle(.bordered)
            }
            if state.seekable {
                let progress = position ?? min(1, state.elapsed / state.duration)
                Slider(value: Binding(get: { progress }, set: { position = $0 }), in: 0...1) { editing in
                    if !editing, let position {
                        send(.seek, Int((position * 10_000).rounded()))
                        self.position = nil
                    }
                }.accessibilityLabel("Playback position")
                HStack {
                    Text(stamp(progress * state.duration))
                    Spacer()
                    Text(stamp(state.duration))
                }.monospacedDigit().font(.caption).foregroundStyle(.secondary)
            }
            HStack(spacing: 0) {
                if state.previous { button("Previous", "backward.end.fill", .previous) }
                if state.seekable { button("Back ten seconds", "gobackward.10", .backward) }
                button(state.paused ? "Play" : "Pause", state.paused ? "play.fill" : "pause.fill", state.paused ? .play : .pause)
                if state.seekable { button("Forward ten seconds", "goforward.10", .forward) }
                if state.next { button("Next", "forward.end.fill", .next) }
                Spacer()
                if state.picture {
                    button(state.inPicture ? "Return to Page" : "Picture in Picture", state.inPicture ? "pip.exit" : "pip.enter", .picture)
                }
            }
            HStack {
                button(state.muted ? "Unmute" : "Mute", state.muted ? "speaker.slash.fill" : "speaker.wave.2.fill",
                       state.muted ? .unmute : .mute)
                Slider(value: Binding(get: { volume ?? state.volume }, set: { volume = $0 }), in: 0...100) { editing in
                    if !editing, let volume {
                        send(.volume, Int(volume.rounded()))
                        self.volume = nil
                    }
                }.accessibilityLabel("Player volume")
            }
        }.buttonStyle(.borderless).padding(.vertical, 4)
    }
}

import SwiftUI
import WebKit

// Mute Tab belongs to this live tab, including when its view is unloaded.
// Only the shared host rule is written to the profile.
struct TabSound: Equatable {
    var site = ""
    var siteMuted = false
    var muted = false
    var mutedByAll = false
    var audible = false
}

extension Tab {
    func updateSiteSound() {
        guard let browser else { return }
        let host = SummitCore.soundSite(address)
        let rule = browser.core.siteMuted(address)
        guard sound.site != host || sound.siteMuted != rule else { return }
        var next = sound
        next.site = host
        next.siteMuted = rule
        // An exception to a site mute lasts through same-site navigation.
        // An independent tab mute also survives ordinary site changes.
        if rule || sound.siteMuted {
            next.muted = rule
            next.mutedByAll = false
        }
        updateSound(next, retryAfterCapture: true)
    }

    func updateAudible() {
        let audible = existingView?.summitAudible == true
        guard sound.audible != audible else { return }
        sound.audible = audible
        if #available(macOS 15.4, *), !hidden {
            browser?.extensions.controller.didChangeTabProperties(.playingAudio, for: self)
        }
    }

    // The bundled WebKit's _WKMediaAudioMuted flag is bit zero. The
    // remaining bits combine several different capture kinds. Replaying
    // those bits through _setPageMuted can change individual capture
    // permissions, so defer changes while any of those kinds are muted.
    private static let audioFlag: UInt = 1
    private func applyMute(_ muted: Bool) -> Bool {
        guard let web = existingView else { return true }
        let flags = web.summitMutedState()
        if (flags & Self.audioFlag != 0) == muted { return true }
        guard flags & ~Self.audioFlag == 0, web.cameraCaptureState == .none,
              web.microphoneCaptureState == .none, web.summitDisplayCapture() == 0,
              web.summitSystemAudioCapture() == 0 else { return false }
        web.summitSetPageMuted(muted ? Self.audioFlag : 0)
        return true
    }

    func applyTabSound() {
        var next = sound
        if soundRetry != nil { next.muted = next.siteMuted }
        updateSound(next, retryAfterCapture: true)
    }

    @discardableResult
    func setTabMuted(_ muted: Bool, byAll: Bool = false) -> Bool {
        var next = sound
        next.muted = muted
        next.mutedByAll = muted && byAll
        return updateSound(next)
    }

    @discardableResult
    private func updateSound(_ value: TabSound, retryAfterCapture: Bool = false) -> Bool {
        var next = value
        let applied = applyMute(next.muted)
        if applied {
            soundRetry?.cancel()
            soundRetry = nil
        } else {
            next.muted = sound.muted
            next.mutedByAll = sound.mutedByAll
            // Camera and microphone have KVO, but display and system audio
            // can finish independently. Retry only a pending profile rule.
            if retryAfterCapture {
                if soundRetry == nil {
                    browser?.notice = "The site’s sound setting will apply when capture ends."
                    soundRetry = Task { [weak self] in
                        while !Task.isCancelled {
                            do { try await Task.sleep(for: .seconds(1)) } catch { return }
                            guard let self, !Task.isCancelled else { return }
                            var pending = self.sound
                            pending.muted = pending.siteMuted
                            if self.updateSound(pending, retryAfterCapture: true) { return }
                        }
                    }
                }
            } else { browser?.notice = "Playback mute is unavailable while capturing." }
        }
        let changed = next.muted != sound.muted
        if next != sound { sound = next }
        if changed, #available(macOS 15.4, *), !hidden {
            browser?.extensions.controller.didChangeTabProperties(.muted, for: self)
        }
        return applied
    }

    func toggleSiteMute() {
        guard !hidden, let browser, browser.tabs.contains(self), !sound.site.isEmpty else { return }
        guard browser.core.muteSite(address, muted: !sound.siteMuted, privateMode: hidden) else {
            browser.notice = "Could not change this site’s sound setting."
            return
        }
        BrowserProfile.shared.soundRulesChanged()
    }
}

extension Browser {
    func toggleAllTabSound() {
        // Ownership travels with a tab across windows. Undo leaves preexisting
        // mutes and subsequent per-tab overrides alone.
        let pages = profile.browsers.flatMap(\.tabs)
        let undo = pages.contains { $0.sound.mutedByAll }
        for item in pages {
            if undo {
                if item.sound.mutedByAll { item.setTabMuted(false) }
            } else if !item.sound.muted && item.existingView != nil {
                item.setTabMuted(true, byAll: true)
            }
        }
    }
}

extension BrowserProfile {
    func soundRulesChanged() {
        for window in browsers {
            for tab in window.tabs { tab.updateSiteSound() }
            window.objectWillChange.send()
        }
    }
}

struct SoundCommands: View {
    @ObservedObject var tab: Tab
    var body: some View {
        Button(tab.sound.muted ? "Unmute Tab" : "Mute Tab",
               systemImage: tab.sound.muted ? "speaker.wave.2" : "speaker.slash") {
            tab.setTabMuted(!tab.sound.muted)
        }
        if !tab.hidden && !tab.sound.site.isEmpty && !SummitCore.isSyncAuthorization(tab.address) {
            Button(tab.sound.siteMuted ? "Unmute Site" : "Mute Site") { tab.toggleSiteMute() }
        }
    }
}

struct TabSpeaker: View {
    @ObservedObject var tab: Tab
    var body: some View {
        if tab.sound.muted || tab.sound.audible {
            let action = tab.sound.muted ? "Unmute Tab" : "Mute Tab"
            Button { tab.setTabMuted(!tab.sound.muted) } label: {
                Image(systemName: tab.sound.muted ? "speaker.slash.fill" : "speaker.wave.2.fill")
                    .frame(width: 20, height: 24).contentShape(Rectangle())
            }.accessibilityLabel(action + " " + tab.label).help(action)
        }
    }
}

struct SoundSettings: View {
    @ObservedObject var browser: Browser
    var body: some View {
        let hosts = browser.core.mutedSites
        if !browser.active.hidden && !hosts.isEmpty {
            Section("Muted sites") {
                ForEach(hosts, id: \.self) { host in
                    HStack {
                        Text(host).lineLimit(1).truncationMode(.middle)
                        Spacer()
                        Button("Unmute") {
                            if browser.core.unmuteHost(host, privateMode: browser.active.hidden) {
                                BrowserProfile.shared.soundRulesChanged()
                            } else { browser.notice = "Could not unmute this site." }
                        }.accessibilityLabel("Unmute " + host)
                    }
                }
            }
        }
    }
}

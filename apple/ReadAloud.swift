import AVFoundation
import SwiftUI
import WebKit

extension Tab {
    func spokenText(selectionOnly: Bool) async -> (text: String, language: String)? {
        guard hasReadableDocument, let web = existingView, browser?.active === self else { return nil }
        let stamp = document
        let value = try? await web.evaluateJavaScript(SummitCore.readAloudScript(), in: nil,
                                                       contentWorld: .world(name: "works.airos.summit.readAloud"))
        guard hasReadableDocument, existingView === web, document == stamp, browser?.active === self,
              let result = value as? [String: Any], !selectionOnly || result["selected"] as? Bool == true,
              let text = result["text"] as? String, !text.isEmpty, let tag = result["language"] as? String else { return nil }
        return (text, SummitCore.speechLanguage(tag, text: text))
    }
}

extension Browser {
    func stopReading(_ tab: Tab? = nil) {
        guard let request = speech, tab == nil || request.tab === tab else { return }
        speech = nil
        missingVoice = nil
        request.stop()
    }

    func readAloud(_ tab: Tab, selectionOnly: Bool = false) {
        guard active === tab else { return }
        guard speech == nil, tab.hasReadableDocument else { return }
        let request = ReadAloud(tab)
        speech = request
        Task { [weak self, weak request] in
            guard let request else { return }
            let result = await tab.spokenText(selectionOnly: selectionOnly)
            guard let self, speech === request else { return }
            guard let result, request.current else {
                stopReading()
                notice = selectionOnly ? "Select some text to read aloud." : "No readable text was found on this page."
                return
            }
            request.start(result.text, language: result.language)
        }
    }
}

// Keep the pending extraction, voice question and utterances tied to one
// document. Never enqueue a replacement document from a late callback.
@MainActor
final class ReadAloud: NSObject, AVSpeechSynthesizerDelegate {
    weak var tab: Tab?
    private weak var owner: Browser?
    private let document: UUID
    private var remaining: Substring = ""
    private var voice: AVSpeechSynthesisVoice?
    private var speaker: AVSpeechSynthesizer?

    init(_ tab: Tab) {
        self.tab = tab
        owner = tab.browser
        document = tab.document
    }

    var current: Bool {
        guard let owner, let tab else { return false }
        return owner.speech === self && tab.browser === owner && owner.active === tab
            && tab.document == document && tab.hasReadableDocument
    }

    func start(_ text: String, language: String) {
        guard current, let owner, let tab else { return }
        remaining = text[...]
        voice = Self.installedVoice(language, privateMode: tab.hidden)
        if voice == nil && !language.isEmpty {
            owner.missingVoice = Locale.current.localizedString(forIdentifier: language) ?? language
            return
        }
        begin()
    }

    func useDefaultVoice() {
        guard current, let tab else { return }
        voice = Self.installedVoice("", privateMode: tab.hidden)
        begin()
    }

    static func installedVoice(_ language: String, privateMode: Bool) -> AVSpeechSynthesisVoice? {
        let tag = language.isEmpty ? AVSpeechSynthesisVoice.currentLanguageCode() : language
        let code = Locale.Language(identifier: tag).languageCode
        func suitable(_ voice: AVSpeechSynthesisVoice) -> Bool {
            // Do not give private text to a third-party voice extension.
            (!privateMode || voice.identifier.hasPrefix("com.apple."))
                && Locale.Language(identifier: voice.language).languageCode == code
        }
        if let preferred = AVSpeechSynthesisVoice(language: language.isEmpty ? nil : tag),
           suitable(preferred) { return preferred }
        let local = AVSpeechSynthesisVoice.speechVoices().filter(suitable)
        return local.first { $0.language.caseInsensitiveCompare(tag) == .orderedSame }
            ?? local.max { $0.quality.rawValue < $1.quality.rawValue }
    }

    private func begin() {
        guard let voice else {
            owner?.stopReading(tab)
            owner?.notice = "No suitable voice is installed. Check the speech voices in Accessibility settings."
            return
        }
        let speaker = AVSpeechSynthesizer()
        speaker.delegate = self
        self.speaker = speaker
        next(voice)
    }

    // Keep only one utterance in the system queue. Split at word boundaries
    // where possible and never split a grapheme cluster.
    static func takePart(_ text: inout Substring) -> String {
        var end = text.index(text.startIndex, offsetBy: 3000, limitedBy: text.endIndex) ?? text.endIndex
        if end != text.endIndex, let split = text[..<end].lastIndex(where: { $0.isWhitespace }) {
            end = text.index(after: split)
        }
        let part = String(text[..<end])
        text = text[end...]
        return part
    }

    private func next(_ voice: AVSpeechSynthesisVoice) {
        guard current, !remaining.isEmpty else { stop(); return }
        let phrase = AVSpeechUtterance(string: Self.takePart(&remaining))
        phrase.voice = voice
        speaker?.speak(phrase)
    }

    func stop() {
        speaker?.delegate = nil
        speaker?.stopSpeaking(at: .immediate)
        speaker = nil
        remaining = ""
    }

    nonisolated func speechSynthesizer(_ synthesizer: AVSpeechSynthesizer, didFinish phrase: AVSpeechUtterance) {
        Task { @MainActor [weak self] in
            guard let self, speaker === synthesizer, owner?.speech === self else { return }
            if current, !remaining.isEmpty, let voice { next(voice) }
            else { owner?.stopReading() }
        }
    }

    nonisolated func speechSynthesizer(_ synthesizer: AVSpeechSynthesizer, didCancel phrase: AVSpeechUtterance) {
        Task { @MainActor [weak self] in
            guard let self, speaker === synthesizer, owner?.speech === self else { return }
            owner?.stopReading()
        }
    }
}

struct SpeechAction: View {
    @ObservedObject var browser: Browser
    @ObservedObject var tab: Tab
    var body: some View {
        if browser.speech != nil {
            Button("Stop Reading", systemImage: "stop.fill") { browser.stopReading() }
        } else {
            Button("Read Aloud", systemImage: "speaker.wave.2") { browser.readAloud(tab) }
                .disabled(!tab.hasReadableDocument)
        }
    }
}

#if os(iOS)
final class MobileWebView: WKWebView {
    override func buildMenu(with builder: UIMenuBuilder) {
        super.buildMenu(with: builder)
        guard builder.system === UIMenuSystem.context, let tab = uiDelegate as? Tab,
              tab.browser?.active === tab, tab.hasReadableDocument,
              builder.menu(for: .standardEdit) != nil, builder.menu(for: .lookup) != nil else { return }
        let stamp = tab.document
        let reading = tab.browser?.speech != nil
        let action = UIAction(title: reading ? "Stop Reading" : "Read Aloud",
                              image: UIImage(systemName: reading ? "stop.fill" : "speaker.wave.2")) { [weak tab] _ in
            guard let tab, tab.document == stamp, let browser = tab.browser, browser.active === tab else { return }
            if reading { browser.stopReading() }
            else if browser.speech == nil { browser.readAloud(tab, selectionOnly: true) }
        }
        builder.insertSibling(UIMenu(options: .displayInline, children: [action]), afterMenu: .standardEdit)
    }
}
#endif

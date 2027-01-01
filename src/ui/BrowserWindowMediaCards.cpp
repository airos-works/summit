// The sidebar follows the most recently audible background tab. The
// music note opens controls for all media and calls in this window,
// including the selected tab. Only the open panel needs a full scan.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "FaviconCache.h"
#include "MediaPanel.h"
#include "core/Address.h"
#include "core/MediaControls.h"
#include <Bitmap.h>
#include <Button.h>
#include <DataIO.h>
#include <MessageRunner.h>
#include <TranslationUtils.h>
#include <WebKit/WebKitView.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>

namespace summit {
namespace {
constexpr uint32 kMediaCardPoll = 'mdcp', kMediaCardWait = 'mdcw';
constexpr uint64 kMediaCardQuery = (uint64(1) << 61) + 37;
constexpr bigtime_t kAudibleDelay = 1000000, kPollInterval = 1000000;
// Durations this long are live streams: no progress line (as Zen does).
constexpr double kLiveDuration = 900000;

// Only the sidebar needs artwork. Keep the image in its isolated world.
constexpr const char* kArtwork = R"JS((meta, result) => {
  const w = window;
  let art = '';
  if (meta && meta.artwork && meta.artwork.length) {
    let best = null, bestSize = 0;
    for (const item of meta.artwork) {
      const size = parseInt(String(item.sizes || '').split(/[x ]/i)[0], 10) || 0;
      if (!best || (size <= 256 && size > bestSize)) { best = item; bestSize = size; }
    }
    try { art = best ? new URL(best.src, location.href).href : ''; } catch (e) { art = ''; }
    if (!/^https?:/.test(art)) art = '';
  }
  if (art !== w.__summitCardArtSource) {
    w.__summitCardArtSource = art; w.__summitCardArt = ''; w.__summitCardArtSent = false;
    if (art) {
      const image = new Image();
      image.crossOrigin = 'anonymous';
      image.onload = () => {
        try {
          const canvas = document.createElement('canvas');
          canvas.width = canvas.height = 64;
          const scale = Math.max(64 / image.naturalWidth, 64 / image.naturalHeight);
          const width = image.naturalWidth * scale, height = image.naturalHeight * scale;
          canvas.getContext('2d').drawImage(image, (64 - width) / 2, (64 - height) / 2, width, height);
          if (w.__summitCardArtSource === art) w.__summitCardArt = canvas.toDataURL('image/png');
        } catch (e) {}
      };
      image.src = art;
    }
  }
  result.artSource = art;
  if (w.__summitCardArt && !w.__summitCardArtSent) { result.art = w.__summitCardArt; w.__summitCardArtSent = true; }
})JS";

std::shared_ptr<BBitmap> DecodeArtwork(const std::string& dataURL)
{
    static const std::string prefix = "data:image/png;base64,";
    if (!dataURL.starts_with(prefix) || dataURL.size() > 200000) return nullptr;
    static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string bytes;
    uint32 buffer = 0;
    int bits = 0;
    for (size_t i = prefix.size(); i < dataURL.size(); ++i) {
        const char character = dataURL[i];
        if (character == '=') break;
        const size_t value = alphabet.find(character);
        if (value == std::string::npos) return nullptr;
        buffer = (buffer << 6) | uint32(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes += char((buffer >> bits) & 0xff);
        }
    }
    BMemoryIO input(bytes.data(), bytes.size());
    std::shared_ptr<BBitmap> bitmap(BTranslationUtils::GetBitmap(&input));
    if (!bitmap || !bitmap->IsValid() || bitmap->Bounds().Width() > 256 || bitmap->Bounds().Height() > 256) return nullptr;
    return bitmap;
}
} // namespace

bool BrowserWindow::MediaCardsMessage(BMessage& message)
{
    switch (message.what) {
    case kMediaCardPoll: PollMediaCard(); return true;
    case kMediaCardWait:
        fMediaWait.reset();
        UpdateMediaCards();
        return true;
    case kMediaCardCommand: MediaCardCommand(message); return true;
    case kMediaMenu: ToggleMediaPanel(); return true;
    case kMediaPanelClosed: {
        BMessenger panel;
        if (message.FindMessenger("panel", &panel) == B_OK && panel == fMediaPanel) {
            fMediaPanel = {};
            UpdateMediaCards();
        }
        return true;
    }
    case B_WEBKIT_JAVASCRIPT_RESULT:
        if (message.GetUInt64("identifier", 0) != kMediaCardQuery) return false;
        MediaCardResult(message);
        return true;
    }
    return false;
}

void BrowserWindow::Tab::ResetMedia()
{
    mediaTitle.clear();
    mediaArtist.clear();
    mediaArtwork.reset();
    mediaArtworkURL.clear();
    mediaPosition = mediaDuration = -1;
    mediaVolume = -1;
    mediaSession = mediaVideo = mediaSeekable = mediaPaused = false;
    audibleSince = audibleOrder = 0;
    nowPlaying.clear();
}

void BrowserWindow::LookStateChanged(Tab& tab, const BMessage& message, bool wasPlaying)
{
    PageColorsChanged(tab, message);
    ApplyTweakTextSize(tab);
    if (tab.playingAudio && (!wasPlaying || !tab.audibleOrder)) {
        tab.mediaPaused = false;
        tab.audibleSince = system_time();
        tab.audibleOrder = ++fAudibleOrder;
        if (fMediaCardDismissed == tab.id) fMediaCardDismissed = 0;
    }
    // Read once when sound stops to distinguish a pause from an ended clip.
    // Keep the note available for resume without polling paused pages.
    if (wasPlaying && !tab.playingAudio && !fLocked && tab.view && !tab.hidden && !tab.processExited
        && tab.audibleOrder && system_time() - tab.audibleSince >= kAudibleDelay)
        ReadMedia(tab);
    // Cheap (the strip redraws only when a card changes), and catches a
    // call that ended as well as one that started.
    UpdateMediaCards();
}

void BrowserWindow::UpdateMediaCards()
{
    const bigtime_t now = system_time();
    auto usable = [&](const Tab& tab) {
        return tab.view && !tab.processExited && tab.deferredURL.empty() && tab.id != fSelected && !tab.hidden && MayShow(tab) && fPictureInPictureTab != tab.id
            && fFullScreenTab != tab.id;
    };
    // The card's tab keeps it while it has media, paused or not; else the
    // tab that started playing last, a second ago or more.
    // A tab on a call gets the call card only.
    auto onCall = [](const Tab& tab) { return tab.capturingCamera || tab.capturingMicrophone; };
    Tab* media = FindTabByID(fMediaCardTab);
    if (media && (!usable(*media) || onCall(*media) || (!media->playingAudio && media->mediaVolume < 0 && media->mediaTitle.empty())))
        media = nullptr;
    bool waiting = false;
    for (auto& tab : fTabs) {
        if (!usable(tab) || onCall(tab) || !tab.playingAudio || tab.id == fMediaCardDismissed || (media && tab.audibleOrder <= media->audibleOrder))
            continue;
        if (now - tab.audibleSince < kAudibleDelay) { waiting = true; continue; }
        media = &tab;
    }
    const int64 before = fMediaCardTab;
    fMediaCardTab = media ? media->id : 0;
    if (fMediaCardTab != before && media) {
        media->mediaPosition = media->mediaDuration = -1;
        media->mediaPaused = !media->playingAudio;
    }
    std::vector<MediaCardLabel> cards;
    if (media) {
        MediaCardLabel card;
        card.tab = media->id;
        card.title = !media->mediaTitle.empty() ? media->mediaTitle : media->title;
        card.artist = !media->mediaTitle.empty() ? media->mediaArtist : AddressHost(media->url);
        card.artwork = media->mediaArtwork;
        card.icon = fFavicons->Icon(media->url);
        card.playing = (media->playingAudio || media->mediaVolume >= 0) && !media->mediaPaused;
        card.muted = media->audioMuted;
        card.session = media->mediaSession;
        card.video = media->mediaVideo;
        if (media->mediaDuration > 0 && media->mediaDuration < kLiveDuration && media->mediaPosition >= 0)
            card.position = float(std::clamp(media->mediaPosition / media->mediaDuration, 0.0, 1.0));
        cards.push_back(std::move(card));
    }
    // A call: the first tab that is not selected and uses the camera or
    // microphone. Shown at once.
    for (auto& tab : fTabs) {
        if (!usable(tab) || !onCall(tab)) continue;
        MediaCardLabel card;
        card.tab = tab.id;
        card.call = true;
        const std::string host = AddressHost(tab.url);
        card.title = host.empty() ? tab.title : "Call · " + host;
        card.icon = fFavicons->Icon(tab.url);
        card.camera = tab.capturingCamera;
        card.cameraMuted = tab.cameraMuted;
        card.microphone = tab.capturingMicrophone;
        card.microphoneMuted = tab.microphoneMuted;
        cards.push_back(std::move(card));
        break;
    }
    const bool vertical = fTabStrip && fTabStrip->Vertical();
    const bool any = !cards.empty();
    if (fTabStrip) fTabStrip->SetMediaCards(vertical ? std::move(cards) : std::vector<MediaCardLabel> { });
    // Keep the note reachable even with a sidebar card or just one tab.
    bool button = any;
    bool hasMedia = false;
    for (const auto& tab : fTabs) {
        if (!tab.view || tab.processExited || tab.hidden || !tab.deferredURL.empty() || !MayShow(tab)) continue;
        if (tab.mediaVolume >= 0 || tab.playingAudio) hasMedia = true;
        if (onCall(tab) || tab.mediaVolume >= 0) button = true;
        if (!tab.playingAudio) continue;
        if (now - tab.audibleSince >= kAudibleDelay) button = true;
        else waiting = true;
    }
    if (waiting && !fMediaWait) {
        BMessage wait(kMediaCardWait);
        fMediaWait = std::make_unique<BMessageRunner>(BMessenger(this), &wait, kAudibleDelay / 2);
    } else if (!waiting) fMediaWait.reset();
    if (fMediaButton && fMediaButton->IsHidden(fMediaButton) == button) {
        if (button) fMediaButton->Show();
        else fMediaButton->Hide();
    }
    const bool panel = fMediaPanel.IsValid() && !fLocked;
    if (panel) SendMediaPanelState();
    const bool poll = !fLocked && ((panel && hasMedia)
        || (media && media->playingAudio && vertical && fTabStrip->MediaCardsShown()));
    if (poll && !fMediaPoll) {
        BMessage tick(kMediaCardPoll);
        fMediaPoll = std::make_unique<BMessageRunner>(BMessenger(this), &tick, kPollInterval);
    } else if (!poll) fMediaPoll.reset();
    if (media && fMediaCardTab != before) ReadMedia(*media);
}

void BrowserWindow::PollMediaCard(bool discover)
{
    if (fLocked) return;
    const bool panel = fMediaPanel.IsValid();
    for (auto& tab : fTabs) {
        if (!tab.view || tab.processExited || tab.hidden || !tab.deferredURL.empty()) continue;
        if (tab.id == fMediaCardTab || (panel && (discover || tab.playingAudio || tab.mediaVolume >= 0)))
            ReadMedia(tab);
    }
}

void BrowserWindow::ReadMedia(Tab& tab, const std::string& command, int32 value)
{
    // Only these fixed command names and integer values enter the script.
    if (!command.empty() && command != "seek" && command != "volume" && command != "backward" && command != "forward") return;
    std::string script = std::string("JSON.stringify(") + kMediaControls + "('" + command + "'," + std::to_string(value);
    if (tab.id == fMediaCardTab) script += std::string(",") + kArtwork;
    script += "))";
    tab.view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(this), kMediaCardQuery, tab.loadGeneration, true);
}

void BrowserWindow::MediaCardResult(const BMessage& message)
{
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return;
    Tab* tab = FindTab(view);
    if (!tab || fLocked || tab->processExited || !tab->deferredURL.empty()
        || message.GetUInt64("generation", 0) != tab->loadGeneration) return;
    const auto data = nlohmann::json::parse(message.GetString("result", ""), nullptr, false);
    if (!data.is_object()) return;
    // Most tabs in the initial scan have no player. Avoid rebuilding the
    // list for each of them or caching metadata for inactive pages.
    if (!data.contains("volume") && tab->mediaVolume < 0 && !tab->playingAudio && tab->id != fMediaCardTab) return;
    tab->mediaTitle = data.value("title", std::string());
    tab->mediaArtist = data.value("artist", std::string());
    tab->mediaSession = data.value("session", false);
    tab->mediaVideo = data.value("video", false);
    tab->mediaPaused = data.value("paused", !tab->playingAudio);
    tab->mediaVolume = data.value("volume", -1);
    tab->mediaSeekable = data.value("seekable", false);
    tab->mediaPosition = data.value("time", -1.0);
    tab->mediaDuration = data.value("duration", -1.0);
    const auto source = data.value("artSource", std::string()).substr(0, 300);
    if (data.contains("artSource") && source != tab->mediaArtworkURL) {
        tab->mediaArtworkURL = source;
        tab->mediaArtwork.reset();
    }
    if (const auto art = data.value("art", std::string()); !art.empty())
        if (auto bitmap = DecodeArtwork(art)) tab->mediaArtwork = std::move(bitmap);
    UpdateMediaCards();
    if (fCardTab == tab->id) ShowTabCard(fCardTab, fCardFocused);
}

void BrowserWindow::MediaCardCommand(const BMessage& message)
{
    Tab* tab = FindTabByID(message.GetInt64("tab", 0));
    if (!tab || !tab->view || fLocked || tab->hidden || tab->processExited || !tab->deferredURL.empty()
        || message.GetUInt64("generation", tab->loadGeneration) != tab->loadGeneration) return;
    const std::string command = message.GetString("command", "");
    if (command == "show") SelectTab(tab->id);
    else if (command == "seek" || command == "volume" || command == "backward" || command == "forward") {
        ReadMedia(*tab, command, message.GetInt32("value", 0));
        return;
    } else if (command == "close") {
        fMediaCardDismissed = tab->id;
        fMediaCardTab = 0;
    } else if (command == "toggle" || command == "previous" || command == "next") {
        tab->view->SendMediaCommand(command.c_str());
        if (command == "toggle") tab->mediaPaused = !tab->mediaPaused;
    } else if (command == "mute") ToggleTabMute(tab->id);
    else if (command == "pip") {
        // The page's one video, as View › Picture in Picture does for the
        // selected tab.
        SelectTab(tab->id);
        BMessage pip(kPictureInPicture);
        PostMessage(&pip);
    } else if (command == "microphone")
        tab->view->SetCaptureMuted(BWebKitView::CAPTURE_MICROPHONE, !tab->microphoneMuted);
    else if (command == "camera")
        tab->view->SetCaptureMuted(BWebKitView::CAPTURE_CAMERA, !tab->cameraMuted);
    UpdateMediaCards();
    if (command == "toggle") ReadMedia(*tab);
}

void BrowserWindow::ToggleMediaPanel()
{
    if (fMediaPanel.IsValid()) {
        fMediaPanel.SendMessage(B_QUIT_REQUESTED);
        return;
    }
    if (fLocked) return;
    BRect anchor = Frame();
    anchor.bottom = anchor.top;
    if (fMediaButton && !fMediaButton->IsHidden()) anchor = fMediaButton->ConvertToScreen(fMediaButton->Bounds());
    fMediaPanel = OpenMediaPanel(this, anchor);
    UpdateMediaCards();
    PollMediaCard(true);
}

void BrowserWindow::SendMediaPanelState()
{
    BMessage state(kMediaPanelState);
    for (const auto& tab : fTabs) {
        if (!tab.view || tab.processExited || tab.hidden || !tab.deferredURL.empty()) continue;
        if (!tab.playingAudio && tab.mediaVolume < 0 && !tab.capturingMicrophone && !tab.capturingCamera) continue;
        BMessage row;
        row.AddInt64("tab", tab.id);
        row.AddUInt64("generation", tab.loadGeneration);
        const std::string host = AddressHost(tab.url);
        std::string title = tab.mediaTitle.empty() ? tab.title : tab.mediaTitle;
        if (!tab.mediaArtist.empty()) title += " — " + tab.mediaArtist;
        if (!host.empty() && title != host) title += " · " + host;
        row.AddString("title", title.empty() ? "Untitled tab" : title.c_str());
        row.AddBool("playing", tab.mediaVolume < 0 ? tab.playingAudio : !tab.mediaPaused);
        row.AddBool("muted", tab.audioMuted);
        row.AddBool("session", tab.mediaSession);
        row.AddBool("video", tab.mediaVideo);
        row.AddDouble("time", tab.mediaPosition);
        row.AddDouble("duration", tab.mediaDuration);
        row.AddBool("seekable", tab.mediaSeekable);
        row.AddInt32("volume", tab.mediaVolume);
        if (tab.capturingMicrophone) row.AddBool("microphone", tab.microphoneMuted);
        if (tab.capturingCamera) row.AddBool("camera", tab.cameraMuted);
        state.AddMessage("row", &row);
    }
    fMediaPanel.SendMessage(&state, static_cast<BHandler*>(nullptr), 0);
}

} // namespace summit
#endif

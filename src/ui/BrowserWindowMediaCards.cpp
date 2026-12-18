// Media and call cards (#646, docs/browser-ui.md): at the foot of the tab
// sidebar, the most recent tab that plays sound and is not selected gets a
// card (title, artist, artwork, play/pause, previous/next where the page
// has a Media Session, mute, Picture in Picture for its one video, a
// progress line), and a tab on a call one with its microphone and camera.
// Across the top, a music note in the tab row offers the same as a menu.
// A media card shows once its tab has played for a second (not for a
// notification's ping) and hides while its tab is selected, in Picture in
// Picture or full screen. The page is read (one small script in the
// browser's isolated world) once a second while its card is shown and it
// plays, and never otherwise: nothing runs while nothing plays.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "FaviconCache.h"
#include "core/Address.h"
#include <Bitmap.h>
#include <Button.h>
#include <DataIO.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <PopUpMenu.h>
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

// What the card shows of the page: its Media Session metadata, its playing
// (or last played) media element, whether it has exactly one video for
// Picture in Picture, and its artwork as a 64-pixel PNG once loaded (from
// the page's own artwork address, as the page loads it; not repeated).
constexpr const char* kMediaCardScript = R"JS((() => {
  const w = window, session = navigator.mediaSession, meta = session && session.metadata;
  const media = Array.from(document.querySelectorAll('video, audio'));
  const element = media.find(e => !e.paused && !e.muted) || media.find(e => !e.paused) || media.find(e => e.currentTime > 0) || null;
  const videos = media.filter(e => e.localName === 'video' && e.readyState > 0 && !e.disablePictureInPicture);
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
  const result = { title: meta ? String(meta.title || '') : '', artist: meta ? String(meta.artist || '') : '', session: !!meta,
    artSource: art, time: element ? element.currentTime : -1,
    duration: element && isFinite(element.duration) ? element.duration : -1,
    paused: element ? element.paused : true, video: videos.length === 1 };
  if (w.__summitCardArt && !w.__summitCardArtSent) { result.art = w.__summitCardArt; w.__summitCardArtSent = true; }
  return JSON.stringify(result);
})())JS";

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
    case kMediaMenu: {
        BPoint where;
        if (fMediaButton) where = fMediaButton->ConvertToScreen(BPoint(0, fMediaButton->Bounds().bottom + 1));
        ShowMediaMenu(where);
        return true;
    }
    case B_WEBKIT_JAVASCRIPT_RESULT:
        if (message.GetUInt64("identifier", 0) != kMediaCardQuery) return false;
        MediaCardResult(message);
        return true;
    }
    return false;
}

void BrowserWindow::LookStateChanged(Tab& tab, const BMessage& message, bool wasPlaying)
{
    PageColorsChanged(tab, message);
    ApplyTweakTextSize(tab);
    // A paused tab that goes to another page leaves its card.
    if (tab.id == fMediaCardTab && !tab.playingAudio && tab.loading) {
        tab.mediaTitle.clear();
        tab.mediaArtist.clear();
        tab.mediaArtwork.reset();
        tab.mediaArtworkURL.clear();
        tab.mediaPosition = tab.mediaDuration = -1;
        tab.mediaSession = tab.mediaVideo = false;
    }
    if (tab.playingAudio && !wasPlaying) {
        tab.audibleSince = system_time();
        tab.audibleOrder = ++fAudibleOrder;
        if (fMediaCardDismissed == tab.id) fMediaCardDismissed = 0;
    }
    // Cheap (the strip redraws only when a card changes), and catches a
    // call that ended as well as one that started.
    UpdateMediaCards();
}

void BrowserWindow::UpdateMediaCards()
{
    const bigtime_t now = system_time();
    auto usable = [&](const Tab& tab) {
        return tab.view && !tab.processExited && tab.deferredURL.empty() && tab.id != fSelected && !tab.hidden && fPictureInPictureTab != tab.id
            && fFullScreenTab != tab.id;
    };
    // The card's tab keeps it while it has media, paused or not; else the
    // tab that started playing last, a second ago or more.
    // A tab on a call gets the call card only.
    auto onCall = [](const Tab& tab) { return tab.capturingCamera || tab.capturingMicrophone; };
    Tab* media = FindTabByID(fMediaCardTab);
    if (media && (!usable(*media) || onCall(*media) || (!media->playingAudio && media->mediaTitle.empty() && media->mediaDuration < 0)))
        media = nullptr;
    bool waiting = false;
    for (auto& tab : fTabs) {
        if (!usable(tab) || onCall(tab) || !tab.playingAudio || tab.id == fMediaCardDismissed || (media && tab.audibleOrder <= media->audibleOrder))
            continue;
        if (now - tab.audibleSince < kAudibleDelay) { waiting = true; continue; }
        media = &tab;
    }
    if (waiting && !fMediaWait) {
        BMessage wait(kMediaCardWait);
        fMediaWait = std::make_unique<BMessageRunner>(BMessenger(this), &wait, kAudibleDelay / 2);
    } else if (!waiting) fMediaWait.reset();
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
        card.playing = media->playingAudio && !media->mediaPaused;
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
    // Across the top (or a sidebar too short for cards): the tab row's note.
    const bool button = any && !(vertical && fTabStrip->MediaCardsShown());
    if (fMediaButton && fMediaButton->IsHidden() == button) {
        if (button) fMediaButton->Show();
        else fMediaButton->Hide();
    }
    // Read the page once a second while its card shows it playing; for the
    // tab row's menu (no progress line), once when the tab is chosen.
    const bool poll = media && media->playingAudio && vertical && fTabStrip->MediaCardsShown();
    if (poll && !fMediaPoll) {
        BMessage tick(kMediaCardPoll);
        fMediaPoll = std::make_unique<BMessageRunner>(BMessenger(this), &tick, kPollInterval);
        PollMediaCard();
    } else if (!poll) {
        fMediaPoll.reset();
        if (media && fMediaCardTab != before) PollMediaCard();
    }
}

void BrowserWindow::PollMediaCard()
{
    Tab* tab = FindTabByID(fMediaCardTab);
    if (!tab || !tab->view || tab->processExited) return;
    tab->view->EvaluateJavaScriptIsolated(kMediaCardScript, BMessenger(this), kMediaCardQuery, tab->loadGeneration, true);
}

void BrowserWindow::MediaCardResult(const BMessage& message)
{
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return;
    Tab* tab = FindTab(view);
    if (!tab || tab->id != fMediaCardTab) return;
    const auto data = nlohmann::json::parse(message.GetString("result", ""), nullptr, false);
    if (!data.is_object()) return;
    auto text = [&](const char* key) {
        auto value = data.value(key, std::string());
        if (value.size() > 300) value.resize(300);
        return value;
    };
    tab->mediaTitle = text("title");
    tab->mediaArtist = text("artist");
    tab->mediaSession = data.value("session", false);
    tab->mediaVideo = data.value("video", false);
    tab->mediaPaused = data.value("paused", true);
    tab->mediaPosition = data.value("time", -1.0);
    tab->mediaDuration = data.value("duration", -1.0);
    const auto source = text("artSource");
    if (source != tab->mediaArtworkURL) {
        tab->mediaArtworkURL = source;
        tab->mediaArtwork.reset();
    }
    if (const auto art = data.value("art", std::string()); !art.empty())
        if (auto bitmap = DecodeArtwork(art)) tab->mediaArtwork = std::move(bitmap);
    UpdateMediaCards();
}

void BrowserWindow::MediaCardCommand(const BMessage& message)
{
    Tab* tab = FindTabByID(message.GetInt64("tab", 0));
    if (!tab || !tab->view) return;
    const std::string command = message.GetString("command", "");
    if (command == "show") SelectTab(tab->id);
    else if (command == "close") {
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
    if (command == "toggle") PollMediaCard();
}

void BrowserWindow::ShowMediaMenu(BPoint where)
{
    auto* menu = new BPopUpMenu("media", false, false);
    auto item = [&](const char* label, int64 tab, const char* command, bool enabled = true) {
        auto* message = new BMessage(kMediaCardCommand);
        message->AddInt64("tab", tab);
        message->AddString("command", command);
        auto* added = new BMenuItem(label, message);
        added->SetEnabled(enabled);
        menu->AddItem(added);
    };
    if (Tab* tab = FindTabByID(fMediaCardTab); tab && tab->id != fSelected) {
        const std::string title = tab->mediaTitle.empty() ? tab->title
            : tab->mediaArtist.empty() ? tab->mediaTitle : tab->mediaTitle + " — " + tab->mediaArtist;
        auto* heading = new BMenuItem(title.substr(0, 80).c_str(), nullptr);
        heading->SetEnabled(false);
        menu->AddItem(heading);
        const bool playing = tab->playingAudio && !tab->mediaPaused;
        item(playing ? "Pause" : "Play", tab->id, "toggle");
        if (tab->mediaSession) {
            item("Previous", tab->id, "previous");
            item("Next", tab->id, "next");
        }
        item(tab->audioMuted ? "Unmute Tab" : "Mute Tab", tab->id, "mute");
        if (tab->mediaVideo) item("Picture in Picture", tab->id, "pip");
        item("Show Tab", tab->id, "show");
    }
    for (auto& tab : fTabs) {
        if (tab.id == fSelected || !(tab.capturingCamera || tab.capturingMicrophone)) continue;
        if (menu->CountItems()) menu->AddSeparatorItem();
        const std::string host = AddressHost(tab.url);
        auto* heading = new BMenuItem((host.empty() ? tab.title : "Call · " + host).c_str(), nullptr);
        heading->SetEnabled(false);
        menu->AddItem(heading);
        if (tab.capturingMicrophone) item(tab.microphoneMuted ? "Turn On Microphone" : "Mute Microphone", tab.id, "microphone");
        if (tab.capturingCamera) item(tab.cameraMuted ? "Turn On Camera" : "Turn Off Camera", tab.id, "camera");
        item("Show Tab", tab.id, "show");
        break;
    }
    if (!menu->CountItems()) { delete menu; return; }
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, true, true);
}

} // namespace summit
#endif

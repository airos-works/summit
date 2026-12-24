#include "AutoPictureInPicture.h"

#include "PageScriptText.h"
#include "SiteDefaults.h"

#include <algorithm>
#include <utility>

namespace summit::autopip {

const char* const kScript = R"js((() => {
if (globalThis.summitAutoPip) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitAutoPip;
if (!handler || !globalThis.HTMLVideoElement) return;
const frame = String(Math.floor(Math.random() * 1e15));
const prefix = String(Math.floor(Math.random() * 1e8) + 1e8);
// How the engine finds the video: kVideoMarks (ui/PageScripts.h), else an attribute.
const marks = globalThis.summitVideoMarks || { get: (video) => video.dataset.summitPip || '',
  set: (video, token) => { video.dataset.summitPip = token; }, clear: (video) => { delete video.dataset.summitPip; } };
let next = 0, timer = 0, sent = '', watched = null, stopped = false;
const post = (message) => {
  const text = JSON.stringify(message);
  if (text === sent) return;
  sent = text;
  try { Promise.resolve(handler.postMessage(text)).catch(() => {}); } catch (error) { }
};
const describe = (video) => {
  const box = video.getBoundingClientRect(), stream = video.srcObject instanceof MediaStream ? video.srcObject : null;
  let own = false, silent = false;
  try {
    const tracks = stream ? stream.getVideoTracks() : [];
    own = tracks.length > 0 && tracks.every((track) => !!(track.getSettings && track.getSettings().deviceId));
    // An engine that lists no tracks at all (Haiku's) says nothing about
    // sound; whether the tab is audible decides then.
    silent = stream ? !stream.getAudioTracks().length
      : video.readyState > 0 && !!(video.videoTracks && video.videoTracks.length) && !!video.audioTracks && !video.audioTracks.length;
  } catch (error) { }
  return { playing: !video.paused && !video.ended && video.readyState > 0, sound: !video.muted && video.volume > 0 && !silent,
    stream: !!stream, own, live: !stream && video.duration === Infinity, seconds: isFinite(video.duration) ? video.duration : 0,
    width: Math.round(box.width), height: Math.round(box.height) };
};
const look = () => {
  timer = 0;
  if (stopped) return;
  let best = null, about = null, most = 0;
  for (const video of document.querySelectorAll('video')) {
    if (video.readyState === 0 || video.hasAttribute('disablepictureinpicture')) continue;
    const now = describe(video), area = now.width * now.height;
    // Playing before paused, others before one's own camera, then the largest.
    const score = area * (now.playing ? 1e6 : 1) * (now.own ? 1e-4 : 1) * (now.sound || now.stream ? 100 : 1);
    if (area && score > most) { best = video; about = now; most = score; }
  }
  if (best !== watched && sizes) {
    if (watched) sizes.unobserve(watched);
    if (best) sizes.observe(best);
  }
  watched = best;
  if (!best || !about.playing) { if (sent) post({ frame }); return; }
  if (!marks.get(best)) marks.set(best, prefix + String(++next));
  post({ frame, token: marks.get(best), ...about });
};
const soon = () => { if (!timer) timer = setTimeout(look, 100); };
const sizes = globalThis.ResizeObserver ? new ResizeObserver(soon) : null;
const events = new AbortController(), options = { capture: true, passive: true, signal: events.signal };
for (const type of ['playing', 'pause', 'ended', 'emptied', 'volumechange', 'durationchange', 'loadeddata'])
  document.addEventListener(type, (event) => { if (event.isTrusted && event.target instanceof HTMLVideoElement) soon(); }, options);
addEventListener('pagehide', () => { if (sent) post({ frame }); }, options);
addEventListener('pageshow', (event) => { if (event.persisted) { sent = ''; soon(); } }, options);
const stop = () => { stopped = true; clearTimeout(timer); events.abort(); if (sizes) sizes.disconnect(); delete globalThis.summitAutoPip; };
globalThis.summitAutoPip = { stop };
if (document.readyState !== 'loading') soon();
})();)js";

const char* const kStopScript = "(() => { if (globalThis.summitAutoPip) summitAutoPip.stop(); })();";

bool AllowedOn(const Settings& settings, std::string_view url)
{
    return settings.enabled && !SiteMuted(settings.offSites, url);
}

bool SetAllowedOn(Settings& settings, std::string_view url, bool allowed)
{
    return SetSiteMuted(settings.offSites, url, !allowed);
}

nlohmann::json ToJson(const Settings& settings)
{
    return { { "enabled", settings.enabled }, { "offSites", settings.offSites } };
}

Settings FromJson(const nlohmann::json& json)
{
    Settings settings;
    if (!json.is_object()) return settings;
    settings.enabled = pagescript::Flag(json, "enabled");
    if (const auto sites = json.find("offSites"); sites != json.end() && sites->is_array())
        for (const auto& site : *sites) {
            if (settings.offSites.size() >= 10000) break;
            if (site.is_string() && !site.get_ref<const std::string&>().empty() && site.get_ref<const std::string&>().size() < 256)
                settings.offSites.insert(site.get<std::string>());
        }
    return settings;
}

bool Qualifies(const Video& video, const TabState& tab)
{
    if (!video.playing || video.token.empty() || tab.fullscreen || tab.muted) return false;
    if (video.width < kMinimumWidth || video.height < kMinimumHeight) return false;
    // A call: its picture often has no sound of its own (another element
    // plays that), and one's own camera alone is nothing to watch.
    if (video.stream) return !video.own && (tab.audible || tab.capturing);
    return video.sound && tab.audible && (video.live || video.seconds >= kMinimumSeconds);
}

void Controller::PageMessage(uint64_t tab, std::string_view text)
{
    if (!tab || text.size() > 4096) return;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return;
    const auto frame = pagescript::Text(json, "frame", 32);
    if (frame.empty()) return;
    Video video;
    video.token = pagescript::Text(json, "token", 64);
    if (video.token.empty() || video.token.size() > 20 || !std::all_of(video.token.begin(), video.token.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        if (auto page = fPages.find(tab); page != fPages.end()) page->second.frames.erase(frame);
        return;
    }
    video.playing = pagescript::Flag(json, "playing");
    video.sound = pagescript::Flag(json, "sound");
    video.stream = pagescript::Flag(json, "stream");
    video.own = pagescript::Flag(json, "own");
    video.live = pagescript::Flag(json, "live");
    video.seconds = pagescript::Number(json, "seconds");
    video.width = pagescript::Number(json, "width");
    video.height = pagescript::Number(json, "height");
    auto& frames = fPages[tab].frames;
    if (frames.size() >= 32 && !frames.count(frame)) return;
    frames[frame] = std::move(video);
}

void Controller::PageGone(uint64_t tab)
{
    fPages.erase(tab);
}

std::optional<std::string> Controller::TabLeft(uint64_t tab, const TabState& state, const Settings& settings)
{
    // What the person opened stays, whichever tab it is from.
    if (fTab && !fAutomatic) return std::nullopt;
    if (!tab || fTab == tab || !AllowedOn(settings, state.url)) return std::nullopt;
    const auto page = fPages.find(tab);
    if (page == fPages.end() || page->second.refused) return std::nullopt;
    const Video* best = nullptr;
    for (const auto& [frame, video] : page->second.frames)
        if (Qualifies(video, state) && (!best || video.width * video.height > best->width * best->height)) best = &video;
    if (!best) return std::nullopt;
    fTab = tab;
    fAutomatic = true;
    return best->token;
}

bool Controller::TabShown(uint64_t tab)
{
    if (!tab || fTab != tab || !fAutomatic) return false;
    fTab = 0;
    return true;
}

void Controller::OpenedByHand(uint64_t tab)
{
    fTab = tab;
    fAutomatic = false;
}

void Controller::Closed(bool byPerson)
{
    if (byPerson && fTab && fAutomatic)
        if (auto page = fPages.find(fTab); page != fPages.end()) page->second.refused = true;
    fTab = 0;
}

} // namespace summit::autopip

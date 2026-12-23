#include "VideoCodecHelp.h"

#include "PageScriptText.h"

namespace summit::videocodecs {

namespace {

// What the page's videos say. A video without a decoder for its picture
//  - has no source it can use (NETWORK_NO_SOURCE), also when a player gave up
//    on Media Source, or an error that is not one of loading;
//  - or plays its sound with a picture of 0 × 0 and no video track;
//  - or waits for a Media Source that the page never fills.
// Players are often in shadow trees (Reddit's), whose events do not come out:
// the page is looked over from time to time, custom elements only, and less
// often where that takes long.
const char* const kScript = R"js((options) => {
if (globalThis.summitVideoHelp) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitVideoHelp;
if (!handler || !globalThis.HTMLVideoElement) return;
const shown = new Map(), since = new WeakMap(), closed = new WeakSet(), answers = new Map();
const events = new AbortController(), listen = { capture: true, passive: true, signal: events.signal };
const started = Date.now();
let timer = 0, due = 0, stopped = false;
const send = (action) => { try { Promise.resolve(handler.postMessage(JSON.stringify({ action }))).catch(() => {}); } catch (error) { } };

const soundOnly = /\.(m4a|m4b|mp3|og[ga]|opus|aac|wav|flac|weba)$/i;
const pathOf = (url) => { try { return new URL(url).pathname; } catch (error) { return ''; } };
// Why a video shows nothing, when a missing decoder can be the reason.
const trouble = (video) => {
  if (video.videoWidth > 0 || video.mediaKeys) return null;
  if (globalThis.MediaStream && video.srcObject instanceof MediaStream) return null;
  const sources = [...video.children].filter((child) => child.localName === 'source');
  const url = video.currentSrc || video.src || (sources[0] && sources[0].src) || '';
  if (!url) return null;
  const types = sources.map((source) => source.type || ''), all = types.join(' ');
  const refused = types.length > 0 && types.every((type) => type && !video.canPlayType(type));
  const named = refused ? (/hvc1|hev1|hevc|h265/i.test(all) ? 'hevc' : /avc[13]|h264/i.test(all) ? 'h264' : '') : '';
  const blob = url.startsWith('blob:');
  // Players with every common decoder at hand fail for other reasons.
  if (blob && options.h264) return null;
  if (video.networkState === 3 || (video.error && video.error.code >= 3)) {
    // GStreamer's resource errors: not found, refused, no connection.
    if (video.error && /^R\d/.test(video.error.message || '')) return null;
    return { kind: 'failed', url, named, wait: 1500, ask: !blob && !refused };
  }
  if (video.readyState >= 2 && !(video.videoTracks && video.videoTracks.length)) {
    if (soundOnly.test(pathOf(url)) || types.some((type) => type.startsWith('audio/'))) return null;
    return { kind: 'sound', url, named, wait: 2500 };
  }
  if (blob && video.readyState === 0 && video.networkState === 2 && (video.autoplay || !video.paused))
    return { kind: 'waiting', url, named, wait: 10000 };
  return null;
};
// Whether the video's file is there at all: a dead link or a blocked address
// is no matter of codecs. What another site does not tell counts as there.
const reachable = (url) => {
  if (answers.has(url)) return answers.get(url);
  answers.set(url, undefined);
  const ask = async (mode) => {
    const stop = new AbortController(), late = setTimeout(() => stop.abort(), 8000);
    try {
      const answer = await fetch(url, { mode, signal: stop.signal, credentials: mode === 'cors' ? 'same-origin' : 'include' });
      return answer.type === 'opaque' || answer.ok;
    } finally { clearTimeout(late); stop.abort(); }
  };
  ask('cors').catch(() => ask('no-cors')).catch(() => false).then((there) => { answers.set(url, there); soon(50); });
  return undefined;
};

const installs = (found) => {
  if (found.named === 'hevc') return options.adds.hevc;
  return options.h264 ? options.adds.hevc || options.adds.mpeg4 : options.adds.h264;
};
const words = (found) => {
  if (options.phase === 'restart' && installs(found))
    return ['Video codecs are installed', 'Quit Summit and open it again to use them.'];
  const title = found.kind === 'sound' ? 'This video’s picture cannot be shown' : 'This video cannot be played';
  if (options.phase === 'installing' && installs(found)) return [title, 'Installing video codecs…'];
  if (found.named === 'hevc' && !options.hevc) return [title, 'It needs HEVC (H.265), which this computer cannot play yet.'];
  if (!options.h264)
    return [title, found.named === 'h264' ? 'It needs H.264, which this computer cannot play yet.'
      : 'It probably needs H.264, which this computer cannot play yet.'];
  return [title, 'It may need a codec this computer lacks' + (options.hevc ? '.' : ', such as HEVC (H.265).')];
};
const place = (video, host) => {
  const box = video.getBoundingClientRect(), style = host.style;
  const set = (name, value) => { if (style.getPropertyValue(name) !== value) style.setProperty(name, value, 'important'); };
  set('width', box.width + 'px');
  set('height', box.height + 'px');
  const now = host.getBoundingClientRect();
  const left = (parseFloat(style.left) || 0) + box.left - now.left, top = (parseFloat(style.top) || 0) + box.top - now.top;
  if (Math.abs(box.left - now.left) > .5) set('left', left + 'px');
  if (Math.abs(box.top - now.top) > .5) set('top', top + 'px');
};
const show = (video, found) => {
  const host = document.createElement('div');
  host.style.cssText = 'all: initial !important; position: absolute !important; left: 0px !important; top: 0px !important; '
    + 'z-index: 2147483647 !important; pointer-events: none !important; display: block !important;';
  const root = host.attachShadow({ mode: 'closed' });
  const make = (name, parent, text, kind) => {
    const made = document.createElement(name);
    if (text) made.textContent = text;
    if (kind) made.className = kind;
    parent.append(made);
    return made;
  };
  const sheet = make('style', root);
  sheet.textContent = `
    :host { color-scheme: dark; }
    .area { box-sizing: border-box; width: 100%; height: 100%; padding: 8px; display: flex; align-items: center; justify-content: center; overflow: hidden; }
    .card { box-sizing: border-box; position: relative; max-width: min(400px, 100%); max-height: 100%; overflow: auto; padding: 12px 14px;
      border-radius: 12px; background: rgba(28, 30, 36, .96); color: #fff; font: 14px/1.4 system-ui, sans-serif; text-align: start;
      box-shadow: 0 2px 14px rgba(0, 0, 0, .5); pointer-events: auto; cursor: default; }
    b { display: block; font-weight: 600; padding-inline-end: 26px; }
    p { margin: 3px 0 0; color: #d5d8df; }
    .small > p { display: none; }
    .row { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 10px; }
    button { font: 600 13px/1.2 system-ui, sans-serif; border: 0; border-radius: 8px; padding: 8px 10px; cursor: pointer;
      background: rgba(255, 255, 255, .16); color: #fff; }
    button:hover { background: rgba(255, 255, 255, .26); }
    button.main { background: #3584e4; } button.main:hover { background: #4a92ea; }
    button.close { position: absolute; top: 6px; right: 6px; width: 28px; height: 28px; padding: 0; background: none; font-size: 18px; font-weight: 400; }
    button.close:hover { background: rgba(255, 255, 255, .16); }
    button:focus-visible { outline: 2px solid #fff; outline-offset: 1px; }`;
  const card = make('div', make('div', root, '', 'area'), '', video.getBoundingClientRect().height < 150 ? 'card small' : 'card');
  const [title, text] = words(found);
  card.setAttribute('role', 'group');
  card.setAttribute('aria-label', title);
  make('b', card, title);
  make('p', card, text);
  // A click belongs to the message, not to the player under it.
  for (const type of ['click', 'dblclick', 'mousedown', 'mouseup', 'pointerdown', 'pointerup', 'touchstart', 'touchend', 'keydown', 'keyup'])
    host.addEventListener(type, (event) => event.stopPropagation(), { signal: events.signal });
  const button = (parent, label, kind, run) => {
    const made = make('button', parent, label, kind);
    made.type = 'button';
    made.addEventListener('click', (event) => { if (event.isTrusted) { event.preventDefault(); run(); } });
    return made;
  };
  if (options.phase !== 'restart' || !installs(found)) {
    const row = make('div', card, '', 'row');
    if (installs(found) && options.phase === 'idle') button(row, 'Install Codecs…', 'main', () => send('install'));
    button(row, 'How to Fix This', '', () => send('help'));
  }
  button(card, '×', 'close', () => { closed.add(video); hide(video); }).setAttribute('aria-label', 'Close');
  video.after(host);
  shown.set(video, host);
  place(video, host);
  if (sizes) sizes.observe(video);
};
const hide = (video) => {
  const host = shown.get(video);
  if (!host) return;
  host.remove();
  shown.delete(video);
  if (sizes) sizes.unobserve(video);
};

// Every video of the page and of its open shadow trees.
const videosIn = (root, into, depth) => {
  into.push(...root.querySelectorAll('video'));
  if (depth > 12) return into;
  // XPath takes no shadow root, only what is in it.
  for (const from of root === document ? [document] : root.children) {
    const custom = document.evaluate('descendant-or-self::*[contains(local-name(), "-")]', from, null, 7, null);
    for (let i = 0; i < custom.snapshotLength; ++i) {
      const inner = custom.snapshotItem(i).shadowRoot;
      if (inner) videosIn(inner, into, depth + 1);
    }
  }
  return into;
};
const look = () => {
  timer = 0;
  if (stopped || document.hidden) return;
  try { lookOver(); } catch (error) { soon(10000); }
};
const lookOver = () => {
  const from = performance.now(), now = Date.now(), videos = videosIn(document, [], 0);
  let next = 0;
  const again = (ms) => { next = next ? Math.min(next, ms) : ms; };
  for (const video of [...shown.keys()])
    if (!video.isConnected || !shown.get(video).isConnected) hide(video);
  for (const video of videos) {
    const found = trouble(video);
    if (!found) { since.delete(video); hide(video); continue; }
    if (closed.has(video)) continue;
    const box = video.getBoundingClientRect();
    if (box.width < 200 || box.height < 110) { hide(video); continue; }
    const key = found.kind + ' ' + found.url, before = since.get(video);
    if (!before || before.key !== key) { since.set(video, { key, at: now }); hide(video); again(found.wait); continue; }
    if (shown.has(video)) { place(video, shown.get(video)); continue; }
    if (now - before.at < found.wait) { again(found.wait - (now - before.at)); continue; }
    // One that is not in view yet can wait.
    if (box.bottom < -innerHeight || box.top > 2 * innerHeight) continue;
    if (found.ask && !reachable(found.url)) continue;
    show(video, found);
  }
  const cost = performance.now() - from;
  const usual = now - started < 20000 ? 2000 : videos.length ? 4000 : 10000;
  soon(Math.max(next ? Math.min(next + 20, usual) : usual, cost * (next ? 50 : 200)));
};
const soon = (ms) => {
  if (stopped) return;
  const at = Date.now() + ms;
  if (timer && due <= at) return;
  clearTimeout(timer);
  due = at;
  timer = setTimeout(look, ms);
};
const sizes = globalThis.ResizeObserver ? new ResizeObserver(() => { for (const [video, host] of shown) place(video, host); }) : null;
for (const type of ['error', 'loadedmetadata', 'emptied', 'stalled'])
  document.addEventListener(type, (event) => { if (event.target instanceof HTMLVideoElement || event.target.localName === 'source') soon(100); }, listen);
document.addEventListener('click', () => soon(700), listen);
document.addEventListener('visibilitychange', () => soon(200), listen);
addEventListener('pageshow', () => soon(500), listen);
globalThis.summitVideoHelp = { stop() {
  stopped = true;
  clearTimeout(timer);
  events.abort();
  for (const video of [...shown.keys()]) hide(video);
  if (sizes) sizes.disconnect();
  delete globalThis.summitVideoHelp;
} };
soon(document.readyState === 'loading' ? 1500 : 300);
})js";

// The value of a line KEY=VALUE, without quotes.
std::string Field(std::string_view text, std::string_view key)
{
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (!line.starts_with(key) || line.size() <= key.size() || line[key.size()] != '=') continue;
        line.remove_prefix(key.size() + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() >= 2 && (line.front() == '"' || line.front() == '\'') && line.back() == line.front())
            line = line.substr(1, line.size() - 2);
        return std::string(line);
    }
    return {};
}

bool HasWord(std::string_view words, std::string_view word)
{
    while (!words.empty()) {
        const auto end = words.find(' ');
        if (words.substr(0, end) == word) return true;
        words = end == std::string_view::npos ? std::string_view() : words.substr(end + 1);
    }
    return false;
}

const char* PhaseName(Phase phase)
{
    return phase == Phase::Installing ? "installing" : phase == Phase::Restart ? "restart" : "idle";
}

} // namespace

const char* const kStopScript = "(() => { if (globalThis.summitVideoHelp) summitVideoHelp.stop(); })();";

std::string ToLine(const Codecs& codecs)
{
    return std::string("video-codecs h264=") + (codecs.h264 ? '1' : '0') + " hevc=" + (codecs.hevc ? '1' : '0') + " mpeg4=" + (codecs.mpeg4 ? '1' : '0');
}

std::optional<Codecs> FromLine(std::string_view text)
{
    const auto start = text.find("video-codecs ");
    if (start == std::string_view::npos) return std::nullopt;
    text.remove_prefix(start);
    text = text.substr(0, text.find('\n'));
    for (int bits = 0; bits < 8; ++bits) {
        const Codecs codecs { bool(bits & 1), bool(bits & 2), bool(bits & 4) };
        if (text == ToLine(codecs)) return codecs;
    }
    return std::nullopt;
}

System SystemOf(std::string_view osRelease, bool ostree, bool appImage)
{
    if (appImage) return System::AppImage;
    const auto words = Field(osRelease, "ID") + ' ' + Field(osRelease, "ID_LIKE");
    // RHEL and its rebuilds name Fedora too, but have other repositories.
    if (HasWord(words, "fedora") && !HasWord(words, "rhel") && !HasWord(words, "centos"))
        return ostree ? System::FedoraImage : System::Fedora;
    if (ostree) return System::Other;
    if (HasWord(words, "ubuntu")) return System::Ubuntu;
    if (HasWord(words, "debian")) return System::Debian;
    return System::Other;
}

std::string HelpPage(System system)
{
    const char* part = "";
    switch (system) {
    case System::Fedora: part = "#fedora"; break;
    case System::FedoraImage: part = "#fedora-atomic"; break;
    case System::Debian:
    case System::Ubuntu: part = "#debian-ubuntu"; break;
    case System::AppImage: part = "#appimage"; break;
    case System::Other: break;
    }
    return std::string("https://summitbrowser.works/linux-codecs/") + part;
}

std::optional<Installer> InstallerFor(System system, const Codecs& codecs)
{
    Installer installer;
    if (system == System::Fedora) {
        // Cisco's OpenH264, from the repository Fedora enables for it, takes
        // the place of the stand-in. Fedora's FFmpeg has no HEVC.
        if (codecs.h264 && codecs.mpeg4) return std::nullopt;
        installer.command = { "/usr/bin/dnf", "-y", "install", "openh264", "gstreamer1-plugin-openh264", "gstreamer1-plugin-libav" };
        installer.terminal = "sudo dnf install openh264 gstreamer1-plugin-openh264 gstreamer1-plugin-libav";
        installer.adds = { !codecs.h264, false, !codecs.mpeg4 };
        return installer;
    }
    if (system == System::Debian || system == System::Ubuntu) {
        if (!Missing(codecs)) return std::nullopt;
        // Fresh lists first: a package that was replaced since is not found
        // any more. A repository that does not answer stops nothing.
        installer.command = { "/bin/sh", "-c", "apt-get update; DEBIAN_FRONTEND=noninteractive apt-get -y -o DPkg::Lock::Timeout=120 install "
            "gstreamer1.0-libav gstreamer1.0-plugins-bad" };
        installer.terminal = "sudo apt install gstreamer1.0-libav gstreamer1.0-plugins-bad";
        installer.adds = { !codecs.h264, !codecs.hevc, !codecs.mpeg4 };
        return installer;
    }
    return std::nullopt;
}

std::string StatusText(System system, const Codecs& codecs, Phase phase)
{
    if (phase == Phase::Installing) return "Installing…";
    if (phase == Phase::Restart) return "Installed. Quit Summit and open it again to use them.";
    if (!codecs.h264)
        return codecs.hevc ? "H.264 is missing: videos on many sites will not play."
            : "H.264 and HEVC are missing: videos on many sites will not play.";
    if (!codecs.hevc)
        return system == System::Fedora || system == System::FedoraImage
            ? "H.264 plays. HEVC (H.265) is missing: Fedora does not have it, Help says where it is."
            : "H.264 plays. HEVC (H.265) is missing.";
    if (!codecs.mpeg4) return "H.264 and HEVC play. FFmpeg’s decoders, for older formats, are missing.";
    return "This computer plays H.264, HEVC and older formats.";
}

std::string PageScript(System system, const Codecs& codecs, Phase phase)
{
    const auto installer = InstallerFor(system, codecs);
    const auto adds = installer ? installer->adds : Codecs { false, false, false };
    return '(' + std::string(kScript) + ")(" + pagescript::Literal({
        { "h264", codecs.h264 }, { "hevc", codecs.hevc }, { "mpeg4", codecs.mpeg4 }, { "phase", PhaseName(phase) },
        { "adds", { { "h264", adds.h264 }, { "hevc", adds.hevc }, { "mpeg4", adds.mpeg4 } } },
    }) + ");";
}

std::optional<Action> ParseMessage(std::string_view text)
{
    if (text.size() > 256) return std::nullopt;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return std::nullopt;
    const auto action = pagescript::Text(json, "action", 16);
    if (action == "install") return Action::Install;
    if (action == "help") return Action::Help;
    return std::nullopt;
}

} // namespace summit::videocodecs

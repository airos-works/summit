#pragma once

namespace summit {

// Run in the browser's isolated world. A tab has one transport, just like
// its media keys. Ignore unplayed preloaders and finished clips. Keep a
// paused player, including at zero after a seek back to the start.
inline constexpr char kMediaControls[] = R"JS(((command, value, artwork) => {
  const session = navigator.mediaSession, meta = session && session.metadata;
  const media = Array.from(document.querySelectorAll('video, audio'));
  const active = media.filter(e => !e.ended && !e.error && e.readyState > 0);
  const element = active.find(e => !e.paused && !e.muted && e.volume > 0)
    || active.find(e => !e.paused)
    || active.find(e => Object.hasOwn(e, 'summitPausedSource') && e.summitPausedSource === e.currentSrc)
    || active.find(e => e.played.length);
  const result = { title: String(meta?.title || '').slice(0, 300), artist: String(meta?.artist || '').slice(0, 300),
    session: !!meta, video: media.filter(e => e.localName === 'video' && e.readyState > 0 && !e.disablePictureInPicture).length === 1 };
  if (element) {
    const e = element, duration = e.duration, ranges = e.seekable;
    const seekable = Number.isFinite(duration) && duration > 0 && ranges.length > 0;
    if (command === 'play') e.play().catch(() => {});
    if (command === 'pause') {
      // A pause at the first frame can leave played empty. Remember the
      // exact element in this isolated world until its resource is reset.
      if (!e.paused) {
        if (!Object.hasOwn(e, 'summitPausedSource'))
          e.addEventListener('emptied', () => { delete e.summitPausedSource; }, { once: true });
        e.summitPausedSource = e.currentSrc;
      }
      e.pause();
    }
    if (command === 'mute') e.muted = true;
    if (command === 'unmute') e.muted = false;
    // Picture in Picture applies to the same player as the timeline. Never
    // move an unrelated or disabled video when the active player is audio.
    const video = result.video && e.localName === 'video' && !e.disablePictureInPicture;
    const standard = video && document.pictureInPictureEnabled && typeof e.requestPictureInPicture === 'function';
    const mode = 'picture-in-picture';
    const native = video && typeof e.webkitSetPresentationMode === 'function' && e.webkitSupportsPresentationMode?.(mode);
    result.pipAvailable = !!(standard || native);
    result.inPicture = video && (document.pictureInPictureElement === e || e.webkitPresentationMode === mode);
    if (command === 'picture' && result.pipAvailable) {
      if (standard) return (result.inPicture ? document.exitPictureInPicture() : e.requestPictureInPicture()).then(() => true);
      e.webkitSetPresentationMode(result.inPicture ? 'inline' : mode);
      return true;
    }
    if (command === 'volume' && Number.isFinite(value)) {
      e.volume = Math.max(0, Math.min(1, value / 100));
      if (value > 0) e.muted = false;
    }
    if (seekable && (command === 'seek' || command === 'backward' || command === 'forward')) {
      let target = command === 'seek' ? duration * value / 10000 : e.currentTime + (command === 'forward' ? 10 : -10);
      // The player clamps gaps between ranges to a playable position.
      if (Number.isFinite(target)) e.currentTime = Math.max(ranges.start(0), Math.min(target, duration, ranges.end(ranges.length - 1)));
    }
    Object.assign(result, { time: e.currentTime, duration: Number.isFinite(duration) ? duration : -1,
      paused: e.paused, muted: e.muted, level: Math.round(100 * e.volume),
      volume: e.muted ? 0 : Math.round(100 * e.volume), seekable });
  }
  if (artwork) artwork(meta, result);
  return result;
}))JS";

// The system's media controls (#828): the player above, with what the page
// handles itself (its Media Session). Summit's own worlds, and no page, see
// summitActions and the picture that the engine loaded for the page; without
// them next and previous are not offered. fresh: send the picture again, also
// when it is the one of the last call.
inline constexpr char kSystemMediaControls[] = R"JS(((controls, command, value, fresh) => {
  if (command === 'picture') return controls(command, value);
  const session = navigator.mediaSession, actions = Array.from(session?.summitActions || []);
  const names = { play: ['play'], pause: ['pause'], next: ['nexttrack', 'nextslide'], previous: ['previoustrack', 'previousslide'] };
  const own = name => names[name].find(action => actions.includes(action));
  if (names[command] && own(command)) {
    session.callActionHandler({ action: own(command) }).catch(() => {});
    command = '';
  }
  const result = controls(command, value), player = 'volume' in result;
  Object.assign(result, { player, play: player || !!own('play'), pause: player || !!own('pause'), next: !!own('next'), previous: !!own('previous') });
  const source = session?.summitArtworkSource || '';
  if (fresh || source !== globalThis.summitSentArtwork) {
    globalThis.summitSentArtwork = source;
    result.picture = source ? session.summitArtwork(256) : '';
  }
  return result;
}))JS";

} // namespace summit

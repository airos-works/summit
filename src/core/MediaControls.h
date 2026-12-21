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
    || active.find(e => !e.paused) || active.find(e => e.played.length);
  const result = { title: String(meta?.title || '').slice(0, 300), artist: String(meta?.artist || '').slice(0, 300),
    session: !!meta, video: media.filter(e => e.localName === 'video' && e.readyState > 0 && !e.disablePictureInPicture).length === 1 };
  if (element) {
    const e = element, duration = e.duration, ranges = e.seekable;
    const seekable = Number.isFinite(duration) && duration > 0 && ranges.length > 0;
    if (command === 'play') e.play().catch(() => {});
    if (command === 'pause') e.pause();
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
      paused: e.paused, volume: e.muted ? 0 : Math.round(100 * e.volume), seekable });
  }
  if (artwork) artwork(meta, result);
  return result;
}))JS";

} // namespace summit

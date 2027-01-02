// Exercise the exact isolated-world function used by both browser UIs.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

const header = readFileSync(new URL('../src/core/MediaControls.h', import.meta.url), 'utf8');
const script = header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
const media = [];
const navigator = {};
const document = { querySelectorAll: () => media };
const state = runInNewContext(script, { navigator, document });
const system = runInNewContext(header.split('kSystemMediaControls')[1].match(/R"JS\(([\s\S]*?)\)JS"/)[1],
    { navigator, document });
const player = () => ({
    localName: 'audio', readyState: 4, played: { length: 1 }, paused: false, volume: 1, muted: false,
    currentTime: 15, duration: 120, seekable: { length: 1, start: () => 3, end: () => 115 },
    play() { this.paused = false; return Promise.resolve(); },
    pause() { this.paused = true; },
    addEventListener() {},
});

assert.equal(state().volume, undefined);
media.push({ ...player(), paused: true, played: { length: 0 } }, { ...player(), ended: true });
assert.equal(state().volume, undefined, 'preloads and finished clips should be omitted');
const video = { ...player(), localName: 'video' };
media.push(video);
navigator.mediaSession = { metadata: { title: 'Track', artist: 'Artist' } };
assert.equal(state().title, 'Track');
assert.equal(state().video, true);
assert.equal(state('pause').paused, true);
assert.equal(state('forward').time, 25);
assert.equal(state('backward').time, 15);
assert.equal(state('seek', 5000).time, 60);
assert.equal(state('seek', 10000).time, 115);
assert.equal(state('forward').time, 115);
assert.equal(state('seek', 0).time, 3);
assert.equal(state('backward').time, 3);
assert.equal(state('volume', 0).volume, 0);
assert.equal(state('play').paused, false);
video.muted = true;
assert.equal(state('volume', 27).volume, 27);
assert.equal(video.muted, false);
assert.equal(video.volume, 0.27);
assert.equal(state('mute').muted, true);
assert.equal(state().volume, 0);
assert.equal(state().level, 27, 'muting preserves the chosen volume');
assert.equal(state('unmute').volume, 27);
assert.equal(state().pipAvailable, false);
let presentation = 'inline';
video.webkitSupportsPresentationMode = mode => mode === 'picture-in-picture';
video.webkitSetPresentationMode = mode => { video.webkitPresentationMode = presentation = mode; };
assert.equal(state().pipAvailable, true);
await state('picture');
assert.equal(presentation, 'picture-in-picture');
assert.equal(state().inPicture, true);
await state('picture');
assert.equal(presentation, 'inline');
video.disablePictureInPicture = true;
assert.equal(state().pipAvailable, false);
await state('picture');
assert.equal(presentation, 'inline', 'respect disabled picture-in-picture');
video.disablePictureInPicture = false;
media.push({ ...player(), localName: 'video' });
assert.equal(state().pipAvailable, false, 'do not move an ambiguous video');
media.pop();
document.pictureInPictureEnabled = true;
video.requestPictureInPicture = async () => { document.pictureInPictureElement = video; };
document.exitPictureInPicture = async () => { document.pictureInPictureElement = null; };
assert.equal(await system(state, 'picture', 0, false), true);
assert.equal(state().inPicture, true);
assert.equal(await state('picture'), true);
assert.equal(state().inPicture, false);
assert.equal(state('volume', 200).volume, 100);
video.duration = Infinity;
assert.equal(state('forward').time, 3);
assert.equal(state().seekable, false);
video.duration = 90;
video.seekable.length = 0;
assert.equal(state('seek', 8000).time, 3);
video.muted = true;
media.push(player());
assert.equal(state('forward').time, 25, 'prefer audible playback over a muted video');
assert.equal(video.currentTime, 3);
assert.equal(state().pipAvailable, false, 'the selected audio player has no video controls');

// At the first frame WebKit can still report an empty played range. Pause
// must keep this player available to the next command without selecting an
// unrelated preload or keeping the next resource on that element active.
media.length = 0;
const events = new EventTarget();
const firstFrame = { ...player(), currentTime: 0, played: { length: 0 },
    addEventListener: events.addEventListener.bind(events), currentSrc: 'blob:clip' };
media.push({ ...player(), paused: true, played: { length: 0 } }, firstFrame);
assert.equal(state('pause').paused, true);
assert.equal(state('seek', 4000).time, 48, 'keep a paused first frame without a played range');
assert.equal(state('play').paused, false);
assert.equal(state('pause').paused, true);
firstFrame.currentSrc = 'blob:another';
assert.equal(state().volume, undefined, 'a different preload is not the paused clip');
firstFrame.paused = false;
assert.equal(state('pause').paused, true);
events.dispatchEvent(new Event('emptied'));
assert.equal(state().volume, undefined, 'reset even on reload of the same resource');

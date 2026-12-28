#include "PageScripts.h"

namespace summit {
const char* const kPopupScript = R"js((() => {
if (window.__summitPopups) return;
window.__summitPopups = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitPopups;
if (!handler) return;
const post = handler.postMessage.bind(handler);
const open = window.open;
window.open = function (url, target, features) {
  const opened = open.apply(this, arguments);
  if (!opened) {
    let href = 'about:blank';
    try {
      if (url !== undefined && url !== null && String(url) !== '') href = new URL(String(url), document.baseURI).href;
    } catch (error) {
      href = String(url);
    }
    post(JSON.stringify({ url: href, target: target ? String(target) : '' })).catch(() => {});
  }
  return opened;
};
})();)js";

const char* const kDrmScript = R"js((() => {
if (window.__summitDrm || navigator.requestMediaKeySystemAccess || !window.isSecureContext) return;
window.__summitDrm = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitDrm;
let told = false;
const tell = (name) => {
  if (handler && !told && name && name !== 'org.w3.clearkey') {
    told = true;
    try { handler.postMessage(JSON.stringify({ keySystem: name.slice(0, 199) })).catch(() => {}); } catch (error) {}
  }
};
const request = function requestMediaKeySystemAccess(keySystem, supportedConfigurations) {
  if (arguments.length < 2) return Promise.reject(new TypeError('Not enough arguments'));
  const name = String(keySystem);
  if (!name) return Promise.reject(new TypeError('The keySystem parameter is empty.'));
  if (!supportedConfigurations || !supportedConfigurations.length) return Promise.reject(new TypeError('The supportedConfigurations parameter is empty.'));
  tell(name);
  return Promise.reject(new DOMException('Unsupported keySystem or supportedConfigurations.', 'NotSupportedError'));
};
Object.defineProperty(Navigator.prototype, 'requestMediaKeySystemAccess', { value: request, writable: true, configurable: true });
// Without EME the engine ignores keySystemConfiguration and would report
// the clear codecs as supported. Answer as a browser without the key system.
const capabilities = window.MediaCapabilities && MediaCapabilities.prototype;
const original = capabilities && capabilities.decodingInfo;
if (original) {
  Object.defineProperty(capabilities, 'decodingInfo', { value: function decodingInfo(configuration) {
    let keySystem = null;
    try { keySystem = configuration && configuration.keySystemConfiguration; } catch (error) {}
    if (keySystem === null || keySystem === undefined) return original.apply(this, arguments);
    let name = '';
    try { name = String(keySystem.keySystem); } catch (error) {}
    tell(name);
    return original.apply(this, arguments).then(() => ({ supported: false, smooth: false, powerEfficient: false, keySystemAccess: null }));
  }, writable: true, configurable: true });
}
})();)js";

namespace {
constexpr const char* kPictureInPictureAPI = R"js((() => {
if (window.__summitPip) return;
window.__summitPip = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitPip;
if (!handler || !window.HTMLVideoElement || HTMLVideoElement.prototype.requestPictureInPicture) return;
const post = (message) => handler.postMessage(JSON.stringify(message)).catch(() => {});
const hostName = 'summit-pip-button';
const prefix = String(Math.floor(Math.random() * 1e8) + 1e8);
let current = null, next = 0;
const tokenOf = (video) => {
  if (!video.dataset.summitPip) video.dataset.summitPip = prefix + String(++next);
  return video.dataset.summitPip;
};
const pipWindow = { width: 0, height: 0, onresize: null, addEventListener() {}, removeEventListener() {}, dispatchEvent() { return true; } };
Object.defineProperty(Document.prototype, 'pictureInPictureEnabled', { configurable: true, get: () => true });
Object.defineProperty(Document.prototype, 'pictureInPictureElement', {
  configurable: true, get() { return current && current.isConnected && current.ownerDocument === this ? current : null; }
});
Object.defineProperty(HTMLVideoElement.prototype, 'disablePictureInPicture', {
  configurable: true,
  get() { return this.hasAttribute('disablepictureinpicture'); },
  set(value) { if (value) this.setAttribute('disablepictureinpicture', ''); else this.removeAttribute('disablepictureinpicture'); }
});
const request = HTMLVideoElement.prototype.requestPictureInPicture = function () {
  const video = this;
  if (video.readyState === 0) return Promise.reject(new DOMException('The video has no data yet.', 'InvalidStateError'));
  if (video.disablePictureInPicture) return Promise.reject(new DOMException('Picture in Picture is turned off for this video.', 'InvalidStateError'));
  if (current === video) return Promise.resolve(pipWindow);
  return new Promise((resolve, reject) => {
    const entered = () => { clearTimeout(timer); resolve(pipWindow); };
    const timer = setTimeout(() => {
      video.removeEventListener('enterpictureinpicture', entered);
      reject(new DOMException('Picture in Picture did not start.', 'NotAllowedError'));
    }, 5000);
    video.addEventListener('enterpictureinpicture', entered, { once: true });
    post({ type: 'enter', token: tokenOf(video) });
  });
};
Document.prototype.exitPictureInPicture = function () {
  const video = current;
  if (!video) return Promise.reject(new DOMException('No video is in Picture in Picture.', 'InvalidStateError'));
  return new Promise((resolve) => {
    video.addEventListener('leavepictureinpicture', () => resolve(), { once: true });
    setTimeout(resolve, 2000);
    post({ type: 'exit' });
  });
};
document.addEventListener('enterpictureinpicture', (event) => { current = event.target; }, true);
document.addEventListener('leavepictureinpicture', (event) => { if (current === event.target) current = null; }, true);
// The Picture in Picture button of the engine's own video controls (#83),
// which cannot call this script from their world: they ask first whether
// the browser shows videos in their own window, then toggle.
document.addEventListener('summitpictureinpicturequery', (event) => {
  if (event.target instanceof HTMLVideoElement) event.preventDefault();
}, true);
const requestPip = HTMLVideoElement.prototype.requestPictureInPicture, exitPip = Document.prototype.exitPictureInPicture;
document.addEventListener('summitpictureinpicturetoggle', (event) => {
  const video = event.target;
  if (!(video instanceof HTMLVideoElement)) return;
  if (current === video) exitPip.call(document).catch(() => {});
  else requestPip.call(video).catch(() => {});
}, true);
// Players lay their controls over the video: find it under the pointer.
document.addEventListener('contextmenu', (event) => {
  const video = document.elementsFromPoint(event.clientX, event.clientY).find((element) => element instanceof HTMLVideoElement);
  if (video && video.readyState > 0) post({ type: 'context', token: tokenOf(video) });
}, true);
window.__summitPipLargest = () => {
  let best = null, area = 0;
  for (const video of document.querySelectorAll('video')) {
    const rect = video.getBoundingClientRect();
    const size = rect.width * rect.height;
    const score = size * (video.paused ? 1 : 4);
    if (video.readyState > 0 && size > 0 && score > area && !video.disablePictureInPicture) { best = video; area = score; }
  }
  return best ? tokenOf(best) : '';
};
)js";

// The button on videos: after a script that has current (the video shown),
// request (a function that shows its this) and hostName.
constexpr const char* kPictureInPictureButton = R"js(// A Picture in Picture button at the right edge of the video under the
// pointer: players such as YouTube cover the video and take its right
// clicks. It lives in a closed shadow root on a fixed host of its own, out of
// the page's layout and styles, and the page does not see its clicks (these
// listeners on the window run before the page's own listeners there that
// came after the frame's first video). Its listeners wait for that video
// (#614): until then the page's clicks, keys and pointer moves call none of
// them (a benchmark's thousands, or a page without video).
const overlay = () => {
let host = null, button = null, shownFor = null, overButton = false, checkTimer = 0, idleTimer = 0, x = 0, y = 0;
const css = ':host{all:initial}' +
  'button{all:initial;position:fixed;display:flex;align-items:center;box-sizing:border-box;height:32px;padding:0 9px;' +
  'transform:translate(-100%,-50%);border-radius:8px;background:rgba(18,18,20,.78);color:#fff;cursor:pointer;' +
  'box-shadow:0 1px 4px rgba(0,0,0,.35),inset 0 0 0 1px rgba(255,255,255,.14);font:500 13px/1 system-ui,"Noto Sans",sans-serif;' +
  'white-space:nowrap;pointer-events:auto;user-select:none;-webkit-user-select:none;transition:background .15s}' +
  'button:hover{background:rgba(12,12,14,.92)}button.off{display:none}' +
  'svg{display:block;width:20px;height:16px;flex:none}' +
  'span{display:block;max-width:0;overflow:hidden;transition:max-width .2s,margin .2s}' +
  'button:hover span{max-width:170px;margin-left:7px}';
const svg = (name, attributes) => {
  const element = document.createElementNS('http://www.w3.org/2000/svg', name);
  for (const key in attributes) element.setAttribute(key, attributes[key]);
  return element;
};
const ensureHost = (video) => {
  const fullscreen = document.fullscreenElement || document.webkitFullscreenElement;
  if (fullscreen && (fullscreen === video || !fullscreen.contains(video))) return false;
  const parent = fullscreen || document.documentElement;
  if (!parent) return false;
  if (!host) {
    host = document.createElement(hostName);
    const fixed = { all: 'initial', position: 'fixed', left: '0', top: '0', width: '0', height: '0', 'z-index': '2147483647',
      display: 'block', overflow: 'visible', 'pointer-events': 'none', visibility: 'visible', opacity: '1', transform: 'none' };
    for (const key in fixed) host.style.setProperty(key, fixed[key], 'important');
    const root = host.attachShadow({ mode: 'closed' });
    if ('adoptedStyleSheets' in root && window.CSSStyleSheet) {
      const sheet = new CSSStyleSheet();
      sheet.replaceSync(css);
      root.adoptedStyleSheets = [sheet];
    } else {
      const style = document.createElement('style');
      style.textContent = css;
      root.appendChild(style);
    }
    button = document.createElement('button');
    button.className = 'off';
    button.tabIndex = -1;
    button.title = 'Picture in Picture';
    button.setAttribute('aria-label', 'Picture in Picture');
    const icon = svg('svg', { viewBox: '0 0 20 16', 'aria-hidden': 'true' });
    icon.append(svg('rect', { x: '1', y: '1', width: '18', height: '14', rx: '2', fill: 'none', stroke: 'currentColor', 'stroke-width': '1.6' }),
      svg('rect', { x: '9.5', y: '7.5', width: '7', height: '5', rx: '1', fill: 'currentColor' }));
    const label = document.createElement('span');
    label.textContent = 'Picture in Picture';
    button.append(icon, label);
    root.appendChild(button);
  }
  if (host.parentNode !== parent) parent.appendChild(host);
  return true;
};
const hide = () => {
  clearTimeout(idleTimer);
  shownFor = null;
  overButton = false;
  if (button) button.className = 'off';
};
const videos = document.getElementsByTagName('video');
// Big enough to be the page's video rather than a decoration, and loaded.
const eligible = (video) => video.readyState > 0 && video !== current && !video.disablePictureInPicture && !(video.duration < 15);
const videoAt = () => {
  let found = null;
  try {
    found = document.elementsFromPoint(x, y).find((element) => element instanceof HTMLVideoElement) || null;
  } catch (error) { }
  // A video that takes no pointer events is still found by its box.
  if (!found) {
    for (const video of videos) {
      const rect = video.getBoundingClientRect();
      if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom && getComputedStyle(video).visibility === 'visible') { found = video; break; }
    }
  }
  return found;
};
const check = () => {
  checkTimer = 0;
  // Most pages have no video: no hit test (and no layout) for them.
  if (!videos.length) { if (shownFor) hide(); return; }
  if (overButton && shownFor && eligible(shownFor)) { clearTimeout(idleTimer); return; }
  const video = videoAt();
  const rect = video && video.getBoundingClientRect();
  if (!video || !eligible(video) || rect.width < 200 || rect.height < 110 || !ensureHost(video)) { hide(); return; }
  const view = document.documentElement;
  const right = Math.min(rect.right, view.clientWidth || innerWidth), top = Math.max(rect.top, 0);
  const bottom = Math.min(rect.bottom, view.clientHeight || innerHeight);
  if (bottom - top < 48) { hide(); return; }
  button.style.left = Math.round(right - 10) + 'px';
  button.style.top = Math.round((top + bottom) / 2) + 'px';
  button.className = '';
  shownFor = video;
  // It goes when the pointer rests, as the players' own controls do.
  clearTimeout(idleTimer);
  idleTimer = setTimeout(() => { if (!overButton) hide(); }, 3000);
};
window.addEventListener('mousemove', (event) => {
  x = event.clientX;
  y = event.clientY;
  overButton = !!host && event.target === host;
  if (!checkTimer) checkTimer = setTimeout(check, overButton ? 0 : 90);
}, { capture: true, passive: true });
const press = (event) => {
  if (!host || event.target !== host) return;
  event.stopImmediatePropagation();
  // Not on pointer events: a cancelled pointerdown would lose the click.
  if (!event.type.startsWith('pointer')) event.preventDefault();
  if (event.type === 'click' && event.button === 0 && shownFor) {
    const video = shownFor;
    hide();
    request.call(video).catch(() => {});
  }
};
for (const type of ['pointerdown', 'pointerup', 'mousedown', 'mouseup', 'click', 'dblclick', 'auxclick'])
  window.addEventListener(type, press, true);
for (const type of ['scroll', 'resize', 'blur', 'fullscreenchange', 'webkitfullscreenchange', 'enterpictureinpicture'])
  window.addEventListener(type, (event) => { if (shownFor && (type !== 'blur' || event.target === window)) hide(); }, { capture: true, passive: true });
document.addEventListener('mouseout', (event) => { if (!event.relatedTarget && shownFor) hide(); }, { capture: true, passive: true });
};
// The events of a video in the document, as it loads or plays: they come
// through the window on their way to it (none for audio, or for a frame
// without media).
const mediaEvents = ['loadedmetadata', 'loadeddata', 'play', 'playing', 'timeupdate'];
const firstVideo = (event) => {
  if (!(event.target instanceof HTMLVideoElement)) return;
  for (const type of mediaEvents) window.removeEventListener(type, firstVideo, true);
  overlay();
};
for (const type of mediaEvents) window.addEventListener(type, firstVideo, { capture: true, passive: true });
)js";

// What stands in for page APIs (#789), in the page's world. It takes what it
// needs before the page's first script runs, and calls nothing through a
// prototype the page can change: channel must stay unknown to it. Methods and
// getters are written as such: like the engine's, they have no prototype.
constexpr const char* kStandInHead = R"js((() => {
'use strict';
const channel = '$CHANNEL$';
const { apply, defineProperty, ownKeys, getOwnPropertyDescriptor } = Reflect;
const Message = MessageEvent, Pointer = MouseEvent, Outcome = Promise, Failure = DOMException, Mistake = TypeError, Text = String;
const { dispatchEvent, addEventListener: listen, removeEventListener: unlisten } = EventTarget.prototype;
const later = setTimeout, never = clearTimeout, write = JSON.stringify, bind = Function.prototype.bind;
// The events go to visualViewport: it is not in the page's tree, and unlike the
// window it keeps its listeners when the page calls document.open(). Summit's
// world takes what it accepts by cancelling the event.
const meeting = getOwnPropertyDescriptor(window, 'visualViewport').get;
const send = (event) => !apply(dispatchEvent, apply(meeting, window, []), [event]);
const tell = (type, text) => send(new Message(channel, { __proto__: null, cancelable: true, data: type + ' ' + text }));
const refuse = (error) => new Outcome((done, failed) => failed(error));
// free: functions that use no this. They are bound, and their text is the one
// the engine's own function would have.
const put = (object, members, free) => {
  const keys = ownKeys(members);
  for (let i = 0; i < keys.length; ++i) {
    const slot = getOwnPropertyDescriptor(members, keys[i]);
    slot.__proto__ = null;
    slot.enumerable = slot.configurable = true;
    // A proxy, whose text is that of a native function (called ProxyObject);
    // the handler has no prototype, or the page could put traps into
    // Object.prototype.
    if (slot.value && !free) slot.value = new Proxy(slot.value, { __proto__: null });
    if (slot.get) slot.get = new Proxy(slot.get, { __proto__: null });
    if (slot.set) slot.set = new Proxy(slot.set, { __proto__: null });
    if (free) {
      slot.value = apply(bind, slot.value, [undefined]);
      defineProperty(slot.value, 'name', { __proto__: null, value: keys[i], configurable: true });
    }
    defineProperty(object, keys[i], slot);
  }
};
)js";

constexpr const char* kStandInPictureInPicture = R"js(
const Video = window.HTMLVideoElement;
// The page's globals can outlive a document (document.open(), a frame's first
// address): once is enough.
if (Video && 'requestPictureInPicture' in Video.prototype) return;
if (Video) {
  let current = null;
  const entered = (event) => { current = event.target; }, left = (event) => { if (current === event.target) current = null; };
  // Before each request too: document.open() takes them away.
  const watch = () => {
    apply(listen, window, ['enterpictureinpicture', entered, true]);
    apply(listen, window, ['leavepictureinpicture', left, true]);
    apply(listen, window, ['resize', resized]);
  };
  // Windows moves the view into the floating window. Its viewport is
  // the video area in CSS pixels, excluding the window's control strip.
  const pipWindow = new EventTarget();
  const Resize = Event;
  let onresize = null;
  put(pipWindow, {
    get width() { return current ? window.innerWidth : 0; },
    get height() { return current ? window.innerHeight : 0; },
    get onresize() { return onresize; },
    set onresize(listener) {
      if (onresize) apply(unlisten, pipWindow, ['resize', onresize]);
      onresize = typeof listener === 'function' ? listener : null;
      if (onresize) apply(listen, pipWindow, ['resize', onresize]);
    }
  });
  const resized = () => {
    if (current) apply(dispatchEvent, pipWindow, [new Resize('resize')]);
  };
  put(Document.prototype, {
    get pictureInPictureEnabled() { return true; },
    get pictureInPictureElement() { return current && current.isConnected && current.ownerDocument === this ? current : null; },
    exitPictureInPicture() {
      const video = current;
      if (!video) return refuse(new Failure('No video is in Picture in Picture.', 'InvalidStateError'));
      return new Outcome((done) => {
        apply(listen, video, ['leavepictureinpicture', () => done(), { __proto__: null, once: true }]);
        later(done, 2000);
        tell('exit', '');
      });
    }
  });
  put(Video.prototype, {
    get disablePictureInPicture() { return this.hasAttribute('disablepictureinpicture'); },
    set disablePictureInPicture(value) { if (value) this.setAttribute('disablepictureinpicture', ''); else this.removeAttribute('disablepictureinpicture'); },
    requestPictureInPicture() {
      const video = this;
      if (video.readyState === 0) return refuse(new Failure('The video has no data yet.', 'InvalidStateError'));
      if (video.disablePictureInPicture) return refuse(new Failure('Picture in Picture is turned off for this video.', 'InvalidStateError'));
      if (current === video) return new Outcome((done) => done(pipWindow));
      return new Outcome((done, failed) => {
        const shown = () => { never(timer); done(pipWindow); };
        const fail = (text) => {
          never(timer);
          apply(unlisten, video, ['enterpictureinpicture', shown]);
          failed(new Failure(text, 'NotAllowedError'));
        };
        const timer = later(() => fail('Picture in Picture did not start.'), 5000);
        watch();
        apply(listen, video, ['enterpictureinpicture', shown, { __proto__: null, once: true }]);
        if (!send(new Pointer(channel, { __proto__: null, cancelable: true, relatedTarget: video }))) fail('Picture in Picture needs a click or a key press.');
      });
    }
  });
  watch();
}
)js";

constexpr const char* kStandInPopups = R"js(
const open = window.open;
put(window, { open() {
  const opened = apply(open, this, arguments);
  if (!opened) {
    const url = arguments[0], target = arguments[1];
    let href = 'about:blank';
    try {
      if (url !== undefined && url !== null && Text(url) !== '') href = new URL(Text(url), document.baseURI).href;
    } catch (error) {
      try { href = Text(url); } catch (error) { }
    }
    tell('popup', write({ __proto__: null, url: href, target: target ? Text(target) : '' }));
  }
  return opened;
} });
)js";

// See kDrmScript.
constexpr const char* kStandInDrm = R"js(
if (!navigator.requestMediaKeySystemAccess && window.isSecureContext) {
  let told = false;
  const name = (keySystem) => {
    if (told || !keySystem || keySystem === 'org.w3.clearkey') return;
    told = true;
    tell('drm', keySystem);
  };
  put(Navigator.prototype, { requestMediaKeySystemAccess(keySystem, supportedConfigurations) {
    if (arguments.length < 2) return refuse(new Mistake('Not enough arguments'));
    const wanted = Text(keySystem);
    if (!wanted) return refuse(new Mistake('The keySystem parameter is empty.'));
    if (!supportedConfigurations || !supportedConfigurations.length) return refuse(new Mistake('The supportedConfigurations parameter is empty.'));
    name(wanted);
    return refuse(new Failure('Unsupported keySystem or supportedConfigurations.', 'NotSupportedError'));
  } }, true);
  const capabilities = window.MediaCapabilities && MediaCapabilities.prototype, original = capabilities && capabilities.decodingInfo;
  if (original) put(capabilities, { decodingInfo(configuration) {
    const answer = apply(original, this, arguments);
    let keySystem = null, wanted = '';
    try { keySystem = configuration && configuration.keySystemConfiguration; } catch (error) { }
    if (keySystem === null || keySystem === undefined) return answer;
    try { wanted = Text(keySystem.keySystem); } catch (error) { }
    name(wanted);
    return new Outcome((done, failed) => answer.then(() => done({ supported: false, smooth: false, powerEfficient: false, keySystemAccess: null }), failed));
  } });
}
)js";

// The other end, in Summit's world. The page's half may be made to say
// anything (a page can call its functions as it likes), so it gets no more
// than the page API gives: Picture in Picture needs the user's click or key,
// as the engine counts them, not as the page says.
constexpr const char* kStandInBrowser = R"js((() => {
const channel = '$CHANNEL$', pictureInPicture = $PIP$;
const make = () => {
const post = $SEND$;
const say = (message) => post('summitPip', JSON.stringify(message));
const hostName = 'div';
const prefix = String(Math.floor(Math.random() * 1e8) + 1e8);
let current = null, next = 0, marked = null, told = false;
// The engine finds the video by a mark. Without kVideoMarks that is an
// attribute, which the page can see: it goes as soon as it has been read
// (unless Automatic Picture in Picture, a script of the same world, keeps one
// there).
const marks = globalThis.summitVideoMarks || { get: (video) => video.dataset.summitPip || '',
  set: (video, token) => { video.dataset.summitPip = token; }, clear: (video) => { delete video.dataset.summitPip; } };
const unmark = () => {
  if (marked && !globalThis.summitAutoPip) marks.clear(marked);
  marked = null;
};
const tokenOf = (video) => {
  unmark();
  if (!marks.get(video)) {
    marks.set(video, prefix + String(++next));
    marked = video;
  }
  return marks.get(video);
};
// Only the mark of now: a newer one has its own time.
const unmarkIn = (time) => {
  const token = marked && marks.get(marked);
  if (token) setTimeout(() => { if (marked && marks.get(marked) === token) unmark(); }, time);
};
const enter = (video) => {
  say({ type: 'enter', token: tokenOf(video) });
  unmarkIn(6000);
};
const request = function () { enter(this); return Promise.resolve(); };
// As the standard has it: a page that shows a video may change to another.
const active = () => current || !!(navigator.userActivation && navigator.userActivation.isActive);
const allowed = (video) => video instanceof HTMLVideoElement && video.isConnected && video.readyState > 0
  && !video.hasAttribute('disablepictureinpicture') && active();
const onChannel = (event) => {
  attach();
  const text = typeof event.data === 'string' ? event.data : '', space = text.indexOf(' ');
  const type = text.slice(0, space), rest = text.slice(space + 1);
  if (event instanceof MouseEvent) {
    if (!pictureInPicture || !allowed(event.relatedTarget)) return;
    enter(event.relatedTarget);
  } else if (type === 'exit' && pictureInPicture) say({ type: 'exit' });
  else if (type === 'popup' && rest.length < 20000) post('summitPopups', rest);
  else if (type === 'drm' && !told) { told = true; post('summitDrm', JSON.stringify({ keySystem: rest.slice(0, 199) })); }
  else if (type === 'follow') follow();
  else return;
  event.preventDefault();
};
// A tiled tab that another follows (#336): see BrowserWindowTiling.cpp. The
// handler is there while it is one.
const onFollow = (event) => {
  if (event.defaultPrevented || event.button !== 0
      || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
  const link = event.target instanceof Element ? event.target.closest('a[href], area[href]') : null;
  if (!link || link.hasAttribute('download')) return;
  let url;
  try { url = new URL(link.href, document.baseURI); } catch (error) { return; }
  if (url.protocol !== 'http:' && url.protocol !== 'https:') return;
  // A link to a place in this page stays in it.
  const here = new URL(location.href);
  if (url.hash && url.origin === here.origin && url.pathname === here.pathname && url.search === here.search) return;
  if (post('summitFollow', url.href)) event.preventDefault();
};
const follow = () => { if (window.top === window) window.addEventListener('click', onFollow, false); };
const listeners = [];
if (pictureInPicture && window.HTMLVideoElement) {
listeners.push(['enterpictureinpicture', (event) => { current = event.target; unmark(); }],
  ['leavepictureinpicture', (event) => { if (current === event.target) current = null; }],
  // The Picture in Picture button of the engine's own video controls (#83),
  // which cannot call this script from their world: they ask first whether
  // the browser shows videos in their own window, then toggle. An engine with
  // the API of its own (this world has no stand-in) does not ask.
  ...'pictureInPictureEnabled' in document ? [] : [
  ['summitpictureinpicturequery', (event) => { if (event.target instanceof HTMLVideoElement) event.preventDefault(); }],
  ['summitpictureinpicturetoggle', (event) => {
    if (current && current === event.target) say({ type: 'exit' });
    else if (allowed(event.target)) enter(event.target);
  }]],
  // The menu's choice may come late: the mark of a video under it goes with
  // the next press in the page.
  ['pointerdown', () => unmarkIn(1000)],
  // Players lay their controls over the video: find it under the pointer.
  ['contextmenu', (event) => {
    const video = document.elementsFromPoint(event.clientX, event.clientY).find((element) => element instanceof HTMLVideoElement);
    if (video && video.readyState > 0) say({ type: 'context', token: tokenOf(video) });
  }]);
)js";
constexpr const char* kStandInBrowserTail = R"js(}
// Again in each document of the same window, and after document.open(): a
// listener that is there stays one. The wrapper keeps the listener alive.
let meeting = null;
const attach = () => {
  meeting = visualViewport;
  meeting.addEventListener(channel, onChannel);
  for (const [type, listener] of listeners) window.addEventListener(type, listener, true);
};
return { follow, attach };
};
(globalThis.summitStandIns ||= make()).attach();
})();)js";

std::string Filled(std::string text, std::string_view name, std::string_view value)
{
    for (size_t at = 0; (at = text.find(name, at)) != std::string::npos; at += value.size()) text.replace(at, name.size(), value);
    return text;
}
}

const char* const kPictureInPictureScript = [] {
    static const std::string script = std::string(kPictureInPictureAPI) + kPictureInPictureButton + "})();";
    return script.c_str();
}();

const char* const kSendToHandlers = R"js((name, text) => {
  const handler = window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers[name];
  if (!handler) return false;
  try { Promise.resolve(handler.postMessage(text)).catch(() => {}); } catch (error) { }
  return true;
})js";

PageStandIns StandInsForPages(bool popups, bool drm, bool pictureInPicture, std::string_view channel, std::string_view send)
{
    PageStandIns scripts;
    if (channel.empty() || channel.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") != std::string_view::npos) return scripts;
    scripts.page = std::string(kStandInHead) + (pictureInPicture ? kStandInPictureInPicture : "") + (popups ? kStandInPopups : "")
        + (drm ? kStandInDrm : "") + "})();";
    scripts.browser = std::string(kStandInBrowser) + kPictureInPictureButton + kStandInBrowserTail;
    scripts.page = Filled(std::move(scripts.page), "$CHANNEL$", channel);
    scripts.browser = Filled(Filled(std::move(scripts.browser), "$CHANNEL$", channel), "$PIP$", pictureInPicture ? "true" : "false");
    scripts.browser = Filled(std::move(scripts.browser), "$SEND$", send);
    if (!popups && !drm && !pictureInPicture) scripts.page.clear();
    return scripts;
}

const char* const kFollowLinksScript = "if (globalThis.summitStandIns) summitStandIns.follow();";

std::string FollowLinksNowScript(std::string_view channel)
{
    return "visualViewport.dispatchEvent(new MessageEvent('" + std::string(channel) + "', { cancelable: true, data: 'follow ' }))";
}

const char* const kVideoMarks = R"js(globalThis.summitVideoMarks ||= typeof Element.prototype.setUserInfo === 'function' ? (() => {
const tokens = new WeakMap();
const clear = (video) => {
  const token = tokens.get(video);
  if (token) video.setUserInfo('-pip-' + token);
  tokens.delete(video);
};
return { get: (video) => tokens.get(video) || '', clear,
  set: (video, token) => { clear(video); tokens.set(video, token); video.setUserInfo('+pip-' + token); } };
})() : undefined;)js";

const char* const kLargestVideoScript = R"js((() => {
const marks = globalThis.summitVideoMarks || { get: (video) => video.dataset.summitPip || '',
  set: (video, token) => { video.dataset.summitPip = token; }, clear: (video) => { delete video.dataset.summitPip; } };
let best = null, area = 0;
for (const video of document.querySelectorAll('video')) {
  const rect = video.getBoundingClientRect(), size = rect.width * rect.height, score = size * (video.paused ? 1 : 4);
  if (video.readyState > 0 && size > 0 && score > area && !video.hasAttribute('disablepictureinpicture')) { best = video; area = score; }
}
if (!best) return '';
if (marks.get(best)) return marks.get(best);
const token = String(Math.floor(Math.random() * 1e15) + 1e15);
marks.set(best, token);
const unmark = () => { if (marks.get(best) === token) marks.clear(best); };
best.addEventListener('enterpictureinpicture', unmark, { once: true });
setTimeout(unmark, 6000);
return token;
})())js";

const char* const kPasswordScript = R"js((() => {
// In the browser's own script world: the page cannot see this script, its
// handler or its replies, nor change the built-ins it uses. Saved accounts
// are shown in the browser's native list; only the one the user picks
// there comes back, and it is filled into this form's fields.
if (window.__summitPasswords) return;
window.__summitPasswords = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitPasswords;
if (!handler) return;
const separateChooser = typeof summitTopFrameChooser === 'function';
// A dialog of the platform's asks; else a list under the field does.
const dialogAsks = separateChooser && summitDialogAsks;
const post = (message) => separateChooser ? summitTopFrameChooser(handler, message) : handler.postMessage(JSON.stringify(message));
const textTypes = ['text', 'email', 'tel', ''];
const isPassword = (input) => input instanceof HTMLInputElement && input.type === 'password';
const shown = (input) => !!(input && !input.disabled && (input.offsetWidth || input.offsetHeight || input.getClientRects().length));
// Filled only into fields the user can see.
const visible = (input) => {
  if (!shown(input) || !input.isConnected) return false;
  const rect = input.getBoundingClientRect();
  const style = getComputedStyle(input);
  return rect.width >= 4 && rect.height >= 4 && style.visibility !== 'hidden' && parseFloat(style.opacity || '1') > 0.1;
};
const inputsOf = (root) => Array.from((root && root.querySelectorAll ? root : document).querySelectorAll('input'));
// The account name: a field marked as such, else the last text field
// before the password.
const usernameFor = (password, filled) => {
  const inputs = inputsOf(password.form || document);
  const marked = inputs.find((input) => /\busername\b|\bemail\b/.test(input.autocomplete || '') && (!filled || input.value));
  if (marked) return marked;
  const index = inputs.indexOf(password);
  for (let i = index - 1; i >= 0; --i) {
    const input = inputs[i];
    if (textTypes.includes((input.getAttribute('type') || '').toLowerCase()) && shown(input) && (!filled || input.value)) return input;
  }
  return null;
};
const edited = new WeakSet();
if (separateChooser) document.addEventListener('input', event => {
  if (!event.target) return;
  if (event.isTrusted) edited.add(event.target);
  else edited.delete(event.target);
}, true);
let lastSent = '';
const capture = (root) => {
  const passwords = inputsOf(root).filter((input) => isPassword(input) && input.value);
  if (!passwords.length) return;
  const fresh = passwords.find((input) => (input.autocomplete || '').includes('new-password'));
  const chosen = fresh || passwords[0];
  if (separateChooser && !edited.has(chosen)) return;
  const username = usernameFor(passwords[0], true);
  const key = (username ? username.value : '') + '\n' + chosen.value;
  if (key === lastSent) return;
  lastSent = key;
  post({ type: 'submit', username: username ? username.value : '', password: chosen.value }).catch(() => {});
};
document.addEventListener('submit', (event) => capture(event.target), true);
// Pages that sign in with script: a click on a button, or Enter in a field.
document.addEventListener('click', (event) => {
  if (!event.isTrusted) return;
  const button = event.target && event.target.closest && event.target.closest('button, input[type=submit], input[type=button], [role=button]');
  if (button) setTimeout(() => capture(button.form || document), 0);
}, true);
document.addEventListener('keydown', (event) => {
  if (event.isTrusted && event.key === 'Enter' && event.target instanceof HTMLInputElement) capture(event.target.form || document);
}, true);
const setValue = (input, value) => {
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set;
  setter.call(input, value);
  input.dispatchEvent(new Event('input', { bubbles: true }));
  input.dispatchEvent(new Event('change', { bubbles: true }));
};
let menu = null;
const closeMenu = () => { if (menu) { menu.remove(); menu = null; } };
// A small list under a new-password field: a suggested password.
const showMenu = (anchor, items) => {
  closeMenu();
  const host = document.createElement('div');
  host.setAttribute('data-summit-passwords', '');
  const root = host.attachShadow({ mode: 'closed' });
  const rect = anchor.getBoundingClientRect();
  const style = document.createElement('style');
  style.textContent = ':host{all:initial}.menu{position:fixed;z-index:2147483647;min-width:200px;background:#fff;color:#1f2328;' +
    'border-radius:6px;box-shadow:0 6px 20px rgba(0,0,0,.2),0 0 0 1px rgba(0,0,0,.1);font:13px/1.3 system-ui,"Noto Sans",sans-serif;padding:4px 0}' +
    '.item{padding:6px 12px;cursor:pointer;white-space:nowrap}.item:hover{background:#e8f0fe}.detail{color:#59636e;font-size:12px}' +
    '@media (prefers-color-scheme: dark){.menu{background:#2b2f36;color:#e8eaed}.item:hover{background:#3b4252}.detail{color:#a7b0ba}}';
  const list = document.createElement('div');
  list.className = 'menu';
  list.style.left = Math.max(4, rect.left) + 'px';
  list.style.top = (rect.bottom + 2) + 'px';
  for (const item of items) {
    const row = document.createElement('div');
    row.className = 'item';
    row.textContent = item.label;
    if (item.detail) {
      const detail = document.createElement('div');
      detail.className = 'detail';
      detail.textContent = item.detail;
      row.appendChild(detail);
    }
    row.addEventListener('mousedown', (event) => {
      event.preventDefault();
      if (!event.isTrusted) return;
      item.choose();
      closeMenu();
    });
    list.appendChild(row);
  }
  root.append(style, list);
  (document.body || document.documentElement).appendChild(host);
  menu = host;
};
let offered = null, offers = 0;
// The window losing the focus (another window, or Summit's confirmation
// before a card or password is filled, #421) closes the list but keeps the
// offer's answer: only the user's choice in the list sends one.
const leave = () => {
  if (!offered) return;
  offered = null;
  if (!dialogAsks && document.hasFocus()) ++offers;
  post({ type: 'leave' }).catch(() => {});
};
document.addEventListener('focusout', (event) => {
  setTimeout(closeMenu, 150);
  if (event.target === offered) leave();
}, true);
document.addEventListener('scroll', closeMenu, true);
if (!dialogAsks) window.addEventListener('resize', leave, { passive: true });
window.addEventListener('pagehide', leave);
// The saved accounts are offered when the user starts on a sign-in form,
// never when the page loads, and in the top document only.
const offer = (field) => {
  const passwords = inputsOf(field.form || document).filter((input) => isPassword(input) && shown(input));
  const fresh = passwords.filter((input) => (input.autocomplete || '').includes('new-password'));
  // The browser's own list offers a new password as well (#953).
  const native = separateChooser && !dialogAsks;
  if (!native && fresh.length && fresh.includes(field)) {
    const characters = 'ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789-_!@#';
    const bytes = crypto.getRandomValues(new Uint8Array(20));
    const generated = Array.from(bytes, (byte) => characters[byte % characters.length]).join('');
    showMenu(field, [{ label: 'Use a strong password', detail: generated, choose: () => fresh.forEach((input) => { setValue(input, generated); edited.add(input); }) }]);
    return;
  }
  const password = passwords.find((input) => !fresh.includes(input));
  if ((!password && !(native && passwords.includes(field))) || window !== window.top || field === offered) return;
  if (dialogAsks) {
    // Whoever types the name and goes on with Tab is typing the password
    // too: a question now would take those keys.
    const name = isPassword(field) ? usernameFor(password, false) : null;
    if (!summitBeginOffer(field, !!(name && name.value && edited.has(name)))) return;
  }
  const serial = ++offers;
  offered = field;
  const rect = field.getBoundingClientRect();
  const described = native && isPassword(field) ? inputsOf(field.form || document).filter((input) => input === field || shown(input)).slice(0, 40) : [];
  post({ type: 'field', left: rect.left, top: rect.top, right: rect.right, bottom: rect.bottom, width: window.innerWidth,
    focused: described.indexOf(field), fields: described.map((input) => ({ type: input.type, autocomplete: (input.getAttribute('autocomplete') || '').slice(0, 100),
      name: (input.name || '').slice(0, 100), id: (input.id || '').slice(0, 100), rules: (input.getAttribute('passwordrules') || '').slice(0, 500),
      min: Math.max(0, input.minLength), max: Math.max(0, input.maxLength) })),
    text: isPassword(field) ? '' : String(field.value || '').slice(0, 200) }).then((reply) => {
    if (serial !== offers) return;
    if (reply || separateChooser) offered = null;
    if (!reply || (separateChooser && document.activeElement !== field)) return;
    let account = null;
    try { account = JSON.parse(reply); } catch (error) { return; }
    if (account && typeof account.newPassword === 'string' && Array.isArray(account.fields)) {
      for (const input of account.fields.map((index) => described[index])) {
        if (!isPassword(input) || !visible(input)) continue;
        setValue(input, account.newPassword);
        edited.add(input);
      }
      return;
    }
    if (!account || typeof account.password !== 'string' || !visible(password)) return;
    const username = usernameFor(password, false);
    if (username && account.username && visible(username)) setValue(username, String(account.username));
    setValue(password, account.password);
  }).catch(() => {});
};
const offerSignIn = (field) => {
  if (!(field instanceof HTMLInputElement)) return;
  if (isPassword(field) || ((textTypes.includes((field.getAttribute('type') || '').toLowerCase()))
      && inputsOf(field.form || document).some(isPassword)))
    offer(field);
};
document.addEventListener('focusin', (event) => offerSignIn(event.target), true);
if (separateChooser) {
  document.addEventListener('mousedown', (event) => {
    if (event.isTrusted && event.target === document.activeElement) offerSignIn(event.target);
  }, true);
  document.addEventListener('keydown', (event) => {
    if (event.isTrusted && event.key === 'ArrowDown' && !event.altKey && !event.ctrlKey)
      offerSignIn(event.target);
  }, true);
}
// Typing in the user name narrows the list.
document.addEventListener('input', (event) => {
  if (event.isTrusted && event.target === offered && !isPassword(offered))
    post({ type: 'filter', text: String(offered.value || '').slice(0, 200) }).catch(() => {});
  // Who types a password wants none from the list.
  else if (event.isTrusted && event.target === offered && !dialogAsks && separateChooser) leave();
}, true);
})();)js";

// #415: a form of an https page that the user sends to an http address is
// held, and the browser asks first (as Chrome and Firefox do). In the
// browser's world, top document only. Last among the window's submit
// listeners: a form the page sends with its own script is left alone.
const char* const kInsecureFormScript = R"js((() => {
if (window.__summitForms) return;
window.__summitForms = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitForms;
if (!handler || location.protocol !== 'https:') return;
const allowed = new WeakSet();
window.addEventListener('submit', (event) => {
  const form = event.target;
  if (!event.isTrusted || event.defaultPrevented || !(form instanceof HTMLFormElement)) return;
  if (allowed.has(form)) { allowed.delete(form); return; }
  const submitter = event.submitter || null;
  const target = (submitter && submitter.getAttribute('formtarget')) || form.getAttribute('target') || '';
  if (target && !/^_(self|top|parent)$/i.test(target)) return;
  let action;
  try {
    action = new URL((submitter && submitter.getAttribute('formaction')) || form.getAttribute('action') || '', document.baseURI);
  } catch (error) { return; }
  if (action.protocol !== 'http:' || /^(localhost|127\.0\.0\.1|\[::1\])$/i.test(action.hostname)) return;
  event.preventDefault();
  handler.postMessage(JSON.stringify({ type: 'insecureForm', action: action.href })).then((reply) => {
    if (reply !== 'send' || !form.isConnected) return;
    allowed.add(form);
    form.requestSubmit(submitter && submitter.form === form ? submitter : null);
  }).catch(() => {});
}, false);
})();)js";

// The page only says where the field is: the passkeys are offered in a native
// menu, and choosing one is the browser's, never the page's, doing. In every
// frame: a frame's field is placed in the page by its ancestors, each of
// which adds where the frame's element is (window.postMessage up the chain;
// an embedding page can only misplace the list, not choose in it).
const char* const kPasskeyFieldScript = R"js((() => {
if (window.__summitPasskeys) return;
window.__summitPasskeys = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitPasskeys;
if (!handler) return;
const post = (message) => handler.postMessage(JSON.stringify(message)).catch(() => {});
const isPasskeyField = (field) => field instanceof HTMLInputElement
  && (field.getAttribute('autocomplete') || '').toLowerCase().split(/\s+/).includes('webauthn');
const tag = '__summitPasskeyFrame';
// Where a child frame's content starts in this frame's viewport.
const frameBox = (source) => {
  for (const element of document.querySelectorAll('iframe, frame')) {
    if (element.contentWindow !== source) continue;
    const rect = element.getBoundingClientRect();
    const style = getComputedStyle(element);
    return { x: rect.left + element.clientLeft + (parseFloat(style.paddingLeft) || 0),
      y: rect.top + element.clientTop + (parseFloat(style.paddingTop) || 0) };
  }
  return null;
};
// Only the field's frame posts to the native bridge (its origin matters).
// Ancestors remember the child that requested coordinates, so movement can
// invalidate that particular request even while its reply is in flight.
let request = null;
let nextId = 0;
const leave = () => {
  if (!request) return;
  const previous = request;
  request = null;
  if (previous.child)
    previous.child.postMessage({ [tag]: 'leave', id: previous.childId }, '*');
  else if (previous.reported)
    post({ type: 'leave' });
};
const locate = (entry) => {
  request = entry;
  if (window === window.top) {
    entry.located(0, 0, window.innerWidth);
    return;
  }
  entry.id = String(++nextId) + Math.random().toString(36).slice(2);
  window.parent.postMessage({ [tag]: 'where', id: entry.id }, '*');
};
const frameMessage = (event) => {
  const data = event.data;
  if (!data || typeof data !== 'object' || !Object.prototype.hasOwnProperty.call(data, tag)) return;
  event.stopImmediatePropagation();
  const source = event.source;
  if (data[tag] === 'where' && source) {
    const box = frameBox(source);
    if (!box) return;
    locate({ child: source, childId: data.id, located(x, y, width) {
      source.postMessage({ [tag]: 'here', id: data.id, x: x + box.x, y: y + box.y, width }, '*');
    } });
  } else if (window !== window.top && source === window.parent && request && request.id === data.id) {
    if (data[tag] === 'leave') leave();
    else if (data[tag] === 'here') request.located(Number(data.x) || 0, Number(data.y) || 0, Number(data.width) || 0);
  }
};
window.addEventListener('message', frameMessage, true);
// Started by a child frame's question (WhenUserStarts): it gets the answer.
if (typeof summitStart === 'object' && summitStart) summitStart.messages.push(frameMessage);
const report = (event) => {
  const field = event.target;
  if (!isPasskeyField(field)) return;
  locate({ field, located(x, y, width) {
    if (!width) return;
    const rect = field.getBoundingClientRect();
    this.reported = true;
    post({ type: 'field', left: rect.left + x, top: rect.top + y, right: rect.right + x,
      bottom: rect.bottom + y, width });
  }, reported: request && request.field === field && request.reported });
};
document.addEventListener('focusin', report, true);
document.addEventListener('mousedown', report, true);
window.addEventListener('pagehide', leave, true);
document.addEventListener('focusout', (event) => {
  if (request && request.field === event.target) leave();
}, true);
window.addEventListener('scroll', leave, { capture: true, passive: true });
window.addEventListener('resize', leave, { passive: true });
})();)js";

// AutoFill (#149). The page only says which kind of field the user went
// into and where it is; the saved entries are shown in a native list, and
// only the one the user chooses there comes back to the page, which fills
// the form with it. Card numbers never reach a page the user did not
// choose a card on. Other text fields offer their form history the same
// way (a chosen value fills that field only), and what the user typed into
// a sent form's text fields is reported for it; typing in the field tells
// the browser what to filter the list by.
const char* const kAutoFillScript = R"js((() => {
if (window.__summitAutoFill) return;
window.__summitAutoFill = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitAutoFill;
if (!handler) return;
const separateChooser = typeof summitTopFrameChooser === 'function';
// A dialog of the platform's asks; else a list under the field does.
const dialogAsks = separateChooser && summitDialogAsks;
// WPE's script handler gets no separate frame metadata. Include it from
// the isolated world on every message, including submissions from frames.
const post = (message) => separateChooser ? summitTopFrameChooser(handler, message) :
  handler.postMessage(JSON.stringify({ ...message, frameOrigin: self.origin, topFrame: window === window.top }));
// autocomplete's field names (its last token) to the browser's keys.
const tokens = {
  'name': 'name', 'given-name': 'givenName', 'family-name': 'familyName', 'organization': 'organization',
  'street-address': 'street', 'address-line1': 'line1', 'address-line2': 'line2', 'address-line3': 'line3',
  'address-level1': 'region', 'address-level2': 'city', 'postal-code': 'postalCode', 'country': 'country',
  'country-name': 'country', 'email': 'email', 'tel': 'tel', 'tel-national': 'tel',
  'cc-name': 'ccName', 'cc-given-name': 'ccGivenName', 'cc-family-name': 'ccFamilyName', 'cc-number': 'ccNumber',
  'cc-exp': 'ccExp', 'cc-exp-month': 'ccMonth', 'cc-exp-year': 'ccYear'
};
// Field names autocomplete knows that AutoFill leaves alone (a security
// code is never stored or filled).
const ignored = new Set(['additional-name', 'honorific-prefix', 'honorific-suffix', 'nickname', 'address-level3',
  'address-level4', 'cc-csc', 'cc-type', 'cc-additional-name', 'username', 'current-password', 'new-password',
  'one-time-code', 'bday', 'bday-day', 'bday-month', 'bday-year', 'sex', 'url', 'photo', 'language',
  'organization-title', 'transaction-amount', 'transaction-currency', 'tel-country-code', 'tel-area-code',
  'tel-local', 'tel-local-prefix', 'tel-local-suffix', 'tel-extension', 'impp', 'off']);
const cardKeys = new Set(['ccName', 'ccGivenName', 'ccFamilyName', 'ccNumber', 'ccExp', 'ccMonth', 'ccYear']);
// Without autocomplete: the field's name, id, label and placeholder, in
// English and a few common languages. The first rule that matches wins;
// "card" rules count only in a form that has a card number.
const rules = [
  ['skip', /\b(cvc|cvv2?|csc|cid|security code|card verification|verification code|captcha|coupon|promo|voucher|gift|search|username|user name|login|password|passwort|subject|message|comment)\b/],
  ['ccNumber', /\b(card ?number|card ?no|card ?num|cc ?num(ber)?|ccnum|credit ?card|debit ?card|kartennummer|n[uú]mero de (la )?tarjeta|num[ée]ro de (la )?carte)\b/],
  ['ccName', /\b(name on (the )?card|card ?holder|holder name|cc ?name|nameoncard|karteninhaber|titular|titulaire)\b/],
  // Month and year in one field ("MM/YY"), then each on its own ("Expiry
  // month"), then any other expiry field.
  ['ccExp', /\b(mm ?(yy|yyyy|jj|aa)|exp ?date|expiration date|expiry date)\b/, true],
  ['ccMonth', /\b(exp\w* ?month|cc ?month|card ?month|month|mm|monat|mes|mois)\b/, true],
  ['ccYear', /\b(exp\w* ?year|cc ?year|card ?year|year|yy|yyyy|jahr|a[nñ]o|ann[ée]e)\b/, true],
  ['ccExp', /\b(expir(y|ation|es)?|valid (thru|through|until)|ablaufdatum|g[uü]ltig bis|caducidad|vencimiento|date d.expiration)\b/, true],
  ['email', /\b(e ?mail|courriel|correo)\b/],
  ['tel', /\b(phone|tel|telephone|mobile|cell|telefon|t[ée]l[ée]phone|tel[ée]fono|handy)\b/],
  ['organization', /\b(company|organi[sz]ation|business|firm|firma|unternehmen|empresa|entreprise|soci[ée]t[ée])\b/],
  ['line2', /\b(address ?(line ?)?2|addr ?2|line ?2|street ?2|apartment|apt|suite|unit|flat|building|adresszusatz|apartamento|appartement|compl[ée]ment)\b/],
  ['line3', /\b(address ?(line ?)?3|addr ?3|line ?3)\b/],
  ['postalCode', /\b(zip( ?code)?|postal ?code|post ?code|postcode|plz|postleitzahl|c[oó]digo postal|code postal)\b/],
  ['city', /\b(city|town|locality|suburb|ort|stadt|ciudad|ville|localit[ée]|municipality)\b/],
  ['region', /\b(state|province|region|county|prefecture|bundesland|provincia|estado|r[ée]gion|d[ée]partement)\b/],
  ['country', /\b(country|nation|land|pa[ií]s|pays)\b/],
  ['givenName', /\b(first ?name|given ?name|fname|forename|vorname|nombre|pr[ée]nom)\b/],
  ['familyName', /\b(last ?name|family ?name|surname|lname|nachname|apellidos?|nom de famille)\b/],
  ['line1', /\b(address ?(line ?)?1|addr ?1|line ?1|street|address|addr|stra(ss|ß)e|anschrift|direcci[oó]n|calle|adresse)\b/],
  ['name', /\b(full ?name|your ?name|contact name|nom|nombre completo)\b/]
];
const shown = (field) => !!(field && (field.offsetWidth || field.offsetHeight || field.getClientRects().length))
  && getComputedStyle(field).visibility !== 'hidden';
// Filled only into fields the user can see: not a tiny or transparent one.
const visible = (field) => {
  if (!shown(field)) return false;
  const rect = field.getBoundingClientRect();
  return rect.width >= 4 && rect.height >= 4 && parseFloat(getComputedStyle(field).opacity || '1') > 0.1;
};
const textTypes = ['text', 'email', 'tel', 'number'];
const eligible = (field) => (field instanceof HTMLInputElement && textTypes.includes(field.type))
  || field instanceof HTMLSelectElement || field instanceof HTMLTextAreaElement;
// Text of a label, without the field (or a list's options) inside it.
const textOf = (node, field, depth) => {
  let text = '';
  for (const child of node.childNodes) {
    if (child === field || /^(SELECT|OPTION|SCRIPT|STYLE|TEXTAREA)$/.test(child.nodeName)) continue;
    if (child.nodeType === 3) text += child.textContent;
    else if (child.nodeType === 1 && depth < 4) text += ' ' + textOf(child, field, depth + 1);
  }
  return text.slice(0, 200);
};
const describe = (field) => {
  const descriptions = [field.name, field.id, field.getAttribute('placeholder'), field.getAttribute('aria-label'),
    field.getAttribute('title')];
  let labelled = false;
  try {
    for (const label of field.labels || []) { descriptions.push(textOf(label, field, 0)); labelled = true; }
  } catch (error) { }
  const by = field.getAttribute('aria-labelledby');
  if (by) for (const id of by.split(/\s+/)) {
    const element = id && document.getElementById(id);
    if (element) { descriptions.push(textOf(element, field, 0)); labelled = true; }
  }
  // A caption just before the field that is not tied to it.
  if (!labelled && field.previousElementSibling) descriptions.push(textOf(field.previousElementSibling, field, 0));
  return descriptions.filter(Boolean).map(text => text.replace(/([a-z])([A-Z])/g, '$1 $2').toLowerCase().replace(/[_\-.\[\]:*()\/#,]+/g, ' ').replace(/\s+/g, ' ').trim());
};
const keyOf = (field) => {
  if (!eligible(field)) return null;
  const words = (field.getAttribute('autocomplete') || '').toLowerCase().trim().split(/\s+/);
  if (words.includes('webauthn')) return null;
  for (let i = words.length - 1; i >= 0; --i) {
    if (tokens[words[i]]) return { key: tokens[words[i]], explicit: true };
    if (ignored.has(words[i]) && words[i] !== 'off') return null;
  }
  if (field instanceof HTMLInputElement && field.type === 'email') return { key: 'email', explicit: true };
  const descriptions = describe(field);
  const text = descriptions.join(' ');
  for (const [key, pattern, card] of rules)
    if (pattern.test(text)) {
      if (key === 'skip') return null;
      // A street field of several lines takes the whole street.
      return { key: key === 'line1' && field instanceof HTMLTextAreaElement ? 'street' : key, explicit: false, card: !!card };
    }
  // "Name" by itself is a person's name. Don't let a generic id or
  // name="name" override a more specific label like "Pet's name" (#552).
  if (descriptions.includes('name') && !descriptions.some(part => part !== 'name' && /\bname\b/.test(part)))
    return { key: 'name', explicit: false };
  if (field instanceof HTMLInputElement && field.type === 'tel') return { key: 'tel', explicit: false };
  return null;
};
// The recognised fields of a form (or of the page, for fields in none).
const classify = (scope) => {
  const found = [];
  for (const field of Array.from(scope.querySelectorAll('input, select, textarea')).slice(0, 300)) {
    if (scope === document && field.form) continue;
    const result = keyOf(field);
    if (result) found.push(Object.assign({ field }, result));
  }
  const number = found.some((item) => item.key === 'ccNumber');
  return found.filter((item) => item.explicit || !item.card || number);
};
const scopeOf = (field) => field.form || document;
const hasPassword = (scope) => scope !== document && !!scope.querySelector('input[type=password]');
// Form history: what the user typed into a form's ordinary text fields,
// remembered under the field's name (or id) and offered again under fields
// of that name. Never a sign-in form's fields (passwords are the password
// manager's), a field or form with autocomplete=off, card or one-time-code
// fields, or fields that look like they take a secret.
const historyTypes = ['text', 'search', 'email', 'tel', 'url', 'number'];
const historyNever = /\b(cvc|cvv2?|csc|cid|security code|card verification|verification code|captcha|otp|one time (code|password)|pin|tan|password|passwort|passcode|passphrase|secret|ssn|social security)\b/;
const formlessPassword = () => Array.from(document.querySelectorAll('input[type=password]')).some((field) => !field.form);
// The name a field's values are kept under, or null. cards: the scope's
// card fields (classify), which never count.
const historyName = (field, cards) => {
  if (!(field instanceof HTMLInputElement) || !historyTypes.includes(field.type)) return null;
  const own = (field.getAttribute('autocomplete') || '').toLowerCase().trim();
  if (own.split(/\s+/).some((word) => word === 'off' || word.startsWith('cc-') || word === 'one-time-code'
    || word.endsWith('-password') || word === 'webauthn')) return null;
  // The form's autocomplete=off covers its fields that say nothing.
  if (!own && field.form && (field.form.getAttribute('autocomplete') || '').toLowerCase().trim() === 'off') return null;
  const name = String(field.name || field.id || '').trim();
  if (!name || name.length > 100) return null;
  if (field.form ? hasPassword(field.form) : formlessPassword()) return null;
  if (cards && cards.has(field)) return null;
  if (historyNever.test(describe(field).join(' '))) return null;
  return name;
};
// Fields the user typed in (a page's own values are not the user's), and
// those filled from the form history.
const typed = new WeakSet();
// Something typed since the last capture, and when the user last pressed a
// key or the pointer: the script does its work only after the user's own
// input, never for events a page or a benchmark dispatches (Speedometer's
// TodoMVCs ran 2-3x slower while every Enter and click scanned the page).
let typedSinceCapture = false;
let userInputAt = 0;
const tag = '__summitAutoFillFrame';
// Where a child frame's content starts in this frame's viewport.
const frameBox = (source) => {
  for (const element of document.querySelectorAll('iframe, frame')) {
    if (element.contentWindow !== source) continue;
    const rect = element.getBoundingClientRect();
    const style = getComputedStyle(element);
    return { x: rect.left + element.clientLeft + (parseFloat(style.paddingLeft) || 0),
      y: rect.top + element.clientTop + (parseFloat(style.paddingTop) || 0) };
  }
  return null;
};
const waiting = new Map();
let queries = 0;
// This frame's place in the page's viewport, and the page's width.
const placeInPage = () => new Promise((resolve) => {
  if (window === window.top) { resolve({ x: 0, y: 0, width: window.innerWidth }); return; }
  const id = String(++queries) + Math.random().toString(36).slice(2);
  waiting.set(id, resolve);
  setTimeout(() => { if (waiting.delete(id)) resolve(null); }, 1000);
  window.parent.postMessage({ [tag]: 'where', id }, '*');
});
const frameMessage = (event) => {
  const data = event.data;
  if (!data || typeof data !== 'object' || !Object.prototype.hasOwnProperty.call(data, tag)) return;
  event.stopImmediatePropagation();
  const source = event.source;
  if (data[tag] === 'where' && source) {
    const box = frameBox(source);
    if (!box) return;
    placeInPage().then((place) => {
      if (place) source.postMessage({ [tag]: 'here', id: data.id, x: place.x + box.x, y: place.y + box.y, width: place.width }, '*');
    });
  } else if (data[tag] === 'here' && source === window.parent) {
    const resolve = waiting.get(data.id);
    if (!resolve) return;
    waiting.delete(data.id);
    resolve({ x: Number(data.x) || 0, y: Number(data.y) || 0, width: Number(data.width) || 0 });
  }
};
window.addEventListener('message', frameMessage, true);
if (typeof summitStart === 'object' && summitStart) summitStart.messages.push(frameMessage);
const two = (number) => String(number).padStart(2, '0');
const norm = (text) => String(text == null ? '' : text).trim().toLowerCase().replace(/\s+/g, ' ');
const regionNames = (code) => {
  const names = [];
  for (const language of ['en', navigator.language]) {
    try { names.push(new Intl.DisplayNames([language], { type: 'region' }).of(code)); } catch (error) { }
  }
  return names;
};
// As the user's typing does: frameworks listen for input and change.
const dispatch = (field) => {
  field.dispatchEvent(new Event('input', { bubbles: true }));
  field.dispatchEvent(new Event('change', { bubbles: true }));
};
const setValue = (field, value) => {
  const prototype = field instanceof HTMLTextAreaElement ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
  Object.getOwnPropertyDescriptor(prototype, 'value').set.call(field, value);
  dispatch(field);
  return true;
};
const setSelect = (select, key, value) => {
  const options = Array.from(select.options);
  let match = null;
  if (key === 'ccMonth') {
    match = options.find((option) => parseInt(option.value, 10) === value)
      || options.find((option) => parseInt(option.textContent, 10) === value);
  } else if (key === 'ccYear') {
    const names = [String(value), two(value % 100)];
    match = options.find((option) => names.includes(option.value.trim())) || options.find((option) => names.includes(option.textContent.trim()));
  } else {
    const wanted = new Set([norm(value)]);
    if (key === 'country') {
      if (/^[a-z]{2}$/i.test(value)) for (const name of regionNames(String(value).toUpperCase())) wanted.add(norm(name));
      for (const option of options) {
        const code = option.value.trim();
        if (/^[a-z]{2}$/i.test(code) && regionNames(code.toUpperCase()).some((name) => norm(name) === norm(value))) wanted.add(norm(code));
      }
    }
    match = options.find((option) => wanted.has(norm(option.value)) || wanted.has(norm(option.textContent)));
  }
  if (!match || match.disabled) return false;
  if (select.value !== match.value) {
    Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, 'value').set.call(select, match.value);
    dispatch(select);
  }
  return true;
};
// Fields AutoFill filled, which choosing another entry may change again;
// what the user typed stays.
const filled = new WeakSet();
const fill = (focused, group, values) => {
  const name = [values.givenName, values.familyName].filter(Boolean).join(' ');
  const lines = String(values.street || '').split('\n').map((line) => line.trim()).filter(Boolean);
  const cardName = String(values.ccName || '').trim();
  const cardWords = cardName ? cardName.split(/\s+/) : [];
  const month = Number(values.ccMonth) || 0, year = Number(values.ccYear) || 0;
  const third = group.some((item) => item.key === 'line3');
  let count = 0;
  for (const { field, key } of group) {
    if (field.disabled || field.readOnly || !visible(field)) continue;
    const select = field instanceof HTMLSelectElement;
    if (!select && field !== focused && field.value && !filled.has(field)) continue;
    let value;
    switch (key) {
    case 'name': value = name; break;
    case 'street': value = field instanceof HTMLTextAreaElement ? lines.join('\n') : lines.join(', '); break;
    case 'line1': value = lines[0]; break;
    case 'line2': value = lines.slice(1, third ? 2 : undefined).join(', '); break;
    case 'line3': value = lines.slice(2).join(', '); break;
    case 'ccGivenName': value = cardWords.length > 1 ? cardWords.slice(0, -1).join(' ') : cardName; break;
    case 'ccFamilyName': value = cardWords.length > 1 ? cardWords[cardWords.length - 1] : ''; break;
    case 'ccMonth': value = month ? (select ? month : two(month)) : ''; break;
    case 'ccYear':
      value = !year ? '' : select ? year
        : (field.maxLength === 2 || /^\s*yy\s*$/i.test(field.placeholder || '')) ? two(year % 100) : String(year);
      break;
    case 'ccExp': {
      const long = /yyyy/i.test(field.placeholder || '') || field.maxLength >= 7;
      value = month && year ? two(month) + '/' + (long ? String(year) : two(year % 100)) : '';
      break;
    }
    default: value = values[key];
    }
    if (value === undefined || value === null || value === '') continue;
    if (select ? setSelect(field, key, value) : setValue(field, String(value))) { filled.add(field); ++count; }
  }
  return count;
};
let offered = null, offers = 0, offeredAt = 0;
// The window losing the focus (another window, or Summit's confirmation
// before a card or password is filled, #421) closes the list but keeps the
// offer's answer: only the user's choice in the list sends one.
const leave = () => {
  if (!offered) return;
  offered = null;
  if (!dialogAsks && document.hasFocus()) ++offers;
  post({ type: 'leave' }).catch(() => {});
};
const offer = (field) => {
  if (Date.now() - userInputAt > 1000) return;
  if (!(eligible(field) || (field instanceof HTMLInputElement && historyTypes.includes(field.type)))) return;
  if (field.disabled || field.readOnly || !shown(field)) return;
  const scope = scopeOf(field);
  if (separateChooser && hasPassword(scope)) return;
  // An address or card form's field offers its entries; any other text
  // field (and one of those, when nothing saved fits) its form history.
  let kind = null, mine = null, group = [], keys = [], card = false;
  if (keyOf(field) && !hasPassword(scope)) {
    const all = classify(scope);
    mine = all.find((item) => item.field === field);
    if (mine) {
      card = cardKeys.has(mine.key);
      group = all.filter((item) => cardKeys.has(item.key) === card);
      keys = Array.from(new Set(group.map((item) => item.key)));
      // A lone field that only looks like a name or a city is not a form to fill.
      if (mine.explicit || (card ? keys.includes('ccNumber') : keys.length >= 2)) kind = card ? 'card' : 'address';
    }
  }
  const history = card ? null : historyName(field, null);
  if (!kind && !history) return;
  if (dialogAsks && !summitBeginOffer(field)) return;
  const serial = ++offers;
  offered = field;
  offeredAt = Date.now();
  const rect = field.getBoundingClientRect();
  placeInPage().then((place) => {
    if (!place || !place.width || serial !== offers) return '';
    return post({ type: 'field', kind: kind || 'history', field: mine ? mine.key : '', keys, history: history || '',
      text: String(field.value || '').slice(0, 200),
      left: rect.left + place.x, top: rect.top + place.y, right: rect.right + place.x, bottom: rect.bottom + place.y,
      width: place.width });
  }).then((reply) => {
    if (serial !== offers) return;
    if (reply || separateChooser) offered = null;
    if (!reply || (separateChooser && document.activeElement !== field)) return;
    let values = null;
    try { values = JSON.parse(reply); } catch (error) { return; }
    if (!values || typeof values !== 'object') return;
    // A remembered value: this field only.
    if (typeof values.historyValue === 'string') {
      if (setValue(field, values.historyValue)) { typed.add(field); typedSinceCapture = true; }
    } else fill(field, group, values);
  }).catch(() => {});
};
const noteUserInput = (event) => { if (event.isTrusted) userInputAt = Date.now(); };
document.addEventListener('pointerdown', noteUserInput, true);
document.addEventListener('mousedown', noteUserInput, true);
document.addEventListener('keydown', noteUserInput, true);
document.addEventListener('focusin', (event) => { if (event.target !== offered) offer(event.target); }, true);
// Back into a field that has the focus already: the list again.
document.addEventListener('mousedown', (event) => {
  if (event.target === document.activeElement && !offered) offer(event.target);
}, true);
document.addEventListener('keydown', (event) => {
  if (event.key === 'ArrowDown' && !offered && event.target === document.activeElement && !event.altKey && !event.ctrlKey)
    offer(event.target);
}, true);
document.addEventListener('focusout', (event) => { if (event.target === offered) leave(); }, true);
// Typing filters the list, which stays open.
document.addEventListener('input', (event) => {
  if (!event.isTrusted || !event.target) return;
  typed.add(event.target);
  typedSinceCapture = true;
  if (event.target === offered) post({ type: 'filter', text: String(offered.value || '').slice(0, 200) }).catch(() => {});
}, true);
// A field the page scrolls into view as it gets the focus keeps its list.
window.addEventListener('scroll', () => { if (Date.now() - offeredAt > 400) leave(); }, { capture: true, passive: true });
if (!dialogAsks) window.addEventListener('resize', leave, { passive: true });
window.addEventListener('pagehide', leave);
window.addEventListener('blur', (event) => { if (event.target === window) leave(); });
// A submitted form with an address or a card the browser may offer to save.
const luhn = (digits) => {
  let sum = 0;
  for (let i = 0; i < digits.length; ++i) {
    let digit = digits.charCodeAt(digits.length - 1 - i) - 48;
    if (i % 2) { digit *= 2; if (digit > 9) digit -= 9; }
    sum += digit;
  }
  return sum % 10 === 0;
};
let lastSent = '';
const capture = (scope) => {
  if (!typedSinceCapture) return;
  if (!scope || !scope.querySelectorAll || hasPassword(scope)) return;
  typedSinceCapture = false;
  const raw = {};
  const recognised = classify(scope);
  // What the user typed into the scope's other text fields, for the form
  // history: only values they changed; the browser keeps none longer than
  // 200 characters or that look like a card number either.
  const history = [];
  const cards = new Set(recognised.filter((item) => cardKeys.has(item.key)).map((item) => item.field));
  for (const field of Array.from(scope.querySelectorAll('input')).slice(0, 300)) {
    if ((scope === document && field.form) || !typed.has(field) || !shown(field)) continue;
    const value = String(field.value || '').trim();
    if (!value || value.length > 200 || value === String(field.defaultValue || '').trim()) continue;
    const digits = value.replace(/[\s-]/g, '');
    if (/^\d{12,19}$/.test(digits) && luhn(digits)) continue;
    const name = historyName(field, cards);
    if (name && history.length < 50) history.push([name, value]);
  }
  for (const { field, key } of recognised) {
    if (!shown(field) || raw[key]) continue;
    let value = '';
    if (field instanceof HTMLSelectElement) {
      const option = field.selectedOptions[0];
      if (!option || !option.value) continue;
      // A list's value when it is a code or a name ("IL", "United States"),
      // its text when the value is a number only the site knows.
      value = (key === 'country' || key === 'region') && !/^[a-z][a-z .'-]{0,40}$/i.test(option.value.trim())
        ? (option.textContent.trim() || option.value) : option.value.trim();
    } else value = String(field.value || '').trim();
    if (value && value.length <= 500) raw[key] = value;
  }
  const address = {};
  if (raw.givenName || raw.familyName) {
    address.givenName = raw.givenName || '';
    address.familyName = raw.familyName || '';
  } else if (raw.name) {
    const words = raw.name.split(/\s+/);
    address.givenName = words.length > 1 ? words.slice(0, -1).join(' ') : raw.name;
    address.familyName = words.length > 1 ? words[words.length - 1] : '';
  }
  const lines = raw.street ? raw.street.split(/\r?\n/) : [raw.line1, raw.line2, raw.line3];
  address.street = lines.map((line) => String(line || '').trim()).filter(Boolean).join('\n');
  for (const key of ['organization', 'city', 'region', 'postalCode', 'country', 'email', 'tel']) if (raw[key]) address[key] = raw[key];
  let card = null;
  const digits = String(raw.ccNumber || '').replace(/[\s-]/g, '');
  if (/^\d{12,19}$/.test(digits) && luhn(digits)) {
    card = { number: digits, name: raw.ccName || [raw.ccGivenName, raw.ccFamilyName].filter(Boolean).join(' ') };
    let month = parseInt(raw.ccMonth, 10) || 0, year = parseInt(raw.ccYear, 10) || 0;
    const expiry = /^\s*(\d{1,2})\s*[\/\-. ]\s*(\d{4}|\d{2})\s*$/.exec(raw.ccExp || '');
    if (expiry) { month = parseInt(expiry[1], 10); year = parseInt(expiry[2], 10); }
    if (year > 0 && year < 100) year += 2000;
    if (month >= 1 && month <= 12) card.month = month;
    if (year >= 2000 && year < 2100) card.year = year;
  }
  const hasAddress = Object.keys(address).some((key) => address[key]);
  if (!hasAddress && !card && !history.length) return;
  const message = { type: 'submit', address: hasAddress ? address : null, card, history };
  const key = JSON.stringify(message);
  if (key === lastSent) return;
  lastSent = key;
  post(message).catch(() => {});
};
document.addEventListener('submit', (event) => capture(event.target), true);
// Pages that send their forms with script: a click on a button, or Enter.
document.addEventListener('click', (event) => {
  if (!event.isTrusted || !typedSinceCapture) return;
  const button = event.target && event.target.closest && event.target.closest('button, input[type=submit], input[type=button], [role=button]');
  if (button) setTimeout(() => capture(button.form || document), 0);
}, true);
document.addEventListener('keydown', (event) => {
  if (event.isTrusted && typedSinceCapture && event.key === 'Enter' && event.target instanceof HTMLInputElement) capture(event.target.form || document);
}, true);
})();)js";
const char* const kEmbedsScript = R"js((() => {
if (window.top !== window || window.__summitEmbeds) return;
window.__summitEmbeds = true;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitEmbeds;
if (!handler) return;
const providers = [
  [/^https?:\/\/([a-z0-9-]+\.)*(youtube\.com|youtube-nocookie\.com)\/embed\//i, 'YouTube video'],
  [/^https?:\/\/player\.vimeo\.com\/video\//i, 'Vimeo video'],
  [/^https?:\/\/platform\.(twitter|x)\.com\/embed\//i, 'Post on X'],
  [/^https?:\/\/([a-z0-9-]+\.)*facebook\.com\/plugins\/(post|video)\.php/i, 'Facebook post'],
  [/^https?:\/\/([a-z0-9-]+\.)*instagram\.com\/(p|reel)\//i, 'Instagram post'],
  [/^https?:\/\/([a-z0-9-]+\.)*tiktok\.com\/(embed|player)\//i, 'TikTok video'],
];
// Placeholder -> its frame; frames with a placeholder, and the display each
// had before (state of this world only: the page cannot reach it).
const boxes = new Map();
const handled = new WeakSet();
const displays = new WeakMap();
let on = null;
const kindOf = (src) => { for (const [pattern, label] of providers) if (pattern.test(src)) return label; return null; };
// Without the fragment: the browser lets exactly this address through.
const loadURL = (src) => src.replace(/#.*$/, '').replace(/^(https?:\/\/)(www\.)?youtube\.com\/embed\//i, '$1www.youtube-nocookie.com/embed/');
const loading = new WeakSet();
const allowed = new WeakMap();
// The browser answers once its exceptions are in force.
const load = (targets, type) => {
  targets = targets.filter((box) => boxes.has(box) && !loading.has(box));
  if (!targets.length) return;
  for (const box of targets) loading.add(box);
  const urls = targets.map((box) => loadURL(boxes.get(box).src));
  handler.postMessage(JSON.stringify({ type, frames: urls })).catch(() => '').then(() => {
    targets.forEach((box, index) => {
      const frame = boxes.get(box);
      if (!frame) return;
      boxes.delete(box);
      frame.style.display = displays.has(frame) ? displays.get(frame) : '';
      box.remove();
      allowed.set(frame, urls[index]);
      frame.src = urls[index];
    });
  });
};
const button = (text, action) => {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = text;
  b.style.cssText = 'all:initial;font:13px system-ui,sans-serif;color:#202124;background:#fff;border-radius:4px;padding:5px 12px;margin:0 4px;cursor:pointer';
  b.addEventListener('click', (event) => {
    event.preventDefault();
    event.stopPropagation();
    if (event.isTrusted) action();
  }, true);
  return b;
};
const placeholder = (frame, label) => {
  if (handled.has(frame)) return;
  handled.add(frame);
  let host = '';
  try { host = new URL(frame.src).hostname.replace(/^www\./, ''); } catch (error) { return; }
  const width = frame.offsetWidth || parseInt(frame.getAttribute('width')) || 560;
  const height = frame.offsetHeight || parseInt(frame.getAttribute('height')) || 315;
  const box = document.createElement('div');
  // WebKit collapses a frame whose load a rule blocked (display: none
  // !important): that is not the page's own display.
  const collapsed = frame.style.display === 'none' && frame.style.getPropertyPriority('display') === 'important';
  if (!displays.has(frame)) displays.set(frame, collapsed ? '' : frame.style.display);
  box.setAttribute('data-summit-embed', label);
  box.style.cssText = 'all:initial;box-sizing:border-box;display:inline-flex;vertical-align:top;flex-direction:column;align-items:center;justify-content:center;'
    + 'text-align:center;background:#2b2d31;color:#f1f1f1;font:14px system-ui,sans-serif;border-radius:8px;padding:12px;max-width:100%;overflow:hidden';
  box.style.width = width + 'px';
  box.style.height = Math.max(height, 120) + 'px';
  const title = document.createElement('div');
  title.textContent = label;
  title.style.cssText = 'all:initial;font:bold 15px system-ui,sans-serif;color:#f1f1f1;margin-bottom:6px';
  const note = document.createElement('div');
  note.textContent = 'Summit stopped it loading: ' + host + ' would learn that you read this page.';
  note.style.cssText = 'all:initial;font:12px system-ui,sans-serif;color:#c8c8c8;margin-bottom:10px;max-width:90%';
  const row = document.createElement('div');
  row.style.cssText = 'all:initial;display:flex;justify-content:center';
  row.append(button('Load', () => load([box], 'load')), button('Always for this site', () => load([...boxes.keys()], 'always')));
  box.append(title, note, row);
  frame.style.display = 'none';
  frame.parentNode.insertBefore(box, frame);
  boxes.set(box, frame);
};
const scan = (root) => {
  if (on !== true) return;
  const frames = root.tagName === 'IFRAME' ? [root] : root.querySelectorAll ? root.querySelectorAll('iframe') : [];
  for (const frame of frames) {
    const label = frame.src && frame.parentNode && kindOf(frame.src);
    if (label) placeholder(frame, label);
  }
};
const observer = new MutationObserver((records) => {
  for (const record of records) {
    if (record.type === 'attributes') {
      // A frame given another address by the page: a placeholder again
      // (not when Load gave it its address).
      const frame = record.target;
      if (frame.src === allowed.get(frame)) continue;
      if (handled.has(frame) && ![...boxes.values()].includes(frame)) handled.delete(frame);
      scan(frame);
      continue;
    }
    for (const node of record.addedNodes) if (node.nodeType === 1) scan(node);
  }
});
handler.postMessage(JSON.stringify({ type: 'state' })).then((reply) => {
  on = reply === 'on';
  if (!on) return;
  observer.observe(document, { childList: true, subtree: true, attributes: true, attributeFilter: ['src'] });
  scan(document);
}).catch(() => {});
})();)js";

// The mobile and Win32 choosers live outside the page. The keyboard can
// resize the viewport while an offer is pending. Only the anchored popups
// in the other ports need to close on resize.
std::string WhenUserStarts(std::initializer_list<std::string_view> scripts)
{
    std::string helpers;
    for (const auto script : scripts) {
        if (script.empty())
            continue;
        helpers += "(summitStart) => {\n";
        helpers += script;
        helpers += "\n},\n";
    }
    if (helpers.empty())
        return {};
    std::string stub = R"js((() => {
// The helpers for the user's saved data start with the user (#614): at the
// frame's first trusted key or pointer press, as a sign-in field gets the
// focus, when a child frame asks where it is (their frame messages), as the
// top frame loses the focus (to a frame) or comes back from the back-forward
// cache with it. Until then the page's own events (a benchmark's thousands
// of synthetic clicks, keys and inputs) call only these few listeners.
const helpers = [
)js";
    stub += helpers;
    stub += R"js(];
const types = ['pointerdown', 'mousedown', 'touchstart', 'keydown', 'beforeinput', 'focusin', 'blur', 'pageshow', 'message'];
const tags = ['__summitPasskeyFrame', '__summitAutoFillFrame'];
const textTypes = ['', 'text', 'email', 'tel'];
// What the browser offers saved accounts or passkeys for as it gets the focus.
const signInField = (field) => {
  if (!(field instanceof HTMLInputElement)) return false;
  const type = (field.getAttribute('type') || '').toLowerCase();
  if (type === 'password' || type === 'email'
      || /\b(webauthn|username|email|current-password|new-password|one-time-code)\b/i.test(field.getAttribute('autocomplete') || ''))
    return true;
  const root = field.form || field.getRootNode();
  return textTypes.includes(type) && !!(root && root.querySelector && root.querySelector('input[type=password]'));
};
let started = false;
const listener = (event) => {
  if (started) return;
  const type = event.type;
  if (type === 'message') {
    const data = event.data;
    if (!data || typeof data !== 'object' || !tags.some((tag) => Object.prototype.hasOwnProperty.call(data, tag))) return;
  } else if (!event.isTrusted) {
    return;
  } else if (type === 'focusin') {
    if (!signInField(event.composedPath()[0])) return;
  } else if (type === 'blur') {
    if (event.target !== window || window !== window.top) return;
  } else if (type === 'pageshow') {
    if (!event.persisted || !document.hasFocus()) return;
  }
  started = true;
  for (const name of types) window.removeEventListener(name, listener, name !== 'blur');
  // Listeners a helper adds on the document still hear this event (the
  // window's come first); those on the window, and messages, do not:
  // summitStart passes them on.
  const summitStart = { event, messages: [] };
  for (const helper of helpers) {
    try { helper(summitStart); } catch (error) { }
  }
  if (type === 'message')
    for (const handle of summitStart.messages) handle(event);
};
// The window's own blur only (not in the capture phase, which every field's
// blur passes through), and in the top frame only.
for (const name of types)
  if (name !== 'blur' || window === window.top) window.addEventListener(name, listener, { capture: name !== 'blur', passive: true });
})();)js";
    return stub;
}

std::string SavedDetailsScript(bool passwords, bool cards, bool list)
{
    std::string script = std::string("(() => {\nconst summitDialogAsks = ") + (list ? "false" : "true") + ";\nconst summitKeepsCards = " + (cards ? "true" : "false") + R"js(;
if (window !== window.top || !window.isSecureContext || self.origin === 'null') return;
// Returning from a native dialog focuses the field again. Consume the
// gesture once, so neither Fill nor Cancel opens another dialog or
// supersedes an outstanding answer. A fresh click or ArrowDown retries.
let offerUntil = 0, tabbing = false;
const armOffer = (event) => {
  if (!event.isTrusted) return;
  tabbing = event.type === 'keydown' && event.key === 'Tab';
  if (event.type === 'keydown' && !tabbing && event.key !== 'ArrowDown') return;
  offerUntil = performance.now() + 1000;
};
for (const type of ['pointerdown', 'mousedown', 'keydown']) document.addEventListener(type, armOffer, true);
const summitBeginOffer = (field, typing) => {
  if (!offerUntil || performance.now() > offerUntil) return false;
  offerUntil = 0;
  return !tabbing || (!field.value && !typing);
};
const summitTopFrameChooser = (handler, message) => {
  if (!summitKeepsCards) delete message.card;
  return handler.postMessage(JSON.stringify({ ...message, frameOrigin: self.origin, topFrame: true }));
};
)js";
    script += passwords ? kPasswordScript : kAutoFillScript;
    return script + "\n})();";
}
}

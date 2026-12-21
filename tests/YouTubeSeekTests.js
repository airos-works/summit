// Run with node tests/YouTubeSeekTests.js. Use a fake clock so these checks
// need neither a YouTube connection nor a particular playback failure.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const source = fs.readFileSync(path.join(__dirname, '../src/core/YouTubeSeek.h'), 'utf8').split('R"JS(')[1].split(')JS"')[0];

class Video {
    duration = 600;
    currentTime = 95.4;
    readyState = 1;
    seeking = true;
    isConnected = true;
    played = { length: 1 };
    matches() { return true; }
    closest() { return null; }
}

function fixture() {
    const events = {}, messages = [], loads = [];
    const location = new URL('https://www.youtube.com/results?search_query=Cats');
    location.replace = url => loads.push(url);
    let timeout;
    const document = { addEventListener(type, fn) { events[type] = fn; } };
    const window = { addEventListener: document.addEventListener };
    vm.runInNewContext(source, { window, document, location, URL, HTMLVideoElement: Video,
        webkit: { messageHandlers: { summitSeek: { postMessage: page => messages.push(page) } } },
        setTimeout(fn, ms) { assert.equal(ms, 5000); timeout = fn; },
        clearTimeout() { timeout = null; } });
    location.href = 'https://www.youtube.com/watch?v=abcdefghijk&list=one&t=20s';
    const video = new Video();
    return { video, window, location, messages, loads, fire: type => events[type]({target: video}), tick: () => timeout?.() };
}

{
    const f = fixture();
    f.fire('seeking');
    assert.deepEqual(f.messages, []);
    f.tick();
    assert.deepEqual(f.messages, [f.location.href]);
    assert.deepEqual(f.loads, []);
    f.window.summitRetrySeek();
    f.window.summitRetrySeek();
    assert.deepEqual(f.loads, ['https://www.youtube.com/watch?v=abcdefghijk&list=one&t=95s']);
}
for (const event of ['seeked', 'playing', 'emptied', 'error', 'visibilitychange', 'pagehide']) {
    for (const offered of [false, true]) {
        const f = fixture();
        f.fire('seeking');
        if (offered) f.tick();
        f.fire(event);
        f.tick();
        f.window.summitRetrySeek();
        assert.deepEqual(f.messages, offered ? [f.location.href, ''] : []);
        assert.deepEqual(f.loads, []);
    }
}
for (const change of [{ seeking: false }, { readyState: 4 }, { isConnected: false },
    { currentTime: 0 }, { duration: Infinity }, { closest: () => ({}) }, { played: { length: 0 } }]) {
    const f = fixture();
    Object.assign(f.video, change);
    f.fire('seeking');
    f.tick();
    assert.deepEqual(f.messages, []);
}
{
    const f = fixture();
    f.fire('seeking');
    f.tick();
    f.location.search = '?v=another';
    f.window.summitRetrySeek();
    assert.deepEqual(f.loads, []);
}

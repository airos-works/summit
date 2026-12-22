#!/usr/bin/env node
// What the page script of automatic Picture in Picture (#719) says about a
// video's sound, in engines that list its tracks and in one that does not.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const source = readFileSync(new URL('../src/core/AutoPictureInPicture.cpp', import.meta.url), 'utf8');
const script = source.slice(source.indexOf('R"js(') + 5, source.indexOf(')js"'));

const said = (properties) => {
    class HTMLVideoElement { }
    class MediaStream { }
    const video = Object.assign(new HTMLVideoElement, {
        readyState: 4, paused: false, ended: false, muted: false, volume: 1, duration: 120, srcObject: null, dataset: {},
        hasAttribute: () => false, getBoundingClientRect: () => ({ width: 640, height: 360 }),
    }, properties);
    const messages = [], timers = [];
    vm.runInNewContext(script, {
        HTMLVideoElement, MediaStream, AbortController, addEventListener() { }, clearTimeout() { },
        setTimeout: (callback) => timers.push(callback),
        document: { readyState: 'complete', addEventListener() { }, querySelectorAll: () => [video] },
        webkit: { messageHandlers: { summitAutoPip: { postMessage: async (text) => { messages.push(JSON.parse(text)); } } } },
    });
    for (const callback of timers) callback();
    assert.equal(messages.length, 1);
    return messages[0].sound;
};

const none = { length: 0 }, one = { length: 1 };
assert.equal(said({ videoTracks: one, audioTracks: one }), true);
assert.equal(said({ videoTracks: one, audioTracks: none }), false, 'a silent film');
assert.equal(said({ videoTracks: none, audioTracks: none }), true, 'an engine that lists no tracks');
assert.equal(said({}), true, 'an engine without track lists');
assert.equal(said({ videoTracks: none, audioTracks: none, muted: true }), false);
console.log('automatic picture in picture script: ok');

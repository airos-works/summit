#!/usr/bin/env node
// Which videos the page script of core/VideoCodecHelp says something about.
// The states are the engine's (GStreamer) for real files, 23 December 2026.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const source = readFileSync(new URL('../src/core/VideoCodecHelp.cpp', import.meta.url), 'utf8');
const script = source.slice(source.indexOf('R"js(') + 5, source.indexOf(')js"'));

const none = { h264: false, hevc: false, mpeg4: true, phase: 'idle', adds: { h264: true, hevc: false, mpeg4: false } };
const playsH264 = { ...none, h264: true, adds: { h264: false, hevc: false, mpeg4: false } };

// The text on the video after 15 seconds, or null.
const said = async (options, properties, { answer = { ok: true, type: 'basic' }, types = [], steps = 40 } = {}) => {
    class Node {
        constructor(name) {
            this.localName = name; this.children = []; this.attributes = {}; this.isConnected = true; this.textContent = '';
            const values = {};
            this.style = { getPropertyValue: (key) => values[key] ?? '', setProperty: (key, value) => { values[key] = value; } };
        }
        append(child) { this.children.push(child); }
        setAttribute(name, value) { this.attributes[name] = value; }
        attachShadow() { return this.root = new Node('root'); }
        addEventListener() { }
        remove() { this.isConnected = false; if (said.host === this) said.host = null; }
        getBoundingClientRect() { return { left: 0, top: 0, width: 640, height: 360, bottom: 360 }; }
        get text() { return [this.localName === 'style' ? '' : this.textContent, ...this.children.map((child) => child.text)].filter(Boolean).join('|'); }
    }
    class HTMLVideoElement extends Node {
        after(host) { said.host = host; }
        canPlayType(type) { return /avc1|hvc1/.test(type) ? '' : 'maybe'; }
    }
    class MediaStream { }
    said.host = null;
    const video = Object.assign(new HTMLVideoElement('video'), {
        src: 'https://site.example/clip.mp4', currentSrc: '', readyState: 0, networkState: 3, videoWidth: 0, error: null, mediaKeys: null,
        srcObject: null, autoplay: false, paused: true, videoTracks: { length: 0 }, audioTracks: { length: 0 },
    }, properties);
    video.children = types.map((type) => ({ localName: 'source', type, src: 'https://site.example/clip.mp4' }));
    // A player in a shadow tree, as Reddit's.
    const inner = { querySelectorAll: () => [video], children: [] };
    let now = 0, timers = [], asked = 0;
    vm.runInNewContext(script, {
        HTMLVideoElement, MediaStream, AbortController, URL, innerHeight: 800, addEventListener() { },
        Date: { now: () => now }, performance: { now: () => 0 },
        setTimeout: (run, ms) => { const timer = { run, at: now + ms }; timers.push(timer); return timer; },
        clearTimeout: (timer) => { timers = timers.filter((other) => other !== timer); },
        fetch: async () => { ++asked; if (!answer) throw new TypeError('Load failed'); return answer; },
        document: {
            readyState: 'complete', documentElement: {}, hidden: false, addEventListener() { }, createElement: (name) => new Node(name),
            querySelectorAll: () => [],
            evaluate: (path, root) => {
                assert.notEqual(root, inner, 'the engine takes no shadow root here');
                return { snapshotLength: 1, snapshotItem: () => ({ shadowRoot: inner }) };
            },
        },
        webkit: { messageHandlers: { summitVideoHelp: { postMessage: async () => { } } } },
    })(options);
    for (let i = 0; i < steps && now < 15000 && timers.length; ++i) {
        const timer = timers.reduce((first, other) => other.at < first.at ? other : first);
        timers = timers.filter((other) => other !== timer);
        now = Math.max(now, timer.at);
        timer.run();
        await new Promise((resolve) => setImmediate(resolve));
    }
    said.asked = asked;
    return said.host && said.host.root.text;
};

const failed = { networkState: 3, error: { code: 4, message: '' } };
const sound = { readyState: 4, networkState: 1, audioTracks: { length: 1 } };
const blob = { src: 'blob:https://site.example/1' };

assert.match(await said(none, failed), /cannot be played\|It probably needs H\.264.*Install Codecs/);
assert.match(await said(none, sound), /picture cannot be shown\|It probably needs H\.264/, 'sound over a black picture');
assert.match(await said(none, { ...blob, networkState: 3 }), /probably needs H\.264/, 'a player that gave up (Reddit)');
assert.equal(said.asked, 0);
assert.match(await said(none, { ...blob, networkState: 2, autoplay: true }), /probably needs H\.264/, 'Media Source that stays empty');
assert.equal(await said(none, { ...blob, networkState: 2 }), null, 'nobody asked for it to play');
assert.match(await said(none, { src: '' }, { types: ['video/mp4; codecs="avc1.42E01E, mp4a.40.2"'] }), /It needs H\.264/);
const hevc = await said(none, { src: '' }, { types: ['video/mp4; codecs="hvc1.1.6.L63.90"'] });
assert.match(hevc, /It needs HEVC/);
assert.doesNotMatch(hevc, /Install/, 'Fedora has no HEVC');

// Not a matter of codecs.
assert.equal(await said(none, { ...sound, videoWidth: 640 }), null, 'a video that plays');
assert.equal(await said(none, { ...sound, src: 'https://site.example/talk.m4a?x=1' }), null, 'a sound file');
assert.equal(await said(none, { ...failed, error: { code: 4, message: 'R1: Received 404 HTTP error code' } }), null);
assert.match(await said(none, { ...failed, error: { code: 3, message: 'S7: Internal data stream error.' } }), /H\.264/);
assert.equal(await said(none, failed, { answer: { ok: false, type: 'basic' } }), null, 'a dead link');
assert.equal(await said(none, failed, { answer: null }), null, 'a blocked address');
assert.match(await said(none, failed, { answer: { ok: false, type: 'opaque' } }), /H\.264/, 'another site does not tell');
assert.equal(await said(none, { ...failed, mediaKeys: {} }), null, 'an encrypted video');
assert.equal(await said(none, { src: '', networkState: 0 }), null, 'a video without a source yet');

// With H.264, players that gave up have other reasons.
assert.equal(await said(playsH264, { ...blob, networkState: 3 }), null);
assert.match(await said(playsH264, sound), /may need a codec.*such as HEVC/);
assert.match(await said({ ...none, phase: 'restart' }, failed), /are installed\|Quit Summit/);
const typed = { types: ['video/mp4; codecs="hvc1.1.6.L63.90"'] };
assert.match(await said({ ...none, phase: 'restart' }, { src: '' }, typed), /It needs HEVC.*How to Fix This/, 'nothing that was installed plays it');
assert.match(await said({ ...none, phase: 'installing' }, failed), /cannot be played\|Installing video codecs…\|How/);
console.log('video codec help script: ok');

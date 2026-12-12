// importScripts in a service worker (#551).
importScripts('probe.js');
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('message', e => e.source.postMessage({ ok: self.probeValue === 'probe-ok', text: String(self.probeValue) }));

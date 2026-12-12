// Answers every request of its clients with fetch(), and fetches a URL on request (#551).
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => e.respondWith(fetch(e.request)));
self.addEventListener('message', e => {
    fetch(e.data.url, { cache: 'no-store' }).then(r => r.text()).then(
        text => e.source.postMessage({ ok: true, text: text.slice(0, 40) }),
        error => e.source.postMessage({ ok: false, error: String(error) }));
});

// Answers every request of its clients with fetch(), and fetches a URL on request (#551).
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => e.respondWith(fetch(e.request)));
self.addEventListener('message', e => {
    // no-cors: the test servers send no CORS headers; a Local Network Access refusal still rejects.
    fetch(e.data.url, { cache: 'no-store', mode: 'no-cors' }).then(async r => `${r.type} ${(await r.text()).slice(0, 40)}`).then(
        text => e.source.postMessage({ ok: true, text }),
        error => e.source.postMessage({ ok: false, error: String(error) }));
});

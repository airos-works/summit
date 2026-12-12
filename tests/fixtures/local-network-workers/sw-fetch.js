// Answers every request of its clients with fetch(), and fetches a URL (#551) or opens a WebSocket (#555) on request.
// Opens a WebSocket to url, sends a line and waits for the echo (#555).
function socketEcho(url) {
    return new Promise(resolve => {
        let socket;
        try {
            socket = new WebSocket(url);
        } catch (error) {
            return resolve({ ok: false, error: String(error) });
        }
        const timer = setTimeout(() => { socket.close(); resolve({ ok: false, error: 'timed out' }); }, 8000);
        socket.onopen = () => socket.send('echo-ok');
        socket.onmessage = e => { clearTimeout(timer); socket.close(); resolve({ ok: true, text: `open ${e.data}` }); };
        socket.onclose = e => { clearTimeout(timer); resolve({ ok: false, error: `closed ${e.code} before an echo` }); };
    });
}
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => e.respondWith(fetch(e.request)));
self.addEventListener('message', e => {
    if (e.data.ws)
        return socketEcho(e.data.ws).then(result => e.source.postMessage(result));
    // no-cors: the test servers send no CORS headers; a Local Network Access refusal still rejects.
    fetch(e.data.url, { cache: 'no-store', mode: 'no-cors' }).then(async r => `${r.type} ${(await r.text()).slice(0, 40)}`).then(
        text => e.source.postMessage({ ok: true, text }),
        error => e.source.postMessage({ ok: false, error: String(error) }));
});

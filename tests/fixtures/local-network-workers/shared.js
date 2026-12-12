// importScripts and fetch() (#551) and WebSockets (#555) in a shared worker.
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
importScripts('probe.js');
onconnect = e => {
    const port = e.ports[0];
    port.onmessage = m => {
        if (m.data.ws)
            return socketEcho(m.data.ws).then(result => port.postMessage(result));
        if (!m.data.url)
            return port.postMessage({ ok: self.probeValue === 'probe-ok', text: String(self.probeValue) });
        // no-cors: the test servers send no CORS headers; a Local Network Access refusal still rejects.
        fetch(m.data.url, { cache: 'no-store', mode: 'no-cors' }).then(async r => `${r.type} ${(await r.text()).slice(0, 40)}`).then(
            text => port.postMessage({ ok: true, text }),
            error => port.postMessage({ ok: false, error: String(error) }));
    };
};

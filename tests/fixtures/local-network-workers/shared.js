// importScripts and fetch() in a shared worker (#551).
importScripts('probe.js');
onconnect = e => {
    const port = e.ports[0];
    port.onmessage = m => {
        if (!m.data.url)
            return port.postMessage({ ok: self.probeValue === 'probe-ok', text: String(self.probeValue) });
        // no-cors: the test servers send no CORS headers; a Local Network Access refusal still rejects.
        fetch(m.data.url, { cache: 'no-store', mode: 'no-cors' }).then(async r => `${r.type} ${(await r.text()).slice(0, 40)}`).then(
            text => port.postMessage({ ok: true, text }),
            error => port.postMessage({ ok: false, error: String(error) }));
    };
};

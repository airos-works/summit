// importScripts and fetch() in a shared worker (#551).
importScripts('probe.js');
onconnect = e => {
    const port = e.ports[0];
    port.onmessage = m => {
        if (!m.data.url)
            return port.postMessage({ ok: self.probeValue === 'probe-ok', text: String(self.probeValue) });
        fetch(m.data.url, { cache: 'no-store' }).then(r => r.text()).then(
            text => port.postMessage({ ok: true, text: text.slice(0, 40) }),
            error => port.postMessage({ ok: false, error: String(error) }));
    };
};

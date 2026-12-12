// Local Network Access in workers (#551, #555). Each test resolves to a line of text.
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
function log(line) { document.getElementById('log').textContent += line + '\n'; return line; }
function timeout(ms, what) { return new Promise((_, reject) => setTimeout(() => reject(new Error(what + ': timed out')), ms)); }

async function activeRegistration(script, scope) {
    const registration = await navigator.serviceWorker.register(script, { scope });
    const worker = registration.installing || registration.waiting || registration.active;
    if (worker.state !== 'activated') {
        await Promise.race([new Promise(resolve => worker.addEventListener('statechange', () => {
            if (worker.state === 'activated')
                resolve();
        })), timeout(10000, 'activation')]);
    }
    return registration;
}

function loadFrame(url) {
    return new Promise(resolve => {
        const frame = document.createElement('iframe');
        frame.onload = () => resolve(frame);
        frame.src = url;
        document.body.append(frame);
        setTimeout(() => resolve(frame), 10000);
    });
}

async function frameResult(url) {
    const frame = await loadFrame(url);
    await new Promise(resolve => setTimeout(resolve, 300));
    const title = frame.contentDocument ? frame.contentDocument.title : '(no document)';
    const probe = frame.contentWindow ? frame.contentWindow.probeValue : undefined;
    return (title === 'page-ok' && probe === 'probe-ok' ? 'PASS' : 'FAIL') + ` title=${title} probe=${probe}`;
}

function messageWorker(worker, data) {
    return Promise.race([new Promise(resolve => {
        navigator.serviceWorker.addEventListener('message', e => resolve(e.data), { once: true });
        worker.postMessage(data);
    }), timeout(10000, 'service worker reply')]);
}

function sharedWorkerMessage(data) {
    const worker = new SharedWorker('shared.js');
    worker.port.start();
    return Promise.race([new Promise(resolve => {
        worker.port.onmessage = e => resolve(e.data);
        worker.port.postMessage(data);
    }), timeout(10000, 'shared worker reply')]);
}

function reply(result) { return (result.ok ? 'OK ' + result.text : 'REFUSED ' + result.error); }

const lnaTests = {
    async t1() { await activeRegistration('sw-fetch.js', 'sw1/'); return frameResult('sw1/page.html'); },
    async t2() {
        const registration = await activeRegistration('sw-import.js', 'sw2/');
        const result = await messageWorker(registration.active, {});
        return (result.ok ? 'PASS ' : 'FAIL ') + result.text;
    },
    async t3() { const result = await sharedWorkerMessage({}); return (result.ok ? 'PASS ' : 'FAIL ') + result.text; },
    async t4() { await activeRegistration('sw-passthrough.js', 'sw4/'); return frameResult('sw4/page.html'); },
};

async function lnaRun(name) {
    try {
        return log(`${name} (${location.host}): ${await lnaTests[name]()}`);
    } catch (error) {
        return log(`${name} (${location.host}): FAIL ${error}`);
    }
}

async function swFetch(url) {
    try {
        const registration = await activeRegistration('sw-fetch.js', 'sw1/');
        return log(`swFetch ${url} from ${location.host}: ${reply(await messageWorker(registration.active, { url }))}`);
    } catch (error) {
        return log(`swFetch ${url} from ${location.host}: FAIL ${error}`);
    }
}

async function sharedFetch(url) {
    try {
        return log(`sharedFetch ${url} from ${location.host}: ${reply(await sharedWorkerMessage({ url }))}`);
    } catch (error) {
        return log(`sharedFetch ${url} from ${location.host}: FAIL ${error}`);
    }
}

// WebSockets (#555): url is ws://HOST:PORT/ of ws-echo.py.
async function pageSocket(url) {
    return log(`pageSocket ${url} from ${location.host}: ${reply(await socketEcho(url))}`);
}

async function swSocket(url) {
    try {
        const registration = await activeRegistration('sw-fetch.js', 'sw1/');
        return log(`swSocket ${url} from ${location.host}: ${reply(await messageWorker(registration.active, { ws: url }))}`);
    } catch (error) {
        return log(`swSocket ${url} from ${location.host}: FAIL ${error}`);
    }
}

async function sharedSocket(url) {
    try {
        return log(`sharedSocket ${url} from ${location.host}: ${reply(await sharedWorkerMessage({ ws: url }))}`);
    } catch (error) {
        return log(`sharedSocket ${url} from ${location.host}: FAIL ${error}`);
    }
}

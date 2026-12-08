(async () => {
    // Serve /fixture and /echo on loopback. /redirect-other returns a 302 to the other loopback hostname.
    const target = new URL('/echo', location.href);
    target.hostname = 'localhost';
    const fields = document.documentElement.dataset;

    function xhrStatus(Constructor) {
        return new Promise((resolve, reject) => {
            const request = new Constructor();
            request.open('GET', target.href);
            request.onload = () => resolve(request.status);
            request.onerror = () => reject(new Error('Request failed'));
            request.send();
        });
    }

    async function fetchResult(mode) {
        const response = await fetch(target.href, { mode });
        return [response.type, response.status, (await response.text()).length > 0].join('/');
    }

    const cases = [
        ['extensionNoCors', () => fetchResult('no-cors')],
        ['extensionSameOrigin', () => fetchResult('same-origin')],
        ['extensionFetch', async () => (await fetch(target.href)).status],
        ['extensionXHR', () => xhrStatus(XMLHttpRequest)],
        ['pageFetch', async () => (await content.fetch(target.href)).status],
        ['pageXHR', () => xhrStatus(content.XMLHttpRequest)],
    ];
    for (const [name, readStatus] of cases) {
        try {
            fields[name] = String(await readStatus());
        } catch {
            fields[name] = 'denied';
        }
    }

    const manual = await fetch(new URL('/redirect-other', location.href), { redirect: 'manual' });
    fields.manualRedirect = JSON.stringify({ type: manual.type, status: manual.status, body: await manual.text() });

    const request = new XMLHttpRequest();
    request.open('GET', target.href, false);
    const events = [];
    for (const type of ['readystatechange', 'load', 'error', 'loadend'])
        request.addEventListener(type, () => events.push(type));
    let exception = null;
    try {
        request.send();
    } catch (error) {
        exception = error.name;
    }
    fields.synchronousXHR = JSON.stringify({ exception, status: request.status, events });
})().catch(error => { document.documentElement.dataset.fixtureError = String(error); });

(async () => {
    // Serve /fixture and /echo from the same loopback server, without CORS headers.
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
})().catch(error => { document.documentElement.dataset.fixtureError = String(error); });

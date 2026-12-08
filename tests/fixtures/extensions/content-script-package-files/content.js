(async () => {
    const packageURL = file => browser.runtime.getURL(file);
    const fields = document.documentElement.dataset;
    const relativePath = './fixture';
    for (const [name, operation] of [
        ['relativeRequest', () => new Request(relativePath).url],
        ['relativeFetch', async () => (await fetch(relativePath)).url],
        ['relativeXHR', () => new XMLHttpRequest().open('GET', relativePath)],
    ]) {
        try { await operation(); fields[name] = 'accepted'; }
        catch (error) { fields[name] = error.name; }
    }
    fields.pageRelativeURL = (await content.fetch(relativePath)).url;

    fields.privateText = await (await fetch(packageURL('sample.txt'))).text();
    fields.privateModule = (await import(packageURL('sample.mjs'))).message;
    fields.publicText = await (await fetch(packageURL('public.txt'))).text();
    fields.publicModule = (await import(packageURL('public.mjs'))).message;
    function readXHR(Constructor, file) {
        return new Promise((resolve, reject) => {
            const xhr = new Constructor();
            xhr.open('GET', packageURL(file));
            xhr.onload = () => resolve(xhr.responseText);
            xhr.onerror = () => reject(new Error('Package request failed'));
            xhr.send();
        });
    }
    fields.privateXHR = await readXHR(XMLHttpRequest, 'sample.txt');
    const syncXHR = new XMLHttpRequest();
    syncXHR.open('GET', packageURL('sample.txt'), false);
    syncXHR.send();
    fields.privateSyncXHR = syncXHR.responseText;
    fields.pagePublicXHR = await readXHR(content.XMLHttpRequest, 'public.txt');
    fields.pagePublic = await (await content.fetch(packageURL('public.txt'))).text();
    try {
        const response = await content.fetch(packageURL('sample.txt'));
        fields.pagePrivate = await response.text();
    } catch (error) {
        fields.pagePrivate = error.name;
    }
})().catch(error => { document.documentElement.dataset.fixtureError = String(error); });

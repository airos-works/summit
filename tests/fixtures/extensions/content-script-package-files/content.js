(async () => {
    const packageURL = file => browser.runtime.getURL(file);
    const fields = document.documentElement.dataset;
    fields.privateText = await (await fetch(packageURL('sample.txt'))).text();
    fields.privateModule = (await import(packageURL('sample.mjs'))).message;
    fields.publicText = await (await fetch(packageURL('public.txt'))).text();
    fields.publicModule = (await import(packageURL('public.mjs'))).message;
    fields.pagePublic = await (await content.fetch(packageURL('public.txt'))).text();
    try {
        const response = await content.fetch(packageURL('sample.txt'));
        fields.pagePrivate = await response.text();
    } catch (error) {
        fields.pagePrivate = error.name;
    }
})().catch(error => { document.documentElement.dataset.fixtureError = String(error); });

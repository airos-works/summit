async function registerFixture() {
    return browser.userScripts.register({
        matches: ['http://127.0.0.1/fixture'],
        js: [{file: 'user.js'}],
        runAt: 'document_end',
        scriptMetadata: {label: 'fixture', count: 2}
    });
}

async function checkPackagedScripts() {
    const matches = ['http://127.0.0.1/fixture'];
    async function accepts(file, scriptMetadata) {
        try {
            const handle = await browser.userScripts.register({matches, js: [{file}], scriptMetadata});
            await handle.unregister();
            return true;
        } catch {
            return false;
        }
    }
    return {
        empty: await accepts('empty.js', {nested: [true, null]}),
        missing: await accepts('missing.js', null),
        invalidMetadata: await accepts('empty.js', {nested: new Date(0)})
    };
}

async function registerCallbackFixture() {
    return browser.userScripts.register({
        matches: ['http://127.0.0.1/callback'],
        js: [{file: 'callback.js'}],
        runAt: 'document_end'
    });
}

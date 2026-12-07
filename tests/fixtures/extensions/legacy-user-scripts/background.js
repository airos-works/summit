// Call before opening /fixture on the loopback test server. The two registrations
// use the same global name, so the document records whether their worlds differ.
function registerFixture(label) {
    return browser.userScripts.register({
        matches: ['http://127.0.0.1/fixture*'],
        js: [{code: `
            globalThis.fixtureRuns = (globalThis.fixtureRuns || 0) + 1;
            document.documentElement.dataset[${JSON.stringify(label)}] =
                [fixtureRuns, typeof globalThis.browser?.storage, typeof globalThis.chrome?.runtime].join('/');
        `}],
        runAt: 'document_end'
    });
}
